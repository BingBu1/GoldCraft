"""Cut an eight-second soundscape from four CC0 field recordings. No oscillators."""
import argparse
import json
from pathlib import Path
import wave

import numpy as np

RATE, FPS = 44100, 60
LENGTH = 8 * RATE
# Very small wet surface transients used for paw foley.
TAPS = [5.85, 6.35, 7.49, 8.63, 13.106, 14.206, 14.78, 17., 18.203, 18.794,
        19.36, 22.185, 23.32, 24.432, 29.452, 30.065]


def recording(folder, source):
    with wave.open(str(folder / f'{source}.wav'), 'rb') as wav:
        if wav.getparams()[:3] != (2, 2, RATE):
            raise ValueError('Decode recordings as 44100 Hz stereo s16 PCM first.')
        return np.frombuffer(wav.readframes(wav.getnframes()), '<i2').reshape(-1, 2) / 32768.


def rms(a):
    return np.sqrt(np.mean(a*a))


def excerpt(track, onset, lead, tail, level):
    lo = round(RATE * (onset - lead))
    x = track[lo:lo + round(RATE * (lead + tail))].mean(axis=1)
    x -= x.mean()
    attack = int(lead * RATE * .68)
    release = int(tail * RATE * .55)
    x[:attack] *= np.sin(np.linspace(0, np.pi / 2, attack)) ** 2
    x[-release:] *= np.cos(np.linspace(0, np.pi / 2, release)) ** 2
    # Keep the soft passages, round off only the loudest close-mic transients.
    return np.tanh(x / (rms(x) * 9)) * (9 * level)


def place(bus, sample, frame, lead, pan):
    pos = (round(frame * RATE / FPS - lead * RATE) + np.arange(len(sample))) % LENGTH
    bus[pos] += sample[:, None] * np.sqrt([1-pan, 1+pan])


def render(root, folder):
    rain = recording(folder, 81731)
    wet = recording(folder, 583756)
    stone = recording(folder, 816017)
    gravel = recording(folder, 149245)
    bed = rain_loop(rain, 17, 1, .0256, 10)
    boots = np.zeros_like(bed)
    paws = np.zeros_like(bed)
    # Individual slaps in standing water, plus the low strike of a rubber
    # sole on stone. Retain the whole splash and its natural decay.
    slaps = [9.566, 16.536, 12.178, 15.887, 13.825, 17.191]
    thuds = [.404, 1.033, 1.682, 2.022, 3.024, 4.013]
    poses = json.loads((root / 'poses.json').read_bytes())
    cues = []
    b = p = 0
    for n, pose in enumerate(poses):
        for j, leg in enumerate(pose['legs']):
            if leg[4] < poses[n-1]['legs'][j][4]:
                onset = TAPS[p*7 % len(TAPS)]
                level = (.010, .014, .009, .012)[j] * (1., .85, 1.1)[p % 3]
                place(paws, excerpt(gravel, onset, .037, .119, level),
                      n, .037, (leg[3][0] - 770) / 650)
                cues.append((n, 'water', j, onset))
                p += 1
        for side, phase in enumerate((.12, .59)):
            if (n / 160 + phase) % 1 < ((n - 1) / 160 + phase) % 1:
                pan = .61 if side else -.65
                weight = (.95, 1.17, .86, 1.08, .90, 1.)[b]
                place(boots, excerpt(wet, slaps[b], .126, .46, .049*weight), n, .126, pan)
                place(boots, excerpt(stone, thuds[b], .046, .212, .043*weight), n, .046, pan)
                cues.append((n, 'boot', side, slaps[b], thuds[b]))
                b += 1
    assert (p, b, len(poses)) == (24, 6, 480)
    write_mix(root, bed, boots, paws, cues, p, b, 30000)


def rain_loop(rain, start, seconds, level, limit=9):
    start *= RATE
    overlap = seconds * RATE
    bed = rain[start:start + LENGTH].copy()
    continuation = rain[start + LENGTH:start + LENGTH + overlap]
    if len(continuation) != overlap:
        raise ValueError("Missing rain loop handle.")
    angle = np.linspace(0, np.pi/2, overlap)[:, None]
    bed[:overlap] = bed[:overlap] * np.sin(angle) + continuation * np.cos(angle)
    return level * limit * np.tanh(bed / (rms(bed) * limit))


def read_contacts(path):
    """Spotting sheet in presentation order. x and y refer to the 1440x810 film."""
    rows = json.loads(path.read_bytes())
    if not isinstance(rows, list) or not rows:
        raise ValueError("Expected a nonempty contact sheet.")
    previous = 0
    seen = set()
    for row in rows:
        if not isinstance(row, list) or len(row) != 5:
            raise ValueError("Each contact needs a frame, actor, screen position and gain.")
        frame, actor, x, y, gain = row
        if (type(frame) is not int or not previous <= frame < LENGTH * FPS // RATE
                or actor not in ('hind-L', 'hind-R', 'front-L', 'front-R', 'boot-L', 'boot-R')
                or (frame, actor) in seen or type(x) is not int or type(y) is not int
                or not 0 <= x < 1440 or not 0 <= y < 810
                or type(gain) not in (int, float) or not 0 < gain <= 2):
            raise ValueError(f"Invalid contact {row}")
        previous = frame
        seen.add((frame, actor))
    return rows


def render_take(root, folder, contacts):
    """Match location recordings to visible contacts, including steps across the cut."""
    rows = read_contacts(contacts)
    rain = recording(folder, 81731)
    wet = recording(folder, 583756)
    gravel = recording(folder, 149245)
    bed = rain_loop(rain, 54, 2, .020) + rain_loop(rain, 20, 2, .014)[:, ::-1]
    # Soften the sharpest close-mic drops with a symmetric, circular three-tap filter.
    bed = .19 * np.roll(bed, 1, axis=0) + .62 * bed + .19 * np.roll(bed, -1, axis=0)
    boots = np.zeros_like(bed)
    paws = np.zeros_like(bed)
    # Each boot impact and its splash come from a single step in shallow water.
    slaps = [9.563, 31.336, 7.629, 11.338, 30.447, 12.179, 10.391, 29.033,
             5.765, 29.683, 8.653, 27.463]
    b = p = 0
    cues = []
    for frame, actor, x, y, gain in rows:
        pan = np.clip((x - 720) / 790, -.73, .73)
        if actor.startswith('boot-'):
            onset = slaps[b % len(slaps)]
            place(boots, excerpt(wet, onset, .114, .495, .035 * gain), frame, .114, pan)
            b += 1
        else:
            onset = TAPS[(p * 7) % len(TAPS)]
            place(paws, excerpt(gravel, onset, .027, .124, .0082 * gain), frame, .027, pan)
            p += 1
        cues.append((frame, actor, x, y, gain, onset))
    write_mix(root, bed, boots, paws, cues, p, b, 31700)


def write_mix(root, bed, boots, paws, cues, p, b, scale):
    mix = bed + boots + paws
    if not np.max(np.abs(mix)) < 1:
        raise ValueError('Invalid or clipped mix.')
    pcm = np.rint(scale * mix).astype('<i2')
    with wave.open(str(root / 'artwork' / 'rain.wav'), 'wb') as wav:
        wav.setparams((2, 2, RATE, LENGTH, 'NONE', ''))
        wav.writeframes(pcm.tobytes())
    (root / 'cues.json').write_text(json.dumps(cues))
    print('cues', p, b, 'peak', np.abs(pcm).max(), 'rms', rms(mix),
          'rain, boots, taps', *(rms(a) for a in (bed, boots, paws)),
          'seam', abs(pcm[0].astype(int) - pcm[-1]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('recordings', type=Path)
    parser.add_argument('--contacts', type=Path, help="Use an edited shot instead of Blender poses.")
    options = parser.parse_args()
    if options.contacts is None:
        render(options.root, options.recordings)
    else:
        render_take(options.root, options.recordings, options.contacts)
