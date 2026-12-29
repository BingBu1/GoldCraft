#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline IDSP v2 sprite authoring for scenario ammunition. Python 3.11, NumPy 1.26, SciPy 1.13.
All lighting, colour and motion are generated here. No source textures or network access.
"""

from __future__ import annotations

import argparse
from functools import lru_cache
import hashlib
import json
import math
from pathlib import Path
import struct
import os

for _key in ("OPENBLAS_NUM_THREADS", "OMP_NUM_THREADS", "MKL_NUM_THREADS"):
    os.environ[_key] = "1"

import numpy as np
from scipy import ndimage as ndi

TAU = math.tau
SIZES = (
    (128, 128, 9),  # 01 Arc
    (128, 128, 10),  # 02 Frost
    (96, 96, 9),  # 03 Acid
    (160, 160, 12),  # 04 Blast
    (160, 160, 10),  # 05 Singularity
    (96, 96, 8),  # 06 Refund
    (96, 96, 8),  # 07 Fury
    (96, 96, 8),  # 08 Pact
    (128, 128, 12),  # 09 Fire
    (128, 128, 10),  # 10 Plague
    (128, 128, 9),  # 11 Holy
    (96, 96, 9),  # 12 Gold
    (128, 128, 10),  # 13 Nano
    (128, 128, 9),  # 14 Lock
    (128, 128, 8),  # 15 Shock
    (96, 96, 7),  # 16 Bounce
    (96, 96, 7),  # 17 Pierce
    (96, 96, 7),  # 18 Split
    (128, 128, 9),  # 19 Execute
    (128, 128, 9),  # 20 Final
    (128, 128, 9),  # 21 Overclock
    (128, 128, 9),  # 22 Beam
    (160, 160, 12),  # 23 Roulette
    (96, 96, 3),  # 24 Fuse
    (160, 160, 12),  # 25 Bomb
    (128, 128, 9),  # 26 Collapse
    (128, 128, 10),  # 27 Ignite
    (128, 192, 8),  # 28 Thunder
    (64, 64, 1),  # 29 Glow
    (64, 64, 1),  # 30 Streak
    (96, 96, 12),  # 31 Index alpha smoke
    (64, 64, 1),  # 32 Spark
)
F = np.float32
WHITE = (1.00, 0.99, 0.93)
ICE = (0.40, 0.88, 1.00)
GOLD = (1.00, 0.55, 0.10)
RED = (0.91, 0.015, 0.045)
MINT = (0.066, 1.00, 0.60)


def clamp(x):
    return np.maximum(0, np.minimum(1, x))


def ease(t):
    return 1 - (1 - clamp(t)) ** 3


def smooth(a, b, x):
    f = clamp((x - a) / (b - a))
    return f * f * (3 - 2 * f)


def gauss(x):
    return np.exp(-x * x)


def rng(seed):
    return np.random.Generator(np.random.PCG64(int(seed)))


NOISE = rng(6617).random((256, 256), dtype=F)


def noise(x, y):
    i, j = np.floor(x), np.floor(y)
    f, g = x - i, y - j
    f *= f * (3 - 2 * f)
    g *= g * (3 - 2 * g)
    i, j = i.astype("i"), j.astype("i")
    ix, jx = (i + 1) & 255, (j + 1) & 255
    i, j = i & 255, j & 255
    a = NOISE[j, i] * (1 - f) + NOISE[j, ix] * f
    b = NOISE[jx, i] * (1 - f) + NOISE[jx, ix] * f
    return a * (1 - g) + b * g


def fractal(x, y, n=4):
    value, weight = 0.0, 0.56
    for _ in range(n):
        value += weight * noise(x, y)
        x, y = 1.63 * x + 1.28 * y + 34.1, -1.28 * x + 1.63 * y + 11.8
        weight *= 0.5
    return value


def rotate(x, y, a):
    c, s = np.cos(a), np.sin(a)
    return x * c + y * s, y * c - x * s


def circ(a):
    return np.array([math.cos(a), math.sin(a)], dtype=F)


class Ink:
    def __init__(self, width, height, scale=2):
        self.w, self.h, self.ss = width, height, scale
        x = (np.arange(width * scale, dtype=F) + 0.5) / (width * scale * 0.5) - 1
        y = (np.arange(height * scale, dtype=F) + 0.5) / (height * scale * 0.5) - 1
        self.x, self.y = np.meshgrid(x, y)
        self.r = np.hypot(self.x, self.y)
        self.a = np.arctan2(self.y, self.x)
        self.rgb = np.zeros((height * scale, width * scale, 3), dtype=F)

    def light(self, c, l):
        for k, v in enumerate(c):
            self.rgb[:, :, k] += l * v

    def glow(self, c, power, radius, x=0.0, y=0.0, aspect=1.0):
        d2 = (self.x - x) ** 2 + ((self.y - y) / aspect) ** 2
        self.light(c, power * np.exp(-d2 / (radius * radius)))

    def lens(self, c, power, w, h, x=0.0, y=0.0, angle=0.0):
        u, v = rotate(self.x - x, self.y - y, angle)
        # A thin anamorphic streak with a broad, dim diffraction skirt.
        self.light(
            c, power * (gauss(u / w) * gauss(v / h) + 0.23 * gauss(u / (0.55 * w)) * gauss(v / (h * 4)))
        )

    def stroke(self, a, b, radius, c, power=1.0, taper=0.85, bloom=0.07):
        if power < 0.002 or radius < 0.0001:
            return
        x1, y1 = a
        x2, y2 = b
        w, h = self.ss * self.w * 0.5, self.ss * self.h * 0.5
        pad = radius * (5 if bloom else 2) + 1 / min(w, h)
        l = max(0, int((1 + min(x1, x2) - pad) * w))
        r = min(int(2 * w), int((1 + max(x1, x2) + pad) * w) + 1)
        t = max(0, int((1 + min(y1, y2) - pad) * h))
        e = min(int(2 * h), int((1 + max(y1, y2) + pad) * h) + 1)
        if l >= r or t >= e:
            return
        x = self.x[t:e, l:r] - x1
        y = self.y[t:e, l:r] - y1
        u, v = x2 - x1, y2 - y1
        f = clamp((u * x + v * y) / max(0.000001, u * u + v * v))
        d = ((x - u * f) ** 2 + (y - v * f) ** 2) / (radius * radius)
        strength = power * (1 - taper * f)
        q = strength * np.exp(-d)
        if bloom:
            q += strength * bloom * np.exp(-0.11 * d)
        for k, v0 in enumerate(c):
            self.rgb[t:e, l:r, k] += q * v0

    def fan(
        self,
        time,
        seed,
        count,
        c,
        radius=0.8,
        origin=(0, 0),
        span=TAU,
        angle=0.0,
        fall=0.0,
        strength=1.0,
        size=0.008,
        drag=2.0,
        bias=0.0,
    ):
        rand = rng(seed)
        for _ in range(count):
            a, speed, birth, length, lum, thick = rand.random(6)
            z = (time - birth * 0.21) * (0.84 + 0.52 * speed)
            if not 0 < z < 1:
                continue
            d = circ((a - 0.5) * span + angle)
            life = (1 - z) ** drag
            s = radius * (0.35 + 0.65 * speed)
            p = origin + d * (bias + s * (1 - (1 - z) ** 1.74)) + np.array([0, fall * z * z])
            trail = (0.035 + length**2 * 0.32) * life
            last = p - d * trail * s - np.array([0, fall * 2 * z * trail])
            self.stroke(p, last, size * (0.44 + thick * 0.93), c, strength * (0.33 + 1.6 * lum) * life)
            if thick > 0.81:
                self.stroke(p, p, size * 2, WHITE, 0.6 * strength * life)

    def finish(self):
        # Composite in scene light and downsample before the display curve.
        h, w, n = self.h, self.w, self.ss
        q = np.maximum(self.rgb, 0).reshape(h, n, w, n, 3).mean(axis=(1, 3))
        rgb = 1 - np.exp(-q * 1.48)
        # Evaluate falloff on the final pixel centres rather than the first subsample.
        edge = np.maximum(
            abs((np.arange(w) + 0.5) * 2 / w - 1)[None, :], abs((np.arange(h) + 0.5) * 2 / h - 1)[:, None]
        )
        rgb *= (1 - smooth(0.84, 0.982, edge))[:, :, None]
        return np.rint(clamp(rgb) * 255).astype("u1")


def glint(im, x, y, w, power, c, rot=0.0):
    x, y = im.x - x, im.y - y
    u, v = rotate(x, y, rot)
    d, e = abs(u) / w, abs(v) / w
    f = clamp(1 - np.sqrt(d * 0.87) - np.sqrt(e * 1.1))
    im.light(c, power * (f**2 * 2.11 + 0.33 * gauss(np.hypot(d, e) / 0.51)))
    im.light(WHITE, power * gauss(d / 0.122) * gauss(e / 0.122))


def stream(im, points, colour, width, power, core=0.38):
    """A broken filament with a leading edge, cold tail and soft fringe."""
    for j, (a, b) in enumerate(zip(points, points[1:])):
        f = (j + 0.43) / (len(points) - 1)
        s = power * (1.0 - f) ** 0.83
        w = width * (1.0 - 0.72 * f)
        im.stroke(a, b, w * 2.3, colour, s * 0.22, 0.33, 0.17)
        im.stroke(a, b, w, colour, s * 0.9, 0.36)
        if core:
            im.stroke(a, b, w * 0.41, WHITE, core * s, 0.58)


def glass(im, a, b, radius, dye, light, seed):
    """A split prism with an asymmetric bevel and a rough refraction plane."""
    u, v = b[0] - a[0], b[1] - a[1]
    length = math.hypot(u, v)
    if length < 0.018 or light < 0.001:
        return
    x, y = im.x - a[0], im.y - a[1]
    q, d = (x * u + y * v) / (length * length), (x * v - y * u) / length
    tip = 0.69 + 0.116 * math.sin(seed * 4.7)
    w = radius * np.maximum(0.02, np.minimum(0.42 + q * 0.79, (1.0 - q) / (1.0 - tip)))
    s = d / w
    inside = smooth(-0.01, 0.075, q) * smooth(1.0, 0.962, q) * smooth(1.04, 0.89, abs(s))
    ridge = s + 0.15 - 0.41 * math.sin(seed) * q
    facet = smooth(-0.023, 0.023, ridge)
    refract = fractal((q + 0.12 * s) * 6 + seed * 3, s * 1.34 + q * 0.94, 3)
    cap = smooth(tip - 0.03, tip + 0.035, q + 0.14 * s)
    edge = gauss((abs(s) - 0.92) / 0.091) + gauss(ridge / 0.095)
    shard = (0.056 + 0.22 * facet + 0.12 * refract + 0.21 * cap) * (0.5 + q * 0.83)
    im.light(dye, inside * (shard + edge * 0.64) * light)
    im.light(
        (0.7, 0.91, 1.0), inside * light * (0.54 * edge + 0.14 * cap + 0.31 * smooth(0.59, 0.85, refract))
    )
    im.stroke(
        b,
        (b[0] - u * 0.211 + v * radius * 0.5 / length, b[1] - v * 0.211 - u * radius * 0.5 / length),
        0.006,
        (0.8, 0.94, 1.0),
        light,
        0.54,
        0.14,
    )


@lru_cache(2)
def turbulence(seed):
    """Periodic 3-D fBm with a smooth low frequency displacement field."""
    rand = rng(seed)
    n = 128
    p = np.arange(n, dtype=F) / n
    grid = np.array(np.meshgrid(p, p, p, indexing="ij"), dtype=F)
    table = np.zeros((n, n, n), dtype=F)
    for m, w in ((5, 0.52), (11, 0.32), (23, 0.22), (47, 0.155), (97, 0.10)):
        small = rand.standard_normal((m, m, m), dtype=F)
        table += ndi.map_coordinates(small, grid * m, mode="grid-wrap", order=3) * w
    return table


def roil(table, x, y, z):
    return ndi.map_coordinates(table, (z, y, x), order=1, mode="grid-wrap", prefilter=False)


def fireball(im, t, idx):
    # March through an expanding 3-D plume. Fine eddies are carried with the
    # fluid instead of resampling unrelated noise on consecutive frames.
    seed = 4711 + 357 * idx
    rand = rng(seed)
    base = turbulence(seed)
    speed = 1.12 if idx == 4 else 1.15 if idx == 27 else 0.93
    age = t * speed
    lift = (0.25 if idx == 4 else 0.35 if idx == 27 else 0.16) * age**1.34
    rad = (0.78 if idx != 25 else 0.85) * (1 - np.exp(-7.5 * (age + 0.023)))
    # One ray per final texel, with a fixed depth jitter. Rays are clipped
    # before evaluating the noise so the first flash stays inexpensive.
    res = 52
    half = im.w // 2
    px = int(min(half, math.ceil((rad * 1.22 + lift) * half)))
    n = px * 2
    x = (np.arange(n, dtype=F) + 0.5 - px) / (half * rad)
    y = x + lift / rad
    z = (np.arange(res, dtype=F) + 0.5 - res * 0.5) * (2.32 / res)
    z, y, x = np.meshgrid(z, y, x, indexing="ij")
    # Crop the same jitter field each frame. Varying the crop must not
    # advance the random stream that fixes the shape of the lobes.
    jitter = rng(seed + 121).uniform(-0.32, 0.32, (im.h, im.w)).astype(F)
    z += jitter[half - px : half + px, half - px : half + px] * (2.32 / res)
    # Shape the shock front with a centre lobe and oblique, detached jets.
    u = x * 1.03 - y * 0.09
    v = y * 1.13 + x * 0.08
    r = np.sqrt(u * u + v * v + z * z)
    roll = (1.0 - np.minimum(1.0, r)) * age * 2.5
    a, b = np.cos(roll), np.sin(roll)
    qx = (u * a + z * b) * 56 + 47 + age * 3
    qy = v * 54 + 53 + age * 19
    qz = (z * a - u * b) * 56 + 51 + age * 8
    sw = roil(base, qx * 0.56, qy * 0.55, qz * 0.54)
    fold = roil(base, qx + sw * 7, qy - sw * 5, qz + sw * 4)
    detail = roil(base, qx * 2.8 - 7 * fold, qy * 2.8 + 3 * sw, qz * 2.8 + 5 * fold)
    cloud = 0.68 - r
    for j in range(10):
        angle = j * TAU / 10 + rand.uniform(-0.25, 0.25)
        d = rand.uniform(0.34, 0.68)
        sx = d * math.cos(angle)
        sy = d * math.sin(angle) - (0.12 if j >= 5 else 0)
        sz = rand.uniform(-0.31, 0.31)
        shape = rand.uniform(0.18, 0.365)
        lobe = shape - np.sqrt((u - sx) ** 2 + (v - sy) ** 2 + (z - sz) ** 2)
        np.maximum(cloud, lobe, out=cloud)
    # A cool, optically dense skin masks fragments of a much hotter interior.
    fuel = cloud + 0.146 * fold + 0.071 * sw + 0.061 * detail
    density = smooth(-0.04, 0.12, fuel) * (1.2 + 0.58 * clamp(sw + 0.4))
    heat = (
        0.76
        + 0.48 * math.exp(-age * 19.0)
        - age * 1.092
        + 0.47 * fold
        + 0.174 * detail
        - 0.29 * sw
        + 0.49 * fuel
        - 0.23 * r
    )
    heat += 0.095 if idx == 27 else -0.04 if idx == 25 else 0.0
    extinction = density * (0.18 + 0.39 * smooth(0.46, 0.06, heat))
    transmission = np.exp(-np.cumsum(extinction, axis=0) + extinction)
    weights = transmission * (-np.expm1(-extinction))
    # The bright core breaks up into incandescent cracks, then a dark wall
    # of soot. Use only scattered light for the additive part of the ashes.
    temp = clamp(heat)
    curtain = 1 - smooth(0.51, 1.08, age)
    scattering = (0.028 + 0.107 * clamp(0.31 + sw - v)) * curtain
    rgb = np.empty((n, n, 3), dtype=F)
    for c, (knee, white, gain, scatter) in enumerate(
        ((0.045, 0.62, 1.79, 1.0), (0.27, 1.0, 0.89, 0.81), (0.63, 1.17, 0.52, 0.74))
    ):
        emission = (
            smooth(knee, white, temp) ** 1.63 * gain
            + max(0.0, 1.0 - age * 7.5) * smooth(0.65, 1.3, heat) * 0.74
        )
        rgb[:, :, c] = np.sum((emission * curtain + scattering * scatter) * weights, axis=0)
    q = (half - px) * im.ss
    im.rgb[q : q + n * im.ss, q : q + n * im.ss] += np.repeat(
        np.repeat(rgb, im.ss, axis=0), im.ss, axis=1
    )
    # Carbon-rich smoke streaks, ejecta and entrained sparks travel ahead
    # of the fire. The direction groups are persistent, not radial spokes.
    debris = rng(seed + 17)
    for k in range(14):
        alpha = debris.uniform(-3.1, 2.9)
        axis = circ(alpha)
        normal = np.array((-axis[1], axis[0]), dtype=F)
        vel = debris.uniform(0.81, 1.32)
        dist = vel * (1 - math.exp(-9.4 * (t + 0.01)))
        if k < 7:
            s = im.x * axis[0] + im.y * axis[1]
            d = im.x * normal[0] + im.y * normal[1]
            u = s / max(0.05, dist)
            ns = fractal(s * 12.0 - dist * 6.0, d * 17.0 + k * 13.0, 4)
            mask = (
                smooth(0.35, 0.79, u)
                * smooth(1.14, 0.90, u + 0.23 * (ns - 0.45))
                * gauss((d + 0.098 * u * (ns - 0.52)) / (0.008 + (0.052 + t * 0.09) * clamp(u)))
            )
            im.light((1.0, 0.57, 0.24), mask * (0.21 + 1.2 * ns**2) * max(0.0, 1.0 - 2.44 * t))
        for _ in range(11):
            offset, span, twinkle, mass, value = debris.random(5)
            a = circ(alpha + (offset - 0.5) ** 3 * 3.8)
            age2 = t + 0.015 + span * 0.03
            tip = a * (0.73 + span * 0.45) * vel * (1 - math.exp(-9.0 * age2)) + (
                0.0,
                mass * age2**2 * 0.54,
            )
            tail = (
                tip
                - a * (0.008 + (0.08 + 0.24 * twinkle) * math.exp(-8 * age2))
                - (0.0, mass * age2 * 0.022)
            )
            strength = (
                (0.39 + 2.1 * value)
                * (1.0 - t) ** 1.16
                * (0.23 + 0.77 * math.cos(k + span * 32 + t * 15) ** 2)
            )
            im.stroke(
                tip, tail, 0.003 + 0.007 * mass**3, (1.0, 0.26 + 0.46 * mass, 0.11), strength, 0.94, 0.17
            )
    im.glow((1.0, 0.19, 0.026), 0.26 * math.exp(-t * 6.0), 0.24 + rad * 0.75, y=-lift)


def caustic(im, t):
    """Pressure impact. Stretch lobes into sheets, then break them into beads."""
    x, y = im.x, im.y
    rand = rng(23785)
    age = t + 0.065
    stretch = 1 - math.exp(-6.2 * age)
    melt = smooth(0.112, 0.427, t)
    gravity = 1.18 * t * t
    # Fan out to one side of the armour, with two counter-jets.
    jets = (
        (-2.34, 0.61, 0.11, 0.79),
        (-1.83, 0.42, 0.045, 1.0),
        (-1.22, 0.93, 0.073, 0.79),
        (-0.83, 0.97, 0.148, 1.22),
        (-0.62, 0.75, 0.061, 0.96),
        (-0.26, 1.02, 0.062, 0.95),
        (0.12, 0.79, 0.072, 1.13),
        (0.66, 0.54, 0.117, 0.92),
        (1.60, 0.48, 0.045, 0.62),
        (2.63, 0.73, 0.14, 0.78),
        (-2.97, 0.88, 0.051, 0.97),
    )
    mask = np.zeros_like(x)
    beads = []
    for i, (theta, length, size, speed) in enumerate(jets):
        axis = circ(theta)
        s = length * (1.0 - np.exp(-speed * 5.75 * age))
        u = x * axis[0] + (y - gravity * 0.59) * axis[1]
        d = -x * axis[1] + (y - gravity * 0.59) * axis[0]
        q = clamp(u / max(s, 0.001))
        d += 0.125 * math.sin(theta * 3.4 + 1) * s * (q * q - q) + 0.036 * np.sin(u * 14 + i) * q
        th = size * (0.7 + 0.4 * stretch) * (0.24 + 0.88 * (1.0 - q) ** 2 + 0.18 * np.cos(13 * q + i))
        tip = u - s
        md = (
            gauss(d / (0.004 + th * (1.0 - 0.96 * melt)))
            * smooth(-0.04, 0.04, u)
            * smooth(0.016, -0.089, tip)
            * smooth(0.50, 0.21, t + 0.085 * np.sin(11 * q + i))
        )
        mask += md
        # Detached drops follow ballistic arcs. Preserve the bright rim while
        # their silhouettes contract or stretch in the direction of travel.
        for k in range(8):
            da, vel, r, birth, g, twist = rand.random(6)
            time = max(0.0, age - birth * 0.159)
            if time <= 0.0 or t > 0.79 + 0.23 * twist:
                continue
            a = theta + (da - 0.5) * (0.32 if k else 0.07)
            dx, dy = circ(a)
            dist = length * (1.02 if k == 0 else 0.23 + 0.99 * vel) * (1 - math.exp(-4.6 * time * speed))
            fx = dx * dist + 0.09 * math.sin(theta * 4) * time
            fy = dy * dist + (0.71 + g * 1.69) * time * time
            r = (0.009 + r**2 * 0.037 if k == 0 else 0.005 + r**3 * 0.023) * (0.75 + 0.35 * twist)
            ax = math.atan2(dy * math.exp(-4.6 * time) + 0.78 * g * time, dx * math.exp(-4.6 * time))
            w, h = rotate(x - fx, y - fy, ax)
            smear = r * (1.02 + 2.1 * math.exp(-4.6 * time)) + 0.015 * g * time
            ball = np.exp(-((w / smear) ** 2 + (h / r) ** 2))
            if k < 4:
                mask += ball * 1.27
            else:
                beads.append((ball, r))
    # Curl the perforated leading edge of the film into isolated ligaments.
    rip = fractal(13 * x + 1.2 * t, 13 * y - 3.9 * t, 4)
    p = (x - 0.03 * stretch) / (0.087 + 0.13 * stretch)
    q = (y + 0.07 * stretch - 0.46 * gravity) / (0.056 + 0.108 * stretch)
    core = np.exp(-p * p - q * q) * smooth(0.31, 0.055, t)
    mask += core * (0.76 + 1.26 * rip)
    mask *= 0.51 + 1.07 * rip
    mask -= smooth(0.16, 0.44, t) * smooth(0.49, 0.81, rip) * 0.71
    liquid = smooth(0.28, 0.86, mask)
    # Surface curvature, edge reflection and a lace of bright thin rims.
    gy, gx = np.gradient(ndi.gaussian_filter(liquid, 1.16))
    nz = 1.0 / np.sqrt(1 + 321 * (gx * gx + gy * gy))
    nx, ny = -18 * gx * nz, -18 * gy * nz
    key = clamp(-0.43 * nx - 0.69 * ny + 0.58 * nz)
    rim = smooth(0.14, 0.38, mask) * smooth(0.68, 0.34, mask)
    fade = 1.0 - smooth(0.60, 1.11, t)
    body = (0.55 * liquid + 0.83 * rim) * fade
    im.light((0.056, 0.53, 0.002), body * (0.54 + 0.46 * rip))
    im.light((0.38, 1.0, 0.014), body * ((1.0 - nz) ** 1.5 * 1.42 + key**4))
    im.light((0.85, 1.0, 0.53), key**22 * liquid * 3.4 * fade)
    im.light((0.37, 1.0, 0.014), ndi.gaussian_filter(body, 5.0) * 0.22)
    for ball, r in beads:
        im.light((0.48, 1.0, 0.055), ball * (0.69 + 21 * r) * fade)
    # The fine front shears off in the direction of the two strongest jets.
    for k, theta in enumerate((-0.78, -2.92, -1.38)):
        im.fan(
            t + 0.127,
            101 + k,
            54,
            (0.45, 0.93, 0.025),
            1.12,
            (0.0, 0.0),
            0.58,
            theta,
            0.81,
            1.51,
            0.007,
            0.96,
        )
    # Atomized, drifting vapour. A patchy olive-yellow scatter is visible
    # through the holes, with the target still legible behind it.
    v = fractal(x * 4 - t * 0.52, y * 5 + t * 1.4)
    mist = gauss((x - 0.09 * t) / (0.23 + 0.48 * t)) * gauss((y + 0.24 * t) / (0.14 + 0.56 * t))
    density = smooth(0.31, 0.81, v + 0.17 * rip) * (0.12 + 0.37 * melt) * (1.0 - 0.88 * t) * mist
    im.light((0.24, 0.73, 0.018), density)
    im.light((0.65, 1.0, 0.18), core * (0.38 + 0.39 * rip) * math.exp(-8.0 * t))


def channel(im, a, b, seed, thick, power, forks=2):
    """Dielectric branch with broad blue penumbra and white-hot narrow core."""
    rand = rng(seed)
    a, b = np.array(a, dtype=F), np.array(b, dtype=F)
    size = np.linalg.norm(a - b)
    pts = [a, b]
    for k in range(4 if size > 0.43 else 3):
        out = [a]
        for left, right in zip(pts, pts[1:]):
            dx, dy = right - left
            mid = left + (right - left) * rand.uniform(0.29, 0.68)
            mid += np.array((-dy, dx), dtype=F) * rand.normal(0.0, 0.182)
            out.extend([mid, right])
        pts = out
    for k, (left, right) in enumerate(zip(pts, pts[1:])):
        f = k / (len(pts) - 1)
        w = max(0.0029, thick * (1 - f * 0.59))
        v = power * (0.61 + rand.random() * 0.51) * (1.0 - f * 0.39)
        im.stroke(left, right, w * 4.4, (0.071, 0.22, 1.0), v * 0.182, 0.30, 0.14)
        im.stroke(left, right, w * 1.8, (0.055, 0.61, 1.0), v * 0.72, 0.28, 0.16)
        im.stroke(left, right, w * 0.78, (0.82, 0.97, 1.0), v * 1.92, 0.42)
        if forks and k in (2, 5, 10):
            side = -1 if rand.random() < 0.5 else 1
            tip = (
                left
                + (b - a) * rand.uniform(0.084, 0.22)
                + side * np.array([b[1] - a[1], a[0] - b[0]]) * rand.uniform(0.065, 0.25)
            )
            channel(im, left, tip, seed * 33 + k, w * 0.64, v * 0.56, forks - 1)


def discharge(im, t, j, vertical):
    # An ionized path can be struck a second time. The small corona flickers
    # independently of its hot conductor. Late frames carry cooling filaments.
    amps = (1.14, 0.84, 0.39, 1.0, 0.52, 0.32, 0.61, 0.22, 0.09)
    groups = (0, 0, 1, 2, 2, 3, 4, 4, 5)
    origin = np.array([0.008, 0.589 if vertical else -0.014], dtype=F)
    seed = 547 + groups[j] * 279
    rand = rng(seed)
    amp = amps[j]
    if vertical:
        channel(im, (0.139, -1.08), origin, seed + 107, 0.031, amp * 1.76)
        channel(im, (-0.242, -1.03), origin + (0.0, 0.01), seed + 446, 0.013, amp * 0.72, 1)
        im.glow((0.07, 0.37, 1.0), amp * 0.52, 0.155, x=0.033, y=0.0, aspect=5.2)
        reach = [(-2.58, 0.83), (-2.95, 0.61), (-0.56, 0.76), (-0.10, 0.84), (2.93, 0.53), (0.45, 0.59)]
    else:
        reach = [(-2.21, 0.97), (-0.46, 0.84), (0.88, 0.73), (2.94, 0.87), (-1.07, 0.48), (1.94, 0.56)]
    for k, (theta, d) in enumerate(reach):
        end = origin + circ(theta + rand.uniform(-0.26, 0.26)) * d * (1 - 0.38 * t)
        if vertical:
            end[1] = min(end[1], 0.92)
        if k > 3 and j in (2, 4, 7):
            continue
        channel(
            im, origin, end, seed * 16 + k, 0.015 if k < 2 else 0.009, amp * (1.2 if k < 2 else 0.74), 1
        )
    x, y = im.x - origin[0], im.y - origin[1]
    gas = fractal(4 * x + 1.7 * t, 6 * y + t * 0.84)
    air = gauss(np.hypot(x, y) / (0.31 + t * 0.23))
    im.light((0.114, 0.29, 1.0), 0.52 * amp * air * (gas + 0.2))
    im.glow((0.38, 0.79, 1.0), amp * 0.92, 0.135, x=origin[0], y=origin[1], aspect=0.71)
    im.lens((0.64, 0.88, 1.0), amp * 1.31, 0.40, 0.014, origin[0], origin[1], -0.106)
    # Three thin sprays of burned metal rather than a regular star.
    for k, a in enumerate((-0.98, 2.82, 0.23)):
        im.fan(t + 0.09, 54 + k, 21, (0.33, 0.73, 1.0), 0.91, origin, 0.6, a, 0.27, 1.88, 0.005, 1.4)


def freeze(im, t):
    x, y = im.x, im.y
    rand = rng(3471)
    spread = 0.14 + 0.79 * (1.0 - math.exp(-6.7 * t))
    rise = 0.24 + 0.76 * ease(t * 2.32)
    melt = smooth(0.41, 0.97, t)
    # Frost creeps out from a series of faults on the floor.
    grain = fractal(x * 8 + 9.0, y * 13 + 0.84 * t, 5)
    for k in range(9):
        d = circ(k * 2.41 + rand.uniform(-0.20, 0.20))
        p = np.array((0.0, 0.437), dtype=F)
        for m in range(6):
            q = p + d * spread * (0.065 + 0.11 * rand.random()) * (1.0, 0.31)
            q += rand.uniform(-0.049, 0.049, 2) * (0.6, 0.31)
            im.stroke(p, q, 0.005, (0.37, 0.78, 1.0), (1.0 - m / 7) * (0.82 - melt * 0.64), 0.32, 0.35)
            p = q
    # Main fracture on one side and secondary frozen ribs on the other.
    pillars = (
        (-0.38, 0.50, -0.91, 0.039, 0.102),
        (0.19, 0.47, 0.69, -0.22, 0.081),
        (-0.27, 0.43, -0.381, -0.38, 0.092),
        (0.11, 0.44, 0.354, -0.807, 0.171),
        (0.31, 0.44, 0.58, 0.01, 0.087),
        (-0.04, 0.48, -0.15, -0.12, 0.114),
        (-0.18, 0.56, -0.71, 0.29, 0.108),
        (0.21, 0.56, 0.58, 0.18, 0.081),
    )
    for k, (ax, ay, bx, by, w) in enumerate(pillars):
        u = ease((t * 0.95 + 0.068 - 0.045 * (k % 4)) * 2.82)
        strength = (1.0 - smooth(0.345 + 0.066 * ((k * 7) % 5), 0.706 + 0.059 * ((k * 7) % 5), t)) * (
            0.44 + 0.91 * u
        )
        a = np.array([ax, ay])
        b = a + np.array([bx - ax, by - ay]) * u * (1.0 - melt * 0.24)
        glass(im, a, b, w * rise, (0.08, 0.53, 1.0), strength, k + 33)
        im.glow((0.41, 0.82, 1.0), strength * 0.24, 0.071, x=b[0], y=b[1])
    for k in range(34):
        a, s, l, delay, fall = rand.random(5)
        age = max(0.0, t - 0.03 - delay * 0.46)
        d = circ(-0.18 - 2.67 * a)
        p = (s - 0.5) * 0.37, 0.42
        p = p + d * (0.82 + 0.79 * s) * (1.0 - math.exp(-3.23 * age)) + (0.0, age**2 * fall * 1.27)
        q = p + circ(a * 7 + age * (12 * fall + 3)) * (0.036 + 0.09 * l)
        glass(
            im, p, q, 0.012 + 0.019 * s, ICE, smooth(0.0, 0.11, age) * smooth(0.79, 0.17, age) * 1.53, k
        )
    dust = (
        smooth(0.26, 0.68, grain)
        * gauss(x / (spread + 0.12))
        * gauss((y - 0.49 + 0.13 * t) / (0.119 + 0.226 * t))
    )
    im.light((0.43, 0.77, 1.0), dust * (1.0 - 0.85 * t) * 0.56)
    im.fan(t + 0.112, 421, 84, ICE, 1.04, (0, 0.43), 3.21, -1.57, 0.81, 1.9, 0.008, 1.26)
    im.glow(ICE, 0.61 * math.exp(-t * 11), 0.17, y=0.40)


def abyss(im, t):
    # A small, almost dark centre. Faster inner strands orbit inside a
    # much slower, inclined stream. All angular terms close at one turn.
    x, y = rotate(im.x, im.y, -0.27)
    r = im.r
    phase = t * TAU
    v = y / 0.33
    disc = np.hypot(x, v)
    a = np.arctan2(v, x)
    p = a + phase + 3.9 * disc
    f = fractal(np.cos(p) * 3.8 + disc * 7.1, np.sin(p) * 4.1 + 9.2 * disc, 5)
    breakage = smooth(0.23, 0.78, f)
    ripple = (0.74 + breakage * 0.46) * (0.5 + 0.5 * np.sin(p * 3.0 + np.sin(phase + disc * 8)) ** 2)
    hole = 0.202 + 0.013 * math.sin(phase)
    outer = smooth(hole - 0.018, hole + 0.03, r)
    haze = gauss((disc - 0.42) / 0.293) * outer
    im.light((0.21, 0.039, 0.83), haze * (0.069 + 0.68 * breakage**2))
    im.light((0.035, 0.58, 1.0), haze * smooth(0.32, 0.0, y) * ripple * breakage * 0.83)
    for offset in (0.0, 1.76, 4.09):
        lane = a + phase + offset + disc * 4.2
        u = disc - 0.536 - 0.137 * np.sin(lane * 2.0 + 0.64)
        thin = gauss((u + 0.052 * (f - 0.49)) / 0.024)
        gap = smooth(-0.21, 0.76, np.sin(lane))
        im.light((0.37, 0.095, 1.0), thin * gap * breakage * outer * 1.49)
    # Distorted halo and gas seen above and below the far edge.
    bend = 0.012 * np.sin(3 * im.a + phase) + 0.011 * np.sin(5 * im.a - phase)
    veil = fractal(x * 7 + math.cos(phase), y * 9 + math.sin(phase), 4)
    halo = r - hole - bend * 0.38
    im.light((0.38, 0.024, 1.0), gauss(halo / 0.093) * (0.33 + veil * 0.72) * outer)
    im.light((0.64, 0.33, 1.0), gauss(halo / 0.016) * (0.66 + 0.93 * veil))
    im.light((0.16, 0.48, 1.0), gauss((halo - 0.041) / 0.011) * smooth(0.2, -0.11, y) * 1.24)
    im.light((1.0, 0.22, 0.69), gauss((halo - 0.016) / 0.019) * smooth(-0.15, 0.25, y) * 0.91)
    im.rgb *= smooth(0.159, 0.194, r)[:, :, None]
    rand = rng(3336)
    for i in range(60):
        f, ori, _, tilt, gain = rand.random(5)
        age = (f + t) % 1.0
        path = []
        for k in range(6):
            e = age - k * 0.018
            dst = 0.207 + 0.652 * (1 - e) ** 1.9
            a = ori * TAU + e * 2.68 + e * e * 2.74
            shape = 0.25 + 0.59 * tilt
            p, q = rotate(dst * math.cos(a), dst * shape * math.sin(a), 0.27)
            if math.hypot(p, q) < 0.203:
                break
            path.append((p, q))
        stream(
            im,
            path,
            (0.35, 0.12, 1.0) if i % 3 else (0.10, 0.61, 1.0),
            0.004 + 0.004 * gain,
            (0.24 + 0.95 * gain) * math.sin(age * math.pi),
            0.17,
        )


def implode(im, t):
    # The last sweep collapses inward and breaks into an oblique shock front.
    s = smooth(0.0, 0.36, t)
    u, v = rotate(im.x, im.y, -0.182)
    r = np.hypot(u, v * 1.62)
    n = fractal(u * 9 + t * 3.2, v * 6 - t * 1.7)
    power = 1 - smooth(0.39, 1.05, t)
    wake = gauss((r - (0.79 - 0.73 * s) + 0.18 * (n - 0.52)) / 0.081)
    im.light((0.44, 0.035, 1.0), wake * (1.0 - s) * (n + 0.24))
    l = math.exp(-(((t - 0.34) / 0.14) ** 2))
    im.lens((0.79, 0.38, 1.0), 2.31 * l, 0.84, 0.014, angle=-0.182)
    im.glow((0.37, 0.059, 1.0), 1.56 * l, 0.211)
    im.glow((0.78, 0.72, 1.0), 1.21 * l, 0.06)
    if t > 0.24:
        radius = 0.12 + 0.77 * ease((t - 0.24) * 1.39)
        q = r - radius + 0.106 * (n - 0.48)
        im.light((0.41, 0.14, 1.0), gauss(q / 0.047) * (0.22 + 0.97 * n) * power)
        im.light((0.86, 0.76, 1.0), gauss(q / 0.013) * smooth(0.37, 0.74, n) * power)
    im.fan(t - 0.17, 632, 81, (0.69, 0.46, 1.0), 1.18, strength=2.4, size=0.006, drag=1.32)


def crimson(im, t, idx):
    rand = rng(1279 + idx)
    x, y = im.x, im.y
    lift = 1 - t
    if idx == 6:
        # A fan of suspended red droplets pushed through a ragged opening.
        u, v = rotate(x, y, -0.238)
        r = np.hypot(u, v * 1.49)
        dist = 0.126 + 0.521 * ease(t * 1.72)
        spatter = fractal(u * 7 - t, v * 10 + 3 * t, 5)
        w = fractal(u * 16 - 1, v * 16 + 2 * t, 4)
        shock = r - dist + 0.32 * (spatter - 0.5)
        shroud = gauss(shock / (0.11 + 0.158 * t)) * smooth(0.23, 0.77, spatter + 0.25 * (w - 0.44))
        im.light((1.0, 0.013, 0.033), shroud * lift * 1.47)
        im.light((1.0, 0.18, 0.05), gauss(shock / 0.025) * lift * 0.66 * smooth(0.41, 0.65, w))
        for k, theta in enumerate((-0.68, -0.33, 2.93, -1.85)):
            im.fan(t + 0.115, k + 715, 39, RED, 1.18, (0, 0), 0.79, theta, 0.57, 1.41, 0.012, 1.12)
        s = math.exp(-3.1 * t)
        im.lens((1.0, 0.59, 0.25), 1.43 * s, 0.77, 0.017, angle=-0.43)
        im.glow((1.0, 0.10, 0.032), s * 0.85, 0.155)
        im.fan(t + 0.15, 5179, 14, (1.0, 0.73, 0.42), 1.0, (0, 0), 0.31, -0.46, 0.31, 2.16, 0.008, 1.41)
    elif idx == 7:
        # Broken, backlit rivulets travel toward the shooter. Bright tips
        # lead the lower-luminance red ribbons and disappear in two pulses.
        for k in range(32):
            delay, sy, omega, phase, length, gain = rand.random(6)
            age = (t - delay * 0.21) * (0.92 + 0.41 * omega)
            if age <= 0 or age >= 1:
                continue

            def path(q):
                u = clamp(q)
                v = (sy - 0.5) * 1.64
                return (
                    0.14 + 0.44 * length - (0.78 + 1.24 * gain) * u,
                    0.33 * u
                    + v * (0.92 - u * 0.67)
                    + 0.12 * math.sin(phase * TAU + u * omega * 7) * math.sin(u * math.pi),
                )

            tip = path(age)
            pts = [path(age - i * (0.016 + length * 0.021)) for i in range(8)]
            s = math.sin(age * math.pi) * (0.57 + 0.62 * gain) * (0.82 + 0.24 * math.cos(4 * math.pi * t))
            stream(im, pts, (1.0, 0.024, 0.044), 0.004 + 0.011 * gain**3, s, 0.018)
            im.glow((1.0, 0.052, 0.037), s * 0.69, 0.045, tip[0], tip[1])
            im.stroke(tip, pts[1], 0.012, (1.0, 0.38, 0.31), s * 1.24)
        im.glow((0.95, 0.012, 0.026), 0.46 * math.exp(-5 * t), 0.29, x=0.17)
    else:
        # A pair of hooked blood spikes erupts out of the trailing wound.
        stain = fractal(x * 8 - 0.7 * t, y * 8 - 1.53 * t, 5)
        flow = gauss(x / 0.34) * gauss(y / 0.18) * smooth(0.21, 0.73, stain) * lift
        im.light((0.86, 0.006, 0.029), flow * 0.85)
        for k, theta in enumerate((-0.53, 0.272, -0.82, 0.54, -2.87)):
            age = clamp((t - 0.046 * k) * 1.32)
            if age <= 0:
                continue
            a = circ(theta)
            normal = circ(theta + math.pi * 0.5)
            l = (0.18 + 0.69 * ease(age * 1.6)) * (1.0 if k < 2 else 0.57 if k < 4 else 0.39)
            points = [
                a * l * (1.0 - i / 14.0) + normal * l * (0.128 if k % 2 else -0.176) * math.sin(i * 0.26)
                for i in range(15)
            ]
            for i, (p, q) in enumerate(zip(points, points[1:])):
                f = i / 14.0
                w = 0.007 + 0.119 * f * (1.0 - 0.79 * f)
                im.stroke(p, q, w, (0.89, 0.002, 0.016), (0.74 + 0.92 * f) * lift, 0.19, 0.16)
                im.stroke(
                    p + normal * 0.63 * w,
                    q + normal * 0.67 * w,
                    0.008,
                    (1.0, 0.12, 0.16),
                    1.91 * lift,
                    0.26,
                    0.08,
                )
            for i in range(15):
                size, speed, offset = rand.random(3)
                q = a * (l * (0.44 + 0.63 * speed)) + normal * (offset - 0.31) * 0.45 * age
                im.stroke(
                    q, q - a * (0.01 + size * 0.083), 0.006 + 0.012 * size, RED, 1.3 * lift, 0.87, 0.22
                )
        im.glow(RED, 0.96 * lift * lift, 0.218)
        im.glow((1.0, 0.19, 0.13), 1.27 * lift**4, 0.073)


def burn(im, t):
    # Advected tongue-shaped plumes share a periodic fuel bed. The two banks
    # have different heights, drift rates and dark cavities between them.
    x, y = im.x, im.y
    phase = t * TAU
    rand = rng(9801)
    heat = np.zeros_like(x)
    for i in range(6):
        p0, k, spread, tilt, h = rand.random(5)
        anchor = (i - 2.5) * 0.184 + (p0 - 0.5) * 0.116
        a = phase + k * TAU
        rise = 0.23 + 0.81 * max(0.0, 1.0 - abs(anchor) * 1.46) + 0.17 * math.cos(a)
        v = (0.54 - y + 0.08 * math.sin(a + i) + 0.072 * np.sin(x * 13 + a)) / (rise + 0.12 * h)
        plume = (
            x
            - anchor
            + v * 0.143 * math.sin(a)
            + np.sin(v * 6.0 - a) * 0.104 * v
            + v**2 * (tilt - 0.48) * 0.38
        )
        width = (0.091 + 0.11 * spread) * (0.25 + clamp(1.0 - v) ** 0.66)
        warp = fractal(5.0 * plume + math.sin(a), v * 3.1 + math.cos(a) + i * 14.0, 4)
        w = plume + 0.23 * (warp - 0.53)
        flame = gauss(w / width) * smooth(-0.11, 0.18, v) * smooth(1.19, 0.11, v + 1.09 * (0.49 - warp))
        heat = np.maximum(heat, flame * (1.19 - 0.23 * v))
    breakup = fractal(11 * x + math.sin(phase), 5 * y + math.cos(phase) + 0.14 * np.sin(11 * x), 4)
    heat = heat * (0.64 + 0.73 * breakup)
    im.light((1.0, 0.044, 0.002), smooth(0.018, 0.33, heat) * 1.24)
    im.light((1.0, 0.322, 0.004), smooth(0.32, 0.81, heat) * 1.25)
    im.light((1.0, 0.79, 0.105), smooth(0.66, 1.24, heat) * 1.44)
    im.light((1.0, 0.142, 0.022), ndi.gaussian_filter(heat, 9.0) * 0.51)
    for i in range(45):
        life, x0, w, g, twist = rand.random(5)
        u = (life + t) % 1
        x1 = (x0 - 0.5) * 1.12 + math.cos(twist * 5 + u * 6) * u * 0.21
        y1 = 0.45 - u * (0.87 + 0.57 * twist)
        im.stroke(
            (x1, y1),
            (x1 + math.cos(u * 4 + i) * 0.023, y1 + 0.026 + 0.072 * w),
            0.005 + 0.008 * g,
            (1.0, 0.36 + 0.33 * twist, 0.034),
            math.sin(u * math.pi) * (1.0 + g),
            0.72,
            0.29,
        )


def spores(im, t):
    # A low, asymmetric bank of spores, vapour pockets and bursting bubbles.
    x, y = im.x, im.y
    phase = TAU * t
    rand = rng(7965)
    u = x + 0.046 * math.cos(phase)
    v = (y - 0.277) * 2.9
    f = fractal(4.1 * u + math.cos(phase) * 0.32, 3 * v + math.sin(phase) * 0.46)
    w = fractal(7 * u + 0.62 * f, 6 * v + math.cos(phase) * 0.47)
    dist = np.hypot(u, v) + 0.44 * (f - 0.5)
    drift = smooth(0.96, 0.4, dist) * smooth(0.21, 0.75, f + 0.49 * (w - 0.5))
    im.light((0.026, 0.73, 0.124), drift * 0.47)
    im.light((0.18, 0.98, 0.039), gauss((dist - 0.71) / 0.082) * w**2 * 0.63)
    for i in range(26):
        b, vel, swirl, size, xt, depth = rand.random(6)
        s = (t + b) % 1.0
        px = (xt - 0.5) * 1.42 + 0.061 * math.sin(s * 4 + swirl * TAU)
        py = 0.338 - (0.24 + vel * 0.784) * s - 0.14 * depth
        radius = 0.014 + 0.064 * size**2 * (1.0 - s * 0.53)
        d = np.hypot(x - px, y - py) / radius
        light = 0.37 + 0.97 * size
        strength = light * math.sin(s * math.pi) ** 0.8
        im.light((0.08, 1.0, 0.2), strength * (gauss((d - 0.85) / 0.149) * 0.66 + gauss(d) * 0.14))
        im.glow((0.67, 1.0, 0.35), strength * 1.44, radius * 0.31, px - radius * 0.31, py - radius * 0.49)
        im.glow((0.086, 1.0, 0.18), strength * 0.25, radius * 1.5, px, py)
    # Wisps curl independently of the pool. Keep the top thin.
    h = fractal(5 * x + 0.54 * math.cos(phase * 2), 3 * y + 0.73 * math.sin(phase))
    wisp = smooth(0.31, 0.71, h) * gauss(x / 0.68) * gauss((y + 0.045) / 0.41)
    im.light((0.15, 0.72, 0.112), wisp * 0.25)


def aid(im, t, idx):
    rand = rng(3613 + idx)
    x, y = im.x, im.y
    strength = 1.0 - t
    if idx == 11:
        # A pearl with a broken crescent reflection. A warm trailing veil
        # carries the pulse out from the impact without bleaching the room.
        r = im.r
        radius = 0.12 + 0.657 * ease(t * 1.61)
        in_ball = clamp(1 - (r / radius) ** 2)
        angle = im.a
        grain = fractal(x * 4.6, y * 4.1 + t)
        limb = gauss((r - radius + 0.024 * (grain - 0.49)) / 0.024)
        arc = clamp(0.26 + 0.73 * np.sin(2.0 * angle - t * 4.0 + 0.5)) * smooth(0.16, 0.57, grain)
        im.light(
            (1.0, 0.65, 0.19),
            strength * (limb * (0.21 + 1.25 * arc) + gauss((r - radius) / 0.129) * 0.29 * arc),
        )
        im.light((1.0, 0.86, 0.43), in_ball * grain * 0.58 * strength)
        im.lens((1.0, 0.73, 0.29), 1.5 * strength**2, 0.89, 0.012, angle=-0.023)
        im.lens((1.0, 0.92, 0.67), 1.12 * strength**3, 0.51, 0.027, angle=1.55)
        im.glow((1.0, 0.79, 0.36), 1.04 * strength**2, 0.39)
        im.glow(WHITE, 2.16 * strength**1.7, 0.131)
        for i in range(37):
            theta, a, size, u = rand.random(4)
            q = circ(theta * TAU)
            tip = q * radius * (0.69 + a * 0.54)
            ray = tip - q * (0.028 + 0.14 * size) * strength
            im.stroke(tip, ray, 0.004 + 0.007 * u, (1.0, 0.86, 0.45), strength * (0.54 + u))
    elif idx == 12:
        # Glints chase an arc of ejected coins and hot brass.
        for k in range(35):
            a, b, c, s, delay = rand.random(5)
            u = t - delay * 0.16
            if u <= 0:
                continue
            v = circ(-0.26 - a * 2.7)
            p = v * (0.15 + 0.92 * b) * (1.0 - math.exp(-4.12 * u)) + (0.0, 0.73 * u * u)
            life = (1.0 - u) ** 1.14 * (0.16 + 0.84 * math.sin(a * TAU + u * 9) ** 2)
            if k % 3 == 1:
                glint(im, p[0], p[1], 0.064 + s * 0.158, life * 3.5, (1.0, 0.66, 0.057), 0.31 + c * 1.42)
                im.glow((1.0, 0.31, 0.011), life * 0.5, 0.057, p[0], p[1])
            else:
                im.stroke(
                    p,
                    p - v * (0.012 + 0.178 * c) * strength,
                    0.005 + 0.012 * s,
                    GOLD,
                    life * 1.87,
                    0.7,
                    0.27,
                )
        im.fan(
            t + 0.047, 4673, 64, (1.0, 0.48, 0.025), 1.15, (0.0, 0.0), 3.38, -1.57, 0.98, 2.5, 0.008, 1.68
        )
        glint(im, 0.031, 0.064, 0.35, 2.5 * strength**2, (1.0, 0.83, 0.29), 0.24)
        im.glow((1.0, 0.39, 0.043), 0.71 * strength**2, 0.25)
    else:
        # Nano mist spirals up from the feet. A few crisp white-green
        # crosses between stars read as healing even on a red-green display.
        for k in range(69):
            pos, turn, birth, w, h = rand.random(5)
            u = t - birth * 0.14
            if not 0 < u < 1:
                continue
            rad = (0.41 + 0.34 * turn) * (0.22 + 0.78 * ease(2.47 * u))
            a = pos * TAU + 2.62 * u
            p = rad * math.cos(a)
            q = 0.41 + rad * 0.292 * math.sin(a) - (0.44 + 1.14 * h) * u**1.27
            energy = math.sin(u * math.pi) ** 0.8 * (0.38 + w) * (0.55 + 0.45 * math.sin(k + u * 12) ** 2)
            if k % 11 == 0:
                size = 0.034 + 0.045 * w
                im.light(
                    MINT,
                    energy
                    * (
                        gauss((x - p) / size) * gauss((y - q) / 0.011)
                        + gauss((y - q) / size) * gauss((x - p) / 0.011)
                    )
                    * 1.59,
                )
            else:
                im.stroke(
                    (p, q),
                    (p + 0.018 * math.sin(a), q + 0.013 + 0.043 * w),
                    0.006 + 0.016 * w,
                    (0.26, 1.0, 0.77),
                    energy * 1.42,
                    0.7,
                    0.29,
                )
            if k % 4 == 0:
                im.glow((0.13, 1.0, 0.72), energy * 0.31, 0.074, p, q)
        for k in range(2):
            u = clamp(t * 1.49 - k * 0.23)
            rad = 0.12 + 0.66 * ease(u)
            r = np.hypot(x, (y - 0.39 + u * 0.18) * 3.24)
            dye = (0.044, 1.0, 0.56)
            n = fractal(6 * x, 9 * y + u)
            im.light(
                dye,
                gauss((r - rad + 0.039 * (0.49 - n)) / 0.032) * n * math.sin(u * math.pi) ** 0.65 * 1.11,
            )
        im.glow((0.033, 1.0, 0.61), 0.39 * strength, 0.38, y=0.28, aspect=0.52)


def finder(im, t):
    # Mechanical jaws close from the four corners in staggered pairs.
    power = 1.0 - smooth(0.58, 1.08, t)
    amber = (1.0, 0.27, 0.018)
    for k in range(4):
        a = k * math.pi * 0.5
        lock = ease(2.83 * t - k % 2 * 0.173)
        dist = (0.49 - 0.261 * lock) + 0.017 * math.sin(t * 16)
        delta = 0.098 + 0.064 * lock
        outer = np.array(rotate(-dist, -dist, a))
        for j in (0, 1):
            end = outer + np.array(rotate(delta * j, delta * (1 - j), a))
            im.stroke(outer, end, 0.019, amber, power * 1.73, 0.04, 0.32)
            im.stroke(outer, end, 0.006, (1.0, 0.86, 0.29), power * 1.22, 0.18)
        u = circ(a)
        p = u * (dist + 0.094)
        im.stroke(p, p + u * 0.11, 0.009, GOLD, power * 0.98)
        for j in range(5):
            if j > 3 and k % 2:
                continue
            b = a - 0.143 + j * 0.0715
            w = (0.49 + 0.19 * (1 - lock)) * circ(b)
            im.stroke(w, w + circ(b) * (0.047 if j == 2 else 0.026), 0.008, amber, power * 0.89)
    scan = 0.47 - 1.08 * ease(0.83 * t)
    im.lens((1.0, 0.38, 0.018), power * 1.18, 0.58, 0.009, y=scan)
    p = math.exp(-(((t - 0.36) / 0.21) ** 2))
    im.glow((1.0, 0.24, 0.009), p * 0.44, 0.21)
    im.glow((1.0, 0.87, 0.38), p * 1.1, 0.036)
    im.fan(t - 0.27, 1983, 18, GOLD, 0.63, strength=0.86, size=0.008)


def mach(im, t):
    # Refracted compression front with condensed water vapour and detached edges.
    x, y = rotate(im.x, im.y, -0.162)
    f = fractal(4.7 * x + t * 0.78, 5.6 * y - 1.47 * t, 5)
    detail = fractal(x * 17 + 2 * f, y * 18 - 3 * t, 4)
    r = np.hypot(x, y * 1.19)
    dist = 0.098 + 0.791 * ease(t)
    gap = r - dist + 0.113 * (f - 0.481) + 0.041 * (detail - 0.51)
    power = 1.0 - smooth(0.21, 1.07, t)
    thick = 0.063 + 0.102 * t
    bank = gauss((gap + 0.07) / thick) * smooth(0.22, 0.75, f + 0.47 * (detail - 0.5))
    im.light((0.45, 0.64, 1.0), bank * power * 0.85)
    im.light((0.56, 0.81, 1.0), gauss(gap / 0.016) * power * (0.28 + detail))
    im.light((0.16, 0.43, 1.0), gauss((gap - 0.037) / 0.021) * f * power * 0.6)
    im.glow((0.44, 0.62, 1.0), 1.28 * math.exp(-t * 7), 0.16)
    for k in range(3):
        im.fan(
            0.15 + t * 0.93,
            455 + k,
            43,
            (0.53, 0.72, 1.0),
            1.12,
            (0, 0),
            1.1,
            (k - 0.72) * 2.55,
            0.22,
            1.38,
            0.006,
            1.23,
            0.17,
        )


def shards(im, t, idx):
    # Shallow ricochet, straight perforation and a forward cone of fragments.
    # Ejecta start together then sort by speed and mass.
    rand = rng(1421 + 27 * idx)
    if idx == 16:
        lobes = ((-0.98, 0.73, 38), (-2.72, 0.39, 21), (-0.69, 0.17, 9))
        metal = (0.29, 1.0, 0.89)
    elif idx == 17:
        lobes = ((0.14, 0.79, 43), (-3.02, 0.38, 18), (-0.31, 0.22, 19))
        metal = (0.086, 0.39, 1.0)
    else:
        lobes = ((-1.01, 0.39, 22), (-0.51, 0.44, 28), (-0.14, 0.38, 18), (0.48, 0.45, 31))
        metal = (1.0, 0.39, 0.082)
    s = 1.0 - t
    for alpha, spread, count in lobes:
        for k in range(count):
            a, speed, delay, scatter, heavy, gain = rand.random(6)
            u = t + 0.041 - delay * 0.13
            if u <= 0:
                continue
            d = circ(alpha + (a - 0.5) * spread)
            range0 = 0.17 + 0.92 * speed
            r = range0 * (1.0 - math.exp(-6.1 * u))
            tip = d * r + (0.0, (0.23 + heavy * 0.47) * u * u)
            tail = (
                tip
                - d * (0.012 + (0.071 + 0.29 * scatter) * math.exp(-7.4 * u))
                - (0.0, u * heavy * 0.033)
            )
            power = (0.42 + gain * 2.51) * (1.0 - u) ** 1.55 * (0.84 + 0.33 * math.cos(19 * u + 5 * a))
            width = 0.003 + 0.012 * heavy**3
            col = metal if k % 4 else (1.0, 0.49, 0.11) if idx == 16 else (0.78, 0.89, 1.0)
            im.stroke(tip, tail, width, col, power, 0.93, 0.17)
            if k % 3 == 0:
                im.stroke(tip, tip - d * 0.016, width, WHITE, power * 0.58, 0.77, 0.12)
        d = circ(alpha)
        end = d * (0.26 + 0.51 * ease(t * 2.5))
        im.stroke((0.0, 0.0), end, 0.008, metal, 2.68 * s**3, 0.78, 0.27)
    if idx == 16:
        im.lens((0.7, 1.0, 0.91), 1.36 * s**3, 0.44, 0.024, angle=-0.93)
        im.lens((1.0, 0.69, 0.37), 0.66 * s**4, 0.31, 0.021, angle=0.37)
    elif idx == 17:
        pressure = gauss((im.y - 0.021) / (0.018 + 0.031 * t)) * gauss(im.x / 0.52)
        n = fractal(5 * im.x - 3 * t, 14 * im.y, 3)
        im.light((0.036, 0.32, 1.0), pressure * (0.64 + n * 0.71) * s**2)
        im.lens((0.32, 0.78, 1.0), 2.14 * s**2, 0.88, 0.014, angle=0.084)
        im.lens((0.62, 0.87, 1.0), 1.16 * s**3, 0.29, 0.013, angle=-1.46)
    else:
        for i in range(9):
            d = circ(-1.24 + i * 0.266)
            tip = d * (0.46 + 0.28 * rand.random()) * ease(t * 2 + 0.21)
            glass(
                im,
                tip,
                tip - d * (0.05 + 0.17 * rand.random()),
                0.025,
                (1.0, 0.33, 0.026),
                1.42 * s,
                i + 81,
            )
    im.glow(metal, 0.88 * s**3, 0.25, aspect=0.66)
    im.glow(WHITE, 1.31 * s**4, 0.079)


def reaper(im, t):
    rand = rng(998)
    for k, (angle, col) in enumerate(((-0.61, (0.41, 0.016, 0.92)), (0.94, (1.0, 0.032, 0.13)))):
        s = t - k * 0.142
        if s < 0:
            continue
        x, y = rotate(im.x, im.y, angle)
        lead = -0.94 + 1.93 * ease(s * 3.26 + 0.173)
        body = gauss(x / 0.73) * smooth(lead + 0.04, lead - 0.043, x)
        fold = 0.089 * x * x * (1 if k else -1)
        cut = y - fold
        veil = fractal(x * 8 - s * 4, cut * 9 + s, 4)
        decay = (1.0 - s) ** 1.57
        width = 0.021 + 0.044 * gauss(x / 0.31)
        im.light(col, gauss(cut / (width + 0.013)) * body * decay * (0.62 + 1.84 * veil))
        im.light((0.91, 0.57, 0.94), gauss(cut / 0.011) * body * decay * 1.26)
        im.light(col, gauss((cut + 0.027) / 0.213) * body * decay * smooth(0.29, 0.81, veil) * 0.69)
        for i in range(29):
            f, p, d, g = rand.random(4)
            u = s - p * 0.13
            if u <= 0:
                continue
            tip = (
                circ(angle + (f - 0.5) * 1.17) * (-1 if i % 2 else 1) * (0.031 + 0.85 * d) * ease(u * 2.3)
            )
            im.stroke(
                tip, tip - circ(angle) * (0.026 + g * 0.18) * decay, 0.005 + 0.009 * d, col, decay * 2.7
            )
    flash = math.exp(-(((t - 0.226) / 0.084) ** 2))
    im.glow((1.0, 0.026, 0.17), 1.24 * flash, 0.227)
    im.glow((1.0, 0.47, 0.84), 2.01 * flash, 0.074)


def final_round(im, t):
    # A jet of incandescent gas and two steep side vents at the muzzle.
    x, y = rotate(im.x, im.y, -0.174)
    n = fractal(6 * x - 3.7 * t, y * 7 - 0.76 * t, 5)
    edge = fractal(13 * x - 2 * t, 19 * y + 1.8 * t, 3)
    v = y + 0.145 * (n - 0.49)
    tip = 0.24 + 0.67 * ease(3.7 * t)
    fuel = smooth(-0.29, 0.04, x) * smooth(tip, tip - 0.43, x) * gauss(v / (0.086 + 0.16 * n + 0.031 * t))
    power = (1.0 - t) ** 1.28
    flame = clamp(fuel * (0.62 + 1.31 * edge)) * power
    im.light((1.0, 0.113, 0.001), smooth(0.086, 0.31, flame) * 1.3)
    im.light((1.0, 0.57, 0.034), smooth(0.31, 0.76, flame) * 1.27)
    im.light((1.0, 0.94, 0.42), smooth(0.54, 0.81, flame) * 1.16)
    for i, a in enumerate((-0.22, -1.26, -2.11, 1.34, 0.74)):
        im.fan(
            t + 0.116, 821 + i, 31, (1.0, 0.41, 0.061), 1.11, (0.0, 0.0), 0.44, a, 0.22, 2.41, 0.009, 1.37
        )
        d = circ(a)
        length = 0.49 if i else 0.92
        im.stroke((0, 0), d * length, 0.042, (1.0, 0.22, 0.011), 2.86 * power**2, 0.91, 0.21)
    im.glow((1.0, 0.27, 0.009), 1.52 * power**3, 0.16)
    im.lens((1.0, 0.81, 0.31), 1.11 * power**3, 0.73, 0.019, angle=-0.18)


def overdrive(im, t, j):
    origin = np.array((0.0, 0.0), dtype=F)
    energy = (1.0, 0.63, 0.91, 0.41, 0.93, 0.52, 0.78, 0.41, 0.22)[j]
    for k, (angle, radius) in enumerate(((-1.03, 0.84), (0.56, 0.63), (-2.56, 0.59), (-0.16, 0.89))):
        tip = circ(angle + 0.31 * math.sin(16 * t + k)) * radius * energy
        channel(im, origin, tip, 831 + 97 * k + 37 * (j // 2), 0.012, energy * 0.9, 1)
    im.rgb[:, :, 1] *= 0.71
    # A separate, hotter magenta edge follows the blue discharge.
    im.rgb[:, :, 0] += np.roll(im.rgb[:, :, 2], 4, axis=0) * 0.56
    im.glow((1.0, 0.023, 0.57), 0.84 * energy, 0.17)
    im.lens((1.0, 0.25, 0.65), 0.72 * energy, 0.56, 0.012, angle=-0.21)
    im.fan(t + 0.068, 735, 49, (1.0, 0.044, 0.63), 1.0, (0, 0), 1.88, -0.24, 0.22, 2.04, 0.006, 1.3)


def plasma(im, t):
    # A bore of green-white plasma punches through a blue ion front.
    x, y = rotate(im.x, im.y, -0.137)
    rand = rng(9983)
    u = 1.0 - t
    n = fractal(x * 4.6 - t * 2.0, y * 8 + t * 0.63, 5)
    jet = gauss(y / (0.035 + 0.04 * n)) * gauss(x / 0.61)
    im.light((0.05, 0.98, 0.87), jet * (0.76 + 1.94 * n) * u**2)
    im.lens((0.71, 1.0, 1.0), 1.57 * u**2, 0.85, 0.014, angle=-0.137)
    front = 0.043 + 0.7 * ease(1.44 * t)
    radius = np.hypot(x * 0.91, y)
    theta = np.arctan2(y, x)
    r = radius - front + 0.17 * (n - 0.57)
    e = gauss(r / 0.109) * smooth(0.29, 0.71, n)
    sides = abs(np.sin(theta)) ** 1.1
    im.light((0.018, 0.56, 0.85), sides * e * u * 1.37)
    im.light((0.15, 1.0, 0.83), gauss(r / 0.017) * u * sides * (0.43 + n))
    for k in range(5):
        a = rand.uniform(-1.53, 1.53)
        im.fan(t + 0.09, 314 + k, 27, (0.28, 1.0, 0.87), 1.03, (0, 0), 0.63, a, 0.12, 2.32, 0.006, 1.43)
    im.glow((0.058, 1.0, 0.83), 1.21 * u**2, 0.18)
    im.glow(WHITE, 2.27 * u**4, 0.097)


def jackpot(im, t):
    # Two colour fronts. The violet implosion leaves a dense curtain of
    # gold chips, each on its own trajectory, in the outer shock.
    rand = rng(41809)
    x, y = rotate(im.x, im.y, -0.14)
    n = fractal(x * 5 + 4.7 * t, y * 6.5 + 0.87 * t, 5)
    veins = fractal(x * 16 + n, y * 13 - t, 3)
    q = np.hypot(x, y * 1.31)
    fire = gauss((q - 0.56 * ease(1.9 * t) + 0.41 * (n - 0.51)) / 0.196)
    cloud = fire * smooth(0.26, 0.8, veins * 0.63 + 0.63 * n) * smooth(1.06, 0.29, t)
    im.light((0.55, 0.023, 1.0), cloud)
    im.light(
        (1.0, 0.53, 0.022),
        gauss((q - 0.75 * ease(2.1 * t) + 0.22 * (n - 0.5)) / 0.061)
        * smooth(0.31, 0.74, n)
        * smooth(0.97, 0.41, t),
    )
    s = math.exp(-(((t - 0.19) / 0.154) ** 2))
    im.lens((1.0, 0.61, 0.17), s * 1.81, 0.88, 0.021, angle=-0.14)
    im.glow((0.72, 0.066, 1.0), 1.37 * s, 0.31)
    im.glow((1.0, 0.83, 0.39), 2.19 * s, 0.147)
    for i in range(93):
        a, vel, w, spin, g = rand.random(5)
        u = (t + 0.03) * (1.0 + 0.21 * w)
        d = circ(TAU * a)
        radius = (0.35 + 0.79 * vel) * (1 - math.exp(-5.7 * u))
        p = d * radius + (0.0, u * u * 0.46)
        axis = circ(a * TAU + u * spin * 11.0)
        energy = (1 - t) ** 1.31 * (0.42 + 1.41 * math.cos(16 * u + g * TAU) ** 2)
        width = 0.004 + 0.012 * w
        im.stroke(
            p,
            p - axis * (0.011 + 0.035 * w),
            width,
            (1.0, 0.58, 0.031) if i % 4 else (0.58, 0.08, 1.0),
            energy,
            0.17,
            0.13,
        )
        if i % 4 == 0:
            glint(im, p[0], p[1], 0.073 + 0.09 * w, energy * 1.2, (1.0, 0.73, 0.067), spin * 2)
    im.fan(t + 0.052, 140, 62, (1.0, 0.69, 0.14), 1.04, strength=1.85, size=0.007, drag=1.37)


def warning(im, t):
    # Each real warning is a 75 ms, three-frame pulse. The red contacts
    # collapse before the shortest interval between two fuse events.
    power = 1.0 - 0.87 * t
    red = (1.0, 0.017, 0.009)
    im.glow(red, 0.91 * power, 0.42)
    im.glow((1.0, 0.20, 0.03), 1.65 * power, 0.179)
    im.glow((1.0, 0.82, 0.34), 2.88 * power, 0.069)
    im.lens(red, 1.03 * power, 0.74, 0.016)
    for side in (-1.0, 1.0):
        u = side * (0.41 - 0.21 * t)
        for v in (-1.0, 1.0):
            im.stroke((u, 0.0), (u + side * 0.129, v * 0.157), 0.026, red, 1.67 * power, 0.08, 0.21)
            im.stroke(
                (u + 0.116 * side, 0.0), (u + side * 0.245, v * 0.157), 0.013, red, power, 0.07, 0.12
            )


def utility(im, idx):
    white = (1.0, 1.0, 1.0)
    if idx == 29:
        im.glow(white, 1.84, 0.289)
        im.glow(white, 0.42, 0.62)
    elif idx == 30:
        im.light(white, gauss(im.y / 0.137) * 2.32 + 0.42 * gauss(im.y / 0.53))
    elif idx == 32:
        im.glow(white, 2.31, 0.139)
        im.lens(white, 1.12, 0.64, 0.062)
        im.lens(white, 0.31, 0.29, 0.036, angle=1.57)
    else:
        raise ValueError(idx)


def soot(im, t):
    """Coverage for TE_SMOKE. Embedded white at index 255 is tinted by the host."""
    x, y = im.x, im.y
    radius = 0.22 + 0.76 * (1 - math.exp(-6.1 * t))
    u, v = (x - 0.071 * t) / radius, (y + 0.054 * t) / radius
    r = np.hypot(u, v)
    bend = fractal(u * 2.68 + 7.2, v * 2.41 + t + 13.2) - 0.5
    shift = clamp(0.9 - r) * t * 1.4 + 0.66 * bend
    a, b = np.cos(shift), np.sin(shift)
    p, q = u * a + v * b, v * a - u * b
    low = fractal(4.7 * p + 13.0 + 1.42 * bend, 4.4 * q + 21.1 + t * 1.03 - 1.2 * bend, 5)
    high = fractal(14 * p + low * 1.41 - 0.72 * t, 12 * q - low + t * 2.5, 4)
    mask = 0.517 - r + 0.31 * bend
    for dx, dy, scale in (
        (-0.33, -0.39, 0.27),
        (0.13, -0.51, 0.30),
        (0.49, -0.07, 0.36),
        (-0.59, 0.12, 0.22),
        (-0.08, 0.23, 0.38),
        (0.23, 0.52, 0.25),
    ):
        mask = np.maximum(mask, scale - np.hypot(u - dx, v - dy))
    field = mask + 0.64 * (low - 0.5) + 0.25 * (high - 0.5)
    coverage = smooth(-0.13, 0.155, field) * (0.33 + 0.57 * low + 0.16 * high)
    coverage *= (0.39 + 0.57 * smooth(0.0, 0.25, t)) * (1.0 - smooth(0.24, 1.12, t))
    edge = np.maximum(abs(x), abs(y))
    coverage *= 1 - smooth(0.84, 0.975, edge)
    return np.rint(clamp(coverage.reshape(im.h, im.ss, im.w, im.ss).mean(axis=(1, 3))) * 255).astype("u1")


def pyro_haze(root, idx):
    w, h, n = SIZES[idx - 1]
    im = Ink(w, h)
    palette = np.repeat(np.arange(256, dtype="u1")[:, None], 3, axis=1)
    data = bytearray(
        struct.pack("<4siiifiiifiH", b"IDSP", 2, 2, 2, math.hypot(w, h) / 2.0, w, h, n, 0.0, 0, 256)
    )
    data.extend(palette.tobytes())
    for j in range(n):
        f = soot(im, (j + 0.25) / n)
        assert f.max() >= 7 and not f[[0, -1]].any() and not f[:, [0, -1]].any()
        data.extend(struct.pack("<iiiii", 0, -w // 2, h // 2, w, h))
        data.extend(f.tobytes())
    name = f"sprites/goldcraft/ench/e{idx:02}.spr"
    sha = store(root, name, data)
    print(name, n, len(data), sha[:12], 0.0, flush=True)
    return dict(
        id=idx, file=name, bytes=len(data), frames=n, width=w, height=h, sha256=sha, rms=0.0, maxError=0
    )


def compose(idx, j):
    w, h, total = SIZES[idx - 1]
    im = Ink(w, h, 3 if idx in (1, 3, 28) else 2)
    t = (j + 0.29) / total
    if idx in (4, 25, 27):
        fireball(im, t, idx)
    elif idx in (1, 28):
        discharge(im, t, j, idx == 28)
    elif idx == 3:
        caustic(im, t)
    elif idx == 2:
        freeze(im, t)
    elif idx == 5:
        abyss(im, t)
    elif idx == 26:
        implode(im, t)
    elif idx in (6, 7, 8):
        crimson(im, t, idx)
    elif idx == 9:
        burn(im, t)
    elif idx == 10:
        spores(im, t)
    elif idx in (11, 12, 13):
        aid(im, t, idx)
    elif idx == 14:
        finder(im, t)
    elif idx == 15:
        mach(im, t)
    elif idx in (16, 17, 18):
        shards(im, t, idx)
    elif idx == 19:
        reaper(im, t)
    elif idx == 20:
        final_round(im, t)
    elif idx == 21:
        overdrive(im, t, j)
    elif idx == 22:
        plasma(im, t)
    elif idx == 23:
        jackpot(im, t)
    elif idx == 24:
        warning(im, t)
    else:
        utility(im, idx)
    return im.finish()


def indexed(frames):
    rgb = frames.reshape(-1, 3)
    # Fixed 256-colour palette over the whole exposure. The restricted
    # 52-level grid is used for nearest lookup only, not for the palette.
    lut = (rgb.astype("i") // 5) @ np.array([52 * 52, 52, 1], dtype="i")
    # Isolate true black before quantization to keep every outside texel at zero.
    lut += (rgb.max(axis=1) > 0).astype("i")
    data, inverse, counts = np.unique(lut, return_inverse=True, return_counts=True)
    colours = np.column_stack([np.bincount(inverse, weights=c) / counts for c in rgb.T])
    weight = counts**0.61
    weight[0] = 0.01
    palette = np.zeros((256, 3))
    palette[1] = colours[np.argmax(colours.sum(axis=1))]
    errors = np.sum(colours**2, axis=1)
    for i in range(2, 256):
        errors = np.minimum(errors, np.sum((colours - palette[i - 1]) ** 2, axis=1))
        palette[i] = colours[np.argmax(errors * weight)]
    for step in range(7):
        metric = np.sum(palette**2, axis=1)[None, :] - 2 * colours @ palette.T
        ids = np.argmin(metric, axis=1)
        if step == 6:
            break
        mass = np.bincount(ids, weights=weight, minlength=256)
        for k in range(3):
            sums = np.bincount(ids, weights=weight * colours[:, k], minlength=256)
            palette[1:, k] = (sums / np.maximum(0.001, mass))[1:]
        palette = np.rint(palette)
    pix = ids[inverse].reshape(frames.shape[:-1]).astype("u1")
    pal = np.rint(palette).astype("u1")
    # Palette index 0 is always true black. GoldSrc additive IDSP uses RGB.
    assert not pal[0].any() and not pix[:, 0].any() and not pix[:, :, 0].any()
    return pal, pix


def store(root, name, data):
    p = root / name
    if p.resolve() != p.absolute() or p.exists():
        raise FileExistsError(p)
    p.parent.mkdir(parents=True, exist_ok=True)
    with p.open("xb") as out:
        out.write(data)
    return hashlib.sha256(data).hexdigest()


def build(root, idx):
    if idx == 31:
        return pyro_haze(root, idx)
    w, h, n = SIZES[idx - 1]
    frames = np.stack([compose(idx, j) for j in range(n)])
    pal, pix = indexed(frames)
    decoded = pal[pix]
    diff = np.abs(decoded.astype("i") - frames.astype("i"))
    assert not decoded[:, 0].any() and not decoded[:, :, 0].any()
    assert not decoded[:, -1].any() and not decoded[:, :, -1].any()
    assert np.all(decoded.max(axis=(1, 2, 3)) >= 7)
    data = bytearray(
        struct.pack("<4siiifiiifiH", b"IDSP", 2, 2, 1, math.hypot(w, h) / 2.0, w, h, n, 0.0, 0, 256)
    )
    data.extend(pal.tobytes())
    for frame in pix:
        data.extend(struct.pack("<iiiii", 0, -w // 2, h // 2, w, h))
        data.extend(frame.tobytes())
    name = f"sprites/goldcraft/ench/e{idx:02}.spr"
    sha = store(root, name, data)
    record = dict(
        id=idx,
        file=name,
        bytes=len(data),
        frames=n,
        width=w,
        height=h,
        sha256=sha,
        rms=float(np.mean(diff**2) ** 0.5),
        maxError=int(diff.max()),
    )
    print(name, n, len(data), sha[:12], round(record["rms"], 3), flush=True)
    return record


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--only", type=int, nargs="+", choices=range(1, 33))
    args = parser.parse_args()
    items = [build(args.output, i) for i in (args.only or range(1, 33))]
    store(args.output, "sprites.json", (json.dumps(items, indent=2) + "\n").encode())
