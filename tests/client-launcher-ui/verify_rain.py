"""Offline checks for the eight-second film, support contacts and PCM loop."""
import json
from math import cos, sin, tau
from pathlib import Path
import struct
import sys
import wave

import cv2 as cv
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/client-launcher/cinematic'))


def inspect_icon(path):
    """Decode each shell size independently, including the pixel-art eye corrections."""
    from PIL import Image
    expected = {16, 20, 24, 32, 40, 48, 64, 128, 256}
    regions = {}
    with Image.open(path) as ico:
        assert ico.format == 'ICO' and ico.ico.sizes() == {(n, n) for n in expected}
        for n in sorted(expected):
            image = np.asarray(ico.ico.getimage((n, n)).convert("RGBA")).astype('int16')
            red, green, blue, alpha = image.transpose(2, 0, 1)
            assert not alpha[::n-1, ::n-1].any() and .42 < np.mean(alpha > 127) < .66
            y, x = (np.indices((n, n)) + .5) / n
            cold = ((blue > 114) & (blue-red > 25) & (green > 75) & (alpha >= 185)
                    & (abs(x-.5) < .15) & (abs(y-.50) < .14))
            gold = ((red > 138) & (red-green > 23) & (green-blue > 25) & (alpha >= 185)
                    & (abs(x-.78) < .12) & (abs(y-.46) < .14))
            bead = ((red > 115) & (red-green > 53) & (red-blue > 30)
                    & (alpha > 100) & (y > .89) & (x > .54))
            regions[n] = [int(m.sum()) for m in (cold, gold, bead)]
            assert cold.sum() >= max(5, n*n*.008) and gold.sum() >= max(3, n*n*.004)
            assert bead.sum() >= max(2, n*n*.0015), n
    return regions


def inspect_foley():
    """Check the editor's cue interpretation and circular placement without field assets."""
    import tempfile
    from foley import FPS, LENGTH, RATE, place, read_contacts

    with tempfile.TemporaryDirectory() as folder:
        sheet = Path(folder) / 'events.json'
        valid = [[0, 'hind-L', 632, 706, .88], [479, 'boot-R', 1310, 505, 1.15]]
        sheet.write_text(json.dumps(valid))
        assert read_contacts(sheet) == valid
        for bad in ([], valid[::-1], valid[:1] * 2, [[480, 'boot-L', 50, 600, .90]],
                    [[-1, 'boot-L', 70, 600, .90]], [[31, 'front-R', 1440, 600, 1]],
                    [[50, 'unknown', 900, 700, 1]], [[1, 'hind-R', 672, 620, 0]]):
            sheet.write_text(json.dumps(bad))
            try:
                read_contacts(sheet)
            except ValueError:
                continue
            raise AssertionError(f"Accepted invalid contact {bad!r}")

    for pan in (-.7, .7):
        center = np.zeros((LENGTH, 2))
        loop = np.zeros_like(center)
        sample = np.linspace(-.3, .5, 4700)
        place(center, sample, 119, .030, pan)
        place(loop, sample, 479, .030, pan)
        assert np.array_equal(loop, np.roll(center, -120 * RATE // FPS, axis=0))
        assert np.count_nonzero(loop[:500]) and np.count_nonzero(loop[-500:])
        energy = (loop * loop).sum(axis=0)
        assert energy[int(pan > 0)] > 4 * energy[int(pan < 0)]


def compare_art(root,frame,cycle):
    """Compare the shipped glance to the registered ink, including the paws."""
    path = root.parent / 'art' / 'alley.png'
    source = cv.imdecode(np.fromfile(path, np.uint8), cv.IMREAD_COLOR)
    master = cv.resize(source, (1440, 810), interpolation=cv.INTER_AREA)
    original = master
    if cycle is not None:
        t = 190*tau/480
        zoom = 1.031-.005*cos(t)
        dx,dy = 11*sin(t)+2*sin(tau*cycle),3*sin(2*tau*cycle)
        # Register the approved composition in frame 190. The wide shot
        # includes the camera move and a 0.4% inset around the kitten.
        m = zoom*.996
        transform = np.float32([[m,0,720*(1-zoom)+dx+zoom*829*.004],
                                [0,m,405*(1-zoom)+dy+zoom*437*.004]])
        original = cv.warpAffine(master, transform, (1440,810), flags=cv.INTER_CUBIC)
    errors = {}
    for part,x,y,r,b in [('face',865,40,1112,279), ('back',692,240,906,444),
                         ('pads',640,570,730,750), ('hock',757,535,825,685),
                         ('tail',368,585,585,725)]:
        a,other = original[y:b,x:r],frame[y:b,x:r]
        dark = a[:,:,1]<92
        assert dark.sum()>3500
        delta = cv.absdiff(a,other)[dark]
        # Foreground rain and JPEG chroma subsampling affect a small area.
        errors[part] = round(float(delta.mean()),3)
        assert errors[part]<5 and np.mean(delta>32)<.01, (part,errors)
    return errors


def inspect_cels(root, poses):
    """Reject opaque paper cutouts, lost toe shapes and skipped head exposures."""
    from kitten import Kitten, turn_index, ink
    # A dark stray pixel in a panel corner must not turn the whole page
    # opaque. Interior eye highlights remain inside the outline.
    panel = np.full((32, 32, 3), 216, np.uint8)
    panel[0, 0] = panel[7:25, 7:25] = 48
    panel[10:15, 10:16] = 224
    alpha = ink(panel)
    assert alpha[2, 2] == 0 and alpha[12, 12] == 1

    kitten = Kitten(root.parent / 'art')
    count = len(kitten.turn)
    order = [turn_index(p['look']) for p in poses]
    assert count >= 38 and set(order) == set(range(count))
    assert sum(abs(b-a) for a,b in zip(order, order[1:])) == 2*(count-1)
    assert max(abs(b-a) for a,b in zip(order, order[1:])) == 1
    areas = []
    centers = []
    for pic, left, top in kitten.turn:
        im = np.asarray(pic)
        yy,xx = np.indices(im.shape[:2])
        dark = (im[:,:,1] + .74*(255-im[:,:,3]) < 96)
        inside = dark & (left+xx > 850) & (left+xx < 1120) & (top+yy < 220)
        areas.append(int(inside.sum()))
        assert 23000 <= areas[-1] <= 32000
        centers.append((float(xx[inside].mean()+left), float(yy[inside].mean()+top)))
    step = float(np.max(np.linalg.norm(np.diff(centers, axis=0), axis=1)))
    assert step < 7, step
    hind, fore = kitten.feet.cels
    for seq, minimum in [(hind, 18), (fore, 12)]:
        assert len(seq) >= minimum and seq[0][0] == 0
        assert all(q < r < 1 for (q,_),(r,_) in zip(seq,seq[1:]))
        indices = {max(i for i,(q,_) in enumerate(seq) if q <= p['legs'][j][4])
                   for p in poses for j in ((0,1) if seq is hind else (2,3))}
        assert len(indices) == len(seq)
    return dict(headAngles=count, rearLegDrawings=len(hind), foreLegDrawings=len(fore),
                maximumHeadStep=round(step,3), headInkRange=[min(areas), max(areas)])


def read_header(f):
    magic, w, h, fps, count = struct.unpack('<8s4i', f.read(24))
    assert magic == b'BSCENE01' and (w, h, fps, count) == (1440, 810, 60, 480)
    lengths = struct.unpack('<480i', f.read(4*count))
    assert 0 < min(lengths) and max(lengths) <= 512*1024 and sum(lengths) <= 64*1024*1024
    return w, h, count, lengths


def movement_fraction(earlier, middle, later):
    """Where did each moving corner get to between the two surrounding frames?"""
    points = cv.goodFeaturesToTrack(middle, 800, .005, 7, blockSize=5)
    assert points is not None

    def follow(other):
        def track(a, b, p):
            xy, valid, _ = cv.calcOpticalFlowPyrLK(
                a, b, p, None, winSize=(21, 21), maxLevel=3,
                criteria=(cv.TERM_CRITERIA_EPS | cv.TERM_CRITERIA_COUNT, 23, .01))
            return xy, valid.ravel().astype(bool)

        xy, found = track(middle, other, points)
        back, again = track(other, middle, xy)
        residual = np.linalg.norm((points-back).reshape(-1, 2), axis=1)
        return xy.reshape(-1, 2), found & again & (residual < .65)

    a, valid_a = follow(earlier)
    b, valid_b = follow(later)
    p = points.reshape(-1, 2)
    length = np.linalg.norm(b-a, axis=1)
    fraction = np.sum((p-a)*(b-a), axis=1) / np.maximum(1.e-3, length)**2
    distance = np.linalg.norm(a + (b-a)*fraction[:, None]-p, axis=1)
    # Occlusions, near-stationary features and curved paths cannot establish a cadence.
    good = (valid_a & valid_b & (length > 3) & (distance < .09*length+.54)
            & (fraction > .12) & (fraction < .88))
    assert good.sum() >= 60, 'Not enough reliable movement for this frame'
    return float(np.median(fraction[good])), int(good.sum())


def inspect_track(root):
    """Check the complete shot inside the actual pack, including the 479 -> 0 cut."""
    from hashlib import sha256
    art = root / 'artwork'
    unique = set()
    eyes = {}
    with (art/'scene.frames').open('rb') as f:
        w, h, count, sizes = read_header(f)
        for n, size in enumerate(sizes):
            raw = f.read(size)
            assert len(raw) == size and raw[:2] == b'\xff\xd8' and raw[-2:] == b'\xff\xd9'
            unique.add(sha256(raw).digest())
            jpeg = np.frombuffer(raw, np.uint8)
            frame = cv.imdecode(jpeg, cv.IMREAD_GRAYSCALE)
            assert frame.shape == (h, w)
            # Keep two frames at either side of the cut and one moving triplet.
            small = cv.resize(frame, (832, 468), interpolation=cv.INTER_AREA)
            if n == 0:
                start = small
                delta, timing = [], []
            else:
                delta.append(cv.absdiff(prev, small).mean())
                if n == 1:
                    second = small
                else:
                    timing.append(movement_fraction(earlier, prev, small))
                earlier = prev
            prev = small
            if n in (0, 158, 202, 270) or 230 <= n <= 255:
                image = cv.imdecode(jpeg, cv.IMREAD_COLOR)
                blue, green, red = image[126:241, 934:1160].astype('int16').transpose(2, 0, 1)
                cold = (blue > 120) & (blue-red > 20) & (green > 80)
                gold = (red > 150) & (red-green > 36) & (green-blue > 42)
                eyes[n] = (int(cold.sum()), int(gold.sum()))
                if n == 202:
                    assert np.where(cold)[1].mean() + 60 < np.where(gold)[1].mean()
                    errors = compare_art(root, image, None)
                    poster = cv.imdecode(np.fromfile(art/'poster.jpg', np.uint8), cv.IMREAD_COLOR)
                    assert poster.shape == image.shape and cv.absdiff(image, poster).mean() < 3
        assert not f.read() and len(unique) == count
    delta.append(cv.absdiff(prev, start).mean())
    timing.extend((movement_fraction(earlier, prev, start), movement_fraction(prev, start, second)))
    assert len(timing) == len(delta) == count
    fractions, tracks = np.asarray(timing).T
    deviation = np.abs(fractions-.5)
    assert min(delta) > 1 and max(delta) < np.median(delta)*2.5
    assert delta[-1] < np.percentile(delta, 99)*1.25
    assert np.median(deviation) < .015 and np.percentile(deviation, 95) < .035 and max(deviation) < .11
    assert eyes[0] == eyes[270] == (0, 0) and eyes[158][0] > 85 and eyes[158][1] < 5
    assert eyes[202][0] > 400 and eyes[202][1] > 180
    assert all(eyes[n][0] > eyes[n+1][0] and eyes[n][1] > eyes[n+1][1] for n in range(230, 237))
    assert all(eyes[n] == (0, 0) for n in range(237, 243))
    assert min(eyes[246]) > 30 and eyes[251][0] > 80 and eyes[251][1] < 5
    return dict(frames=count, unique=len(unique), meanInkError=errors, irisesAtGlance=eyes[202],
                medianDifference=float(np.median(delta)), peakDifference=float(max(delta)),
                seamDifference=float(delta[-1]), minimumTrackedCorners=int(min(tracks)),
                medianCadenceError=float(np.median(deviation)),
                p95CadenceError=float(np.percentile(deviation, 95)), peakCadenceError=float(max(deviation)))


def inspect_soundtrack(root):
    """Reproduce every cue, including stereo overlap at the cut, from the source recordings."""
    import contextlib
    import io
    import tempfile
    from foley import read_contacts, render_take

    contacts = root / 'contacts.json'
    events = read_contacts(contacts)
    cues = json.loads((root/'cues.json').read_bytes())
    assert events == [cue[:5] for cue in cues]
    boots = [(n, int(actor == 'boot-R')) for n, actor, *_ in events if actor.startswith('boot-')]
    assert len(boots) == 17 and len(events)-len(boots) == 45
    assert max(events, key=lambda row: row[4])[:2] == [338, 'boot-L']
    assert events[0][:2] == [0, 'front-L'] and events[-1][:2] == [479, 'boot-R']
    path = root/'artwork'/'rain.wav'
    with wave.open(str(path)) as w:
        assert w.getparams()[:4] == (2, 2, 44100, 8*44100)
        s = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2).astype(float)
    assert np.max(abs(s)) < 32767 and np.max(abs(s[-1]-s[0])) < 2000
    tested = 0
    for n, side in boots:
        # Do not attribute a second boot in the same 100 ms to the first one.
        if any(0 < abs((n-other+240) % 480-240) < 6 for other, _ in boots):
            continue
        window = s[(np.arange(-600, 4000) + 735*n) % len(s)]
        power = np.mean(window**2, axis=0)
        assert power[side] > power[1-side]*1.35, n
        tested += 1
    assert tested == 13
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        folder = Path(tmp)
        (folder/'artwork').mkdir()
        with contextlib.redirect_stdout(io.StringIO()):
            render_take(folder, root.parent/'field', contacts)
        assert json.loads((folder/'cues.json').read_bytes()) == cues
        assert (folder/'artwork'/'rain.wav').read_bytes() == path.read_bytes()
    return dict(contactEvents=len(cues), bootSteps=len(boots), isolatedPanChecks=tested,
                maxAudioPeak=int(abs(s).max()), reproducedPcm=True)


def verify(root):
    if (root/'contacts.json').is_file():
        cv.setNumThreads(3)
        metrics = inspect_track(root)
        metrics.update(inspect_soundtrack(root), icons=inspect_icon(root/'artwork'/'launcher.ico'))
        print(json.dumps(metrics, indent=2))
        return
    art = root / 'artwork'
    cues = json.loads((root / 'cues.json').read_bytes())
    poses = json.loads((root / 'poses.json').read_bytes())
    cels = inspect_cels(root, poses)
    expected = []
    support = []
    for n, pose in enumerate(poses):
        legs = pose['legs']
        support.append(sum(l[6] == 0 for l in legs))
        for j, leg in enumerate(legs):
            if leg[4] < poses[n-1]['legs'][j][4]:
                expected.append([n, 'water', j])
        for side, phase in enumerate((.12, .59)):
            if (n/160+phase) % 1 < ((n-1)/160+phase) % 1:
                expected.append([n, 'boot', side])
    assert [cue[:3] for cue in cues] == expected
    assert [c[2] for c in cues if c[1] == 'water'] == [0, 2, 1, 3]*6
    assert min(support) >= 2 and min(support[170:255]) == 4
    assert not any(170 <= n < 255 and kind == 'water' for n, kind, *_ in cues)
    # A planted toe should move only by the camera displacement until lift.
    residual = []
    for a,b in zip(poses,poses[1:]):
        moves = [np.subtract(q[3], p[3]) for p,q in zip(a['legs'],b['legs'])
                 if p[6] == q[6] == 0 and q[4] >= p[4]]
        if len(moves) > 1:
            residual.append(float(np.ptp(moves, axis=0).max()))
    assert residual and max(residual) < .01
    with wave.open(str(art/'rain.wav')) as w:
        assert w.getparams()[:4] == (2, 2, 44100, 8*44100)
        s = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1,2).astype(float)
    assert np.max(abs(s)) < 32767 and np.max(abs(s[-1]-s[0])) < 2000
    for n,kind,side,*_ in cues:
        if kind == 'boot':
            window = s[n*735:n*735+4410]
            power = np.mean(window**2, axis=0)
            assert power[side] > power[1-side]*1.35
    with (art/'scene.frames').open('rb') as f:
        w, h, count, lengths = read_header(f)
        frames = []
        for n,size in enumerate(lengths):
            jpeg=np.frombuffer(f.read(size),np.uint8)
            if n == 190:
                errors=compare_art(root,cv.imdecode(jpeg,cv.IMREAD_COLOR),poses[n]['cycle'])
            im=cv.imdecode(jpeg, cv.IMREAD_REDUCED_GRAYSCALE_4)
            assert im.shape==((h+3)//4,w//4)
            frames.append(im)
        assert not f.read()
    delta=np.array([cv.absdiff(frames[i-1],im).mean() for i,im in enumerate(frames)])
    assert delta.min()>0 and delta[0]<np.percentile(delta,99)*1.5
    print(json.dumps(dict(frames=count, paintedCels=cels, meanInkError=errors, supports=min(support), contactEvents=len(cues),
          maxPlantedDriftPixels=max(residual), maxAudioPeak=int(abs(s).max()),
          seamDifference=float(delta[0]), medianDifference=float(np.median(delta)),
          peakDifference=float(delta.max())),indent=2))


if __name__=='__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--icon':
        print(json.dumps(inspect_icon(Path(sys.argv[2])), indent=2))
    else:
        inspect_foley()
        if sys.argv[1:] != ['--foley-only']:
            verify(Path(sys.argv[1]))
