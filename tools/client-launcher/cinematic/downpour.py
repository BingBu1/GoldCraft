"""Ink rain in screen space on an already animated tracking shot. Offline only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from math import sin, tau
from functools import partial
import json
from time import perf_counter
from pathlib import Path
from random import Random

import cv2 as cv
import numpy as np
import skia as sk

from foley import read_contacts

W, H, FPS, N = 1440, 810, 60, 480
PIXELS = sk.ImageInfo.Make(W, H, sk.ColorType.kBGRA_8888_ColorType, sk.AlphaType.kPremul_AlphaType)


def read(frame):
    im = cv.imdecode(np.fromfile(frame, np.uint8), cv.IMREAD_COLOR)
    if im is None or im.shape != (H, W, 3):
        raise ValueError(f"Expected a full-size RGB cel in {frame}.")
    return im


def silhouette(im):
    """Trace the near side of a continuous torso, including when the tail is lifted."""
    g = im[:, :, 1]
    # Work back from the body to the sky. An overhead tail, outlines and raindrops
    # are separate from the body at the same x. Exclude them from the upper limit.
    block = g[82:362, 410:1110]
    bright = cv.morphologyEx((block >= 117).astype('uint8'), cv.MORPH_OPEN,
                             np.ones((7, 5), 'uint8'))
    cols = 362 - np.argmax(bright[::-1], axis=0)
    cols[bright.max(axis=0) == 0] = 82
    cols = cv.medianBlur(cols.astype(np.uint16).reshape(1, -1), 5).ravel()
    # The hip is a broad mass of pigment. The tail and legs are substantially narrower.
    core = (g[138:543:2, 399:1101:2] < 81).astype('uint8')
    core = cv.morphologyEx(core, cv.MORPH_CLOSE, np.ones((5, 5), 'uint8'))
    dist = cv.distanceTransform(core, cv.DIST_L2, 5)[79:143, 68:274]
    # Balance the near and far edges of the pelvis instead of snapping to the
    # maximum. A few vermilion flecks should never tug the crest across the back.
    weight = np.maximum(dist - 38, 0).sum(axis=0)
    if weight.sum() == 0:
        raise ValueError('No visible torso.')
    x = 535 + np.average(np.arange(len(weight)), weights=weight**2) * 2 - 34
    return x, cols


def trace(frames):
    """Obtain subpixel contacts on the back without altering the artwork."""
    records = list(frames)
    if len(records) != N:
        raise ValueError("A complete loop is required.")
    xs, ys = map(np.asarray, zip(*records))
    xs = np.median([np.roll(xs, k) for k in range(-3, 4)], axis=0)
    xs = sum(np.roll(xs, k) * w for k, w in zip(range(-2, 3), (1, 2, 3, 2, 1))) / 9
    band = np.rint(xs).astype('int32')[:, None] - 410 + np.arange(-90, 91)[None, :]
    if band.min() < 0 or band.max() >= ys.shape[1]:
        raise ValueError("Tracked subject outside the painted zone.")
    v = np.take_along_axis(ys, band, axis=1).astype('float32')
    # Filter along the moving animal, not vertically in a static screen column.
    v = np.median([np.roll(v, k, axis=0) for k in (-1, 0, 1)], axis=0)
    v = cv.GaussianBlur(v, (13, 1), 2.75)
    v = (.17*np.roll(v, -1, axis=0) + .66*v + .17*np.roll(v, 1, axis=0))
    return xs, v


def paint(color, alpha, width=0):
    p = sk.Paint(AntiAlias=True, Color=(min(255, max(0, round(alpha))) << 24) | color)
    if width:
        p.setStyle(sk.Paint.kStroke_Style)
        p.setStrokeWidth(width)
        p.setStrokeCap(sk.Paint.kRound_Cap)
    return p


def streak(c, x, y, length, drift, width, amount, ink, light):
    # The leading thread is wider and darker than the transparent tail.
    p = paint(ink, amount, width)
    c.drawLine(x, y, x + drift*.44, y - length*.44, p)
    p.setAlpha(round(amount * .42))
    c.drawLine(x + drift*.44, y - length*.44, x + drift, y - length, p)
    if width > 1.1:
        c.drawLine(x-.6, y-1, x+drift*.27-.6, y-length*.27, paint(light, amount*.82, width*.53))


def wave(c, x, y, r, alpha, height, phase):
    # Broken ellipses. Let the shadow and the small highlight separate as the ring opens.
    if r < 1 or alpha < .02:
        return
    for ink, scale, dy in ((0x78132C, 135, .8), (0xFFE4DF, 174, -.4)):
        box = sk.Rect.MakeXYWH(x-r, y-r*height+dy, 2*r, 2*r*height)
        p = paint(ink, alpha * scale, 1.1 if dy > 0 else .9)
        c.drawArc(box, phase, 108, False, p)
        c.drawArc(box, 146+phase, 71, False, p)
        c.drawArc(box, 241+phase, 84, False, p)


def flecks(c, x, y, t, size, seed, dark):
    if t < 0 or t >= 1:
        return
    rng = Random(seed)
    for k in range(7 if dark else 13):
        q = t * rng.uniform(.88, 1.33)
        span = size * rng.uniform(6, 35)
        rise = size * rng.uniform(3, 26)
        radius = size**.65 * rng.uniform(.5, 1.72)
        if q >= 1:
            continue
        side = -1 if k % 2 else 1
        px = x + side * span * q
        py = y - rise * 4*q*(1-q)
        # Taper splashes along the tangent of their ballistic arc.
        vx, vy = side*span*.061, rise*(2*q-1)*.19
        r = radius*(1-.51*q)
        c.drawLine(px-vx, py-vy, px, py, paint(0xB00A28 if dark else 0xB72540, (1-q)*173, r*1.48))
        c.drawLine(px-vx*.68-.35, py-vy*.68-.48, px-.35, py-.48,
                   paint(0xFFE5E4, (1-q)*230, r*.88))


@dataclass(frozen=True)
class Impact:
    when: int
    x: float
    y: float
    size: float
    seed: int
    boot: bool = False


class Finish:
    def __init__(self, track, contacts):
        self.centers, self.heights = track
        self.air = [[] for _ in range(N)]
        self.floor = [[] for _ in range(N)]
        self.coat = [[] for _ in range(N)]
        rng = Random(9843)
        # Generate each fall from a distinct origin, including drops already falling at the cut.
        for _ in range(7150):
            start = rng.randrange(N)
            x = rng.uniform(0, W+90)
            depth = rng.random()
            speed = 34 + depth*61
            slant = rng.uniform(.024, .07)
            length = speed * rng.uniform(.31, .91)
            width = .57 + depth**3 * 1.53
            alpha = rng.uniform(38, 121) * (.59 + .79*depth)
            color = 0xA90025 if rng.random() < .78 else 0xFFE3DF
            for age in range(int((H+length*2) / speed) + 1):
                y = age*speed-length
                self.air[(start+age) % N].append((x-y*slant, y, length, slant*length,
                                                 width, alpha, color, 0xFFB1BA))
        for j in range(452):
            z = rng.uniform(.18, 1.)
            impact = Impact(rng.randrange(N), rng.uniform(0, W), 291+z*512,
                            rng.uniform(.50, 1.20)*z, j)
            for k in range(-7, 34):
                self.floor[(impact.when+k) % N].append((k, impact))
        for j in range(48):
            n = round((j+rng.random()*.73)*N/48)
            start = rng.uniform(-72, 57)
            # Find a stable, visible patch for the entire roll down the fur.
            candidates = self.heights[np.arange(n, n+43) % N]
            cost = np.abs(np.arange(-90, 91) - start)
            cost += 5 * np.abs(np.diff(candidates, axis=0)).max(axis=0)
            cost += np.where((candidates.min(axis=0) < 119) |
                             (candidates.max(axis=0) > 325), 600, 0)
            offset = int(np.argmin(cost)) - 90
            chosen = candidates[:, offset+90]
            if chosen.min() < 119 or chosen.max() > 325 or np.max(np.abs(np.diff(chosen))) > 12:
                raise ValueError(f"Back moves outside the contact zone at frame {n}.")
            impact = Impact(n, offset, rng.uniform(-.6, .6),
                            rng.uniform(.67, 1.30), 1400+j)
            for k in range(-6, 43):
                self.coat[(impact.when+k) % N].append((k, impact))
        self.contacts = [[] for _ in range(N)]
        for j, (n, actor, x, y, gain) in enumerate(contacts):
            boot = actor.startswith('boot')
            impact = Impact(n, x, y, (1.76 if boot else .68)*gain, 2304+j, boot)
            for k in range(22 if boot else 15):
                self.contacts[(n+k) % N].append((k, impact))
        # Paper remains on the painted surface. No flickering per-frame synthetic grain.
        paper = np.random.default_rng(372).normal(0, 1., (H, W)).astype('float32')
        paper = cv.GaussianBlur(paper, (3, 3), .62) * 2.40
        self.paper = np.repeat(np.rint(paper).astype('int16')[:, :, None], 3, axis=2)

    def frame(self, im, n):
        g = im[:, :, 1]
        pixels = cv.cvtColor(im, cv.COLOR_BGR2BGRA)
        canvas = sk.Surface.MakeRasterDirect(PIXELS, pixels)
        c = canvas.getCanvas()
        for k, hit in self.floor[n]:
            x, y, s = hit.x, hit.y, hit.size
            if k < 0:
                if g[round(y), min(W-1, int(x))] < 96:
                    continue
                streak(c, x-k*2, y+49*k, 25, 1., .92, 63*s, 0xAD0C25, 0xFF8D98)
                continue
            q = k / 34
            y += 18*s*q
            if not (y < H-1 and g[round(y), min(W-1, int(x))] > 96):
                continue
            wave(c, x, y, (3+49*(1-(1-q)**2))*s, s*(1-q)**2, .11, (hit.seed*39) % 86)
            if k < 9 and s > .48:
                flecks(c, x, y, k/9, .53*s, hit.seed, True)
        for k, hit in self.contacts[n]:
            s = hit.size
            q = k / (22 if hit.boot else 15)
            # Set the leading edge just inside the sole. The expanding ring moves
            # down the puddle with the advancing camera as the foot passes.
            radius = (64 if hit.boot else 29) + (1-(1-q)**2) * s * 49
            y = hit.y + q * (42 if hit.boot else 28)
            wave(c, hit.x, y+2, radius, min(1., 1.24*s)*(1-q)**1.5, .12, 4)
            for side in (-1, 1):
                x = hit.x + side * (66 if hit.boot else 28)
                flecks(c, x, y, k/(19 if hit.boot else 12), s, hit.seed+side, False)
        for k, hit in self.coat[n]:
            u = hit.when if k < 0 else n
            x = self.centers[u] + hit.x
            y = float(self.heights[u, hit.x+90])
            if not 119 <= y <= 325:
                continue
            if k < 0:
                streak(c, x-k*2.4, y+k*61, 39, 1.6, 1.12, 125, 0xB90E29, 0xFFC9C4)
                continue
            q = k/43
            s = hit.size
            flecks(c, x, y, k/13, s*.81, hit.seed, True)
            # Bead creeps at first, then accelerates with gravity.
            px = x + q*(hit.x*.36 + hit.y*12)
            py = y + s*(q*10 + 116*q*q)
            if g[int(py)+4, int(px)] > 100:
                continue
            a = min(1., (1-q)*3.5) * min(1., .6+k*.3)
            r = (3.2 + .66*sin(tau*q))*s
            if k > 4:
                path = sk.Path()
                path.moveTo(x, y+1)
                path.quadTo(x+(px-x)*.83+hit.y*9*q, y+(py-y)*.35, px, py)
                c.drawPath(path, paint(0xBE112D, 105*a, s*(.83+q)))
            c.drawOval(sk.Rect.MakeXYWH(px-r, py-r, 2*r, r*(1.8+q)),
                       paint(0xAC0623, 222*a))
            c.drawCircle(px-.8, py-1, r*.49, paint(0xFFE2DA, 239*a))
        for line in self.air[n]:
            streak(c, *line)
        out = cv.cvtColor(pixels, cv.COLOR_BGRA2BGR)
        return cv.add(out, self.paper, dtype=cv.CV_8U)


def profile(file):
    return silhouette(read(file))


def expose(n, *, renderer, files, out):
    image = read(files[n])
    finished = renderer.frame(image, n)
    path = out / f'frame-{n:04d}.png'
    data = cv.imencode('.png', finished, [cv.IMWRITE_PNG_COMPRESSION, 1])[1]
    with path.open('xb') as f:
        if f.write(data) != len(data):
            raise OSError(path)
    return round(float(cv.absdiff(finished, image).mean()), 5)


def finish(source, contacts, output, workers):
    if not 1 <= workers <= 12:
        raise ValueError('Choose between one and twelve workers.')
    files = [source / f'{i:04d}.png' for i in range(N)]
    if sorted(source.glob('*.png')) != files:
        raise ValueError('Expected a contiguous eight-second loop beginning at 0000.png.')
    if output.exists() and any(output.iterdir()):
        raise FileExistsError('Choose a new exposure directory.')
    events = read_contacts(contacts)
    cv.setNumThreads(1)
    start = perf_counter()
    with ThreadPoolExecutor(workers) as workers:
        track = trace(workers.map(profile, files))
        film = Finish(track, events)
        elapsed = perf_counter()-start
        output.mkdir(exist_ok=True)
        draw = partial(expose, renderer=film, files=files, out=output)
        delta = list(workers.map(draw, range(N)))
    print(json.dumps(dict(frames=N, contacts=len(events), traceSeconds=round(elapsed, 2),
                          elapsedSeconds=round(perf_counter()-start, 2),
                          rainDelta=[min(delta), max(delta)],
                          crestX=[round(float(x), 1) for x in track[0]])))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('contacts', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--workers', type=int, default=4)
    args = parser.parse_args()
    finish(args.source, args.contacts, args.output, args.workers)
