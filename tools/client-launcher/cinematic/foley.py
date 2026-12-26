"""Cut an eight-second soundscape from four CC0 field recordings. No oscillators."""
from pathlib import Path
import json
import sys
import wave

import numpy as np

RATE, FPS = 44100, 60
LENGTH = 8 * RATE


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
    offset, overlap = 17 * RATE, RATE
    bed = rain[offset:offset + LENGTH].copy()
    angle = np.linspace(0, np.pi/2, overlap)[:, None]
    bed[:overlap] = (bed[:overlap] * np.sin(angle)
                     + rain[offset + LENGTH:offset + LENGTH + overlap] * np.cos(angle))
    bed = .256 * np.tanh(bed / (rms(bed) * 10))
    boots = np.zeros_like(bed)
    paws = np.zeros_like(bed)
    # Individual slaps in standing water, plus the low strike of a rubber
    # sole on stone. Retain the whole splash and its natural decay.
    slaps = [9.566, 16.536, 12.178, 15.887, 13.825, 17.191]
    thuds = [.404, 1.033, 1.682, 2.022, 3.024, 4.013]
    # Very small wet surface transients. These are foley, not recordings of a cat.
    taps = [5.85, 6.35, 7.49, 8.63, 13.106, 14.206, 14.78, 17., 18.203, 18.794,
            19.36, 22.185, 23.32, 24.432, 29.452, 30.065]
    poses = json.loads((root / 'poses.json').read_bytes())
    cues = []
    b = p = 0
    for n, pose in enumerate(poses):
        for j, leg in enumerate(pose['legs']):
            if leg[4] < poses[n-1]['legs'][j][4]:
                onset = taps[p*7 % len(taps)]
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
    mix = bed + boots + paws
    pcm = np.rint(30000 * mix).astype('<i2')
    assert np.max(np.abs(mix)) < 1
    with wave.open(str(root / 'artwork' / 'rain.wav'), 'wb') as wav:
        wav.setparams((2, 2, RATE, LENGTH, 'NONE', ''))
        wav.writeframes(pcm.tobytes())
    (root / 'cues.json').write_text(json.dumps(cues))
    print('cues', p, b, 'peak', np.abs(pcm).max(), 'rms', rms(mix),
          'rain, boots, taps', *(rms(a) for a in (bed, boots, paws)),
          'seam', abs(pcm[0].astype(int) - pcm[-1]))


if __name__ == '__main__':
    render(Path(sys.argv[1]), Path(sys.argv[2]))
