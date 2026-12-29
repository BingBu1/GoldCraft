# SPDX-License-Identifier: GPL-3.0-or-later
"""Produce the five original static GoldSrc debris models from first principles.

Run from the project root with --studiomdl <local SDK compiler> --output <build/...>.
Requires NumPy, Pillow and the project's cryoffear_studio reader. No existing model,
texture, game installation or renderer is opened. Results live below --output.
"""
import argparse
from collections import Counter
import ctypes
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time

for variable in ('OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS'):
    os.environ[variable] = '1'

if os.name == 'nt':
    kernel = ctypes.windll.kernel32
    handle = ctypes.c_void_p(-1)
    allowed, system = ctypes.c_size_t(), ctypes.c_size_t()
    if not (kernel.SetPriorityClass(handle, 0x4000)
            and kernel.GetProcessAffinityMask(handle, ctypes.byref(allowed), ctypes.byref(system))):
        raise ctypes.WinError()
    preferred = 1 << max(0, allowed.value.bit_length()-3)
    single = (allowed.value & preferred) or 1 << (allowed.value.bit_length()-1)
    if not kernel.SetProcessAffinityMask(handle, ctypes.c_size_t(single)):
        raise ctypes.WinError()

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path('tools').resolve(strict=True)))
from cryoffear_studio import Studio

TAU = math.tau
W = 128


def unit(p):
    return p / np.linalg.norm(p, axis=-1, keepdims=True)


def sat(v):
    return np.clip(v, 0., 1.)


def fade(a, b, x):
    t = sat((x-a)/(b-a))
    return t*t*(3-2*t)


def glow(x, width):
    return np.exp(-np.square(x/width))


def palette(t, keys):
    steps, colors = zip(*keys)
    return np.stack([np.interp(t, steps, channel) for channel in zip(*colors)], axis=-1)


def mix(first, last, t):
    return first + (last-first)*np.asarray(t)[..., None]


def texture(rgb):
    im = Image.fromarray(np.uint8(np.clip(rgb+.5, 0, 255))).resize((W, W), Image.Resampling.LANCZOS)
    return im.quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)


def plane(ss):
    y, x = (np.indices((ss*W, ss*W))+.5)/ss
    return x, y


class Mesh:
    def __init__(self):
        self.faces = []

    def tri(self, pts, uv, normals=None):
        pts = np.array(pts, float)
        if normals is None:
            n = unit(np.cross(pts[1]-pts[0], pts[2]-pts[0]))
            normals = [n]*3
        self.faces.append((pts, np.array(uv), np.array(normals)))

    def quad(self, pts, uv, normals=None):
        for group in ((0, 1, 2), (0, 2, 3)):
            ns = [normals[j] for j in group] if normals is not None else None
            self.tri([pts[j] for j in group], [uv[j] for j in group], ns)

    def center(self):
        points = np.concatenate([p for p, _, _ in self.faces])
        center = (points.min(0)+points.max(0))*.5
        for p, _, _ in self.faces:
            p -= center
        return points.max(0)-center

    def smd(self, name):
        rows = [SKELETON+'end\ntriangles']
        for pts, uv, normals in self.faces:
            rows.append(name+'.bmp')
            for point, (x, y), normal in zip(pts, uv, normals):
                # SDK truncates UV * (size-1) before inverting T.
                u, v = (np.clip(np.rint((x, 127-y)), 0, 127)+.15)/127.
                rows.append('0 '+' '.join(f'{a:.8f}' for a in (*point, *normal, min(u, 1), min(v, 1))))
        return '\n'.join(rows+['end\n'])


SKELETON = 'version 1\nnodes\n0 "root" -1\nend\nskeleton\ntime 0\n0 0 0 0 0 0 0\n'


def compile_one(name, mesh, atlas, compiler, work):
    radius = mesh.center()
    bounds = ' '.join(f'{v:.3f}' for v in np.r_[-radius-.01, radius+.01])
    (work/'mesh.smd').write_text(mesh.smd(name), encoding='ascii')
    (work/'idle.smd').write_text(SKELETON+'time 1\n0 0 0 0 0 0 0\nend\n', encoding='ascii')
    qc = (f'$modelname "{name}.mdl"\n$cd "."\n$origin 0 0 0 -90\n'
          f'$bbox {bounds}\n$cbox {bounds}\n$body "debris" "mesh"\n'
          '$sequence "idle" "idle" fps 15 loop\n')
    (work/'asset.qc').write_text(qc, encoding='ascii')
    atlas.save(work/(name+'.bmp'))
    result = subprocess.run([str(compiler), '-a', '0.25', 'asset.qc'], cwd=work, timeout=25,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            creationflags=0x08004000 if os.name == 'nt' else 0)
    out = work/(name+'.mdl')
    if result.returncode or not out.exists():
        raise ValueError(f'{name} compiler {result.returncode} '+result.stdout.decode('latin1'))
    return Studio.read(out)


def lathe(rings, count, axis, mapping):
    """A closed body of revolution. Rings follow the exterior from base to tip."""
    m = Mesh()
    angles = np.arange(count+1)*TAU/count
    c, s = np.cos(angles), np.sin(angles)
    def vector(i, r, h):
        return (r*c[i], r*s[i], h) if axis == 'z' else (h, r*c[i], r*s[i])
    for k, ((r0, z0), (r1, z1)) in enumerate(zip(rings, rings[1:])):
        for i in range(count):
            rr = [(i, k), (i+1, k), (i+1, k+1), (i, k+1)]
            pts = [vector(j, *rings[l]) for j, l in rr]
            uv = [mapping(k, l, j/count, c[j], s[j]) for j, l in rr]
            nn = [unit(np.array(vector(j, z1-z0, r0-r1))) for j, _ in rr]
            if r0 == 0:
                m.tri(pts[1:], uv[1:], nn[1:])
            elif r1 == 0:
                m.tri(pts[:3], uv[:3], nn[:3])
            else:
                m.quad(pts, uv, nn)
    return m


def coin():
    # A knurled chamfer, recessed die and a cut amber stone.
    rings = [(0, -.65), (4.22, -.65), (4.57, -.88), (4.88, -.53),
             (4.88, .53), (4.57, .88), (4.22, .65), (0, .65)]
    def mapping(k, l, t, c, s):
        if k == 3:
            return (127*t, 112 if l == 4 else 127)
        scale = rings[l][0]/4.88*53
        return (64+scale*c, 53+scale*s*(1 if k < 3 else -1))
    mesh = lathe(rings, 24, 'z', mapping)
    x, y = plane(4)
    u, v = x-64, y-53
    r, a = np.hypot(u, v), np.arctan2(v, u)
    # Polar milling, shallow stamped orbit and the raised crest share one die.
    face = .54+.17*np.sin(.118*u+.055*v)+.043*np.cos(r*4.8)
    coinage = (glow(r-45.2, 1.1)+.72*glow(r-37.6, .64)+.55*glow(r-34.9, .45)
               +1.48*glow(r-49, 1.48)+.94*glow(r-42.1, 1.08)*fade(-.88, .76, np.cos(a*38)))
    d1 = np.maximum(abs(u), abs(v))+2.85*np.minimum(abs(u), abs(v))
    d2 = np.maximum(abs(u+v), abs(u-v))+3.2*np.minimum(abs(u+v), abs(u-v))
    field = np.minimum((d1-32.2)/3.02, (d2-33.4)/4.75)
    cut = (1-fade(-.7, .7, field))
    detail = coinage+cut*2.25-.7*glow(field-1.48, .9)
    center = abs(u)+abs(v)
    detail -= .94*glow(center-8.5, 1.22)
    detail += 1.8*fade(8.5, 6.2, center)
    dy, dx = np.gradient(detail, .25)
    face += .42*(dy+dx)-.25*np.hypot(dx, dy)+.19*coinage-.12*glow(r-46.1, .9)
    face += cut*(.10+np.where(abs(u) > abs(v), np.sign(-v)*.20, np.sign(-u)*.22))
    face += fade(8.5, 6.2, center)*(.21-.16*np.sign(u+v))
    face += .22*glow(r-49, 1.2)*np.cos(2*a-.4)+.16*glow(r-51.5, .5)
    side = .39+.165*np.sin(x*.155)+.165*np.cos(x*TAU*36/127)+.08*np.sin(x*.47)
    side += .33*glow(y-113, 1.1)+.35*glow(y-126, 1.)-.20*glow(y-125, 1)
    value = np.where(y > 108, side, face)+np.random.default_rng(270).normal(0, .028, x.shape)
    return mesh, texture(palette(value, [(0, (56, 23, 11)), (.28, (154, 68, 12)), (.54, (225, 137, 22)),
                                         (.74, (255, 198, 59)), (.94, (255, 236, 138)), (1.14, (255, 253, 221))]))


def brass():
    # The cavity, mouth, neck, shoulder, extractor groove and rim are real geometry.
    rings = [(0, -4.73), (1.49, -4.73), (1.65, -4.61), (1.65, -4.26),
             (1.37, -4.14), (1.37, -3.84), (1.64, -3.59), (1.55, 2.16),
             (1.14, 2.94), (1.14, 4.69), (.95, 4.69), (.95, 2.72), (1.23, 2.03), (0, 2.03)]
    profile = [None, 0, 2, 6, 8, 11, 14, 61, 69, 84, 86, 96, 99, None]
    def mapping(k, l, t, c, s):
        if k == 0:
            rad = 0 if l == 0 else 20
            return (106+rad*c, 22+rad*s)
        if k == 12:
            rad = 0 if l == 13 else 11
            return (114+rad*c, 69+rad*s)
        return (profile[l], t*127)
    mesh = lathe(rings, 12, 'x', mapping)
    x, y = plane(3)
    rng = np.random.default_rng(491)
    q = (y+.3*np.sin(x*.18)) * TAU/127
    a = .50+.076*np.cos(q*3.0+.62)+.076*np.cos(q*5-.21)
    # Soft elongated reflectors and dark occlusion opposite the shoulder.
    a += .40*glow(np.sin(q+.68), .17)+.29*glow(np.sin(q-.86), .21)
    a -= .27*glow(np.sin(q-.04), .38)+.14*glow(np.sin(q-1.18), .23)
    a += .023*np.sin(4.81*y)+.016*np.cos(6.03*y)+.029*np.cos(.18*x+q*2.)
    a += .22*glow(x-1.65, .9)+.24*glow(x-6.3, .7)-.28*glow(x-9.7, 2.1)
    a += .25*glow(x-13.9, .9)+.16*glow(x-61, 1.2)-.14*glow(x-67.5, 1.4)
    a += .22*glow(x-69, 1.3)+.34*glow(x-84.8, 1.3)
    a -= (.16+.075*np.sin(7*q))*glow(x-76, 5)
    a += .08*glow(x-54, 4.)+.03*glow(x-18, 3.)
    for _ in range(104):
        p, v = rng.uniform(2, 80), rng.uniform(0, 127)
        intensity, tilt, length = rng.uniform(-.18, .14), rng.uniform(-.16, .16), rng.uniform(.4, 6.4)
        # Evaluate each scratch only on the small swath it can affect.
        ry = abs(tilt)*length*6+.96
        y0, y1 = np.searchsorted(y[:, 0], (v-ry, v+ry))
        x0, x1 = np.searchsorted(x[0, :], (p-6*length, p+6*length))
        r = np.s_[y0:y1, x0:x1]
        a[r] += intensity*glow(y[r]-v-tilt*(x[r]-p), .16)*glow(x[r]-p, length)
    a += rng.normal(0, .027, x.shape)
    a *= 1-.88*fade(86, 94, x)
    brass_ramp = [(0, (27, 16, 16)), (.17, (72, 39, 19)), (.42, (165, 95, 39)), (.59, (208, 151, 75)),
                  (.84, (250, 211, 126)), (1, (255, 246, 196)), (1.2, (255, 255, 246))]
    rgb = palette(a, brass_ramp)
    rgb = mix(rgb, rgb[..., ::-1], .34*glow(x-73, 5.4)*glow(np.sin(q+.5), .84))
    # Recessed circular primer, spent indentation, two rings of stamped dots.
    px, py = x-106, y-22
    r, t = np.hypot(px, py), np.arctan2(py, px)
    die = (.55+.16*np.sin(.28*px+.22*py)-.43*glow(r-8.9, .85)+.22*glow(r-7.7, .72)
           -.21*glow(r-17.8, .54)+.25*glow(r-19.7, .85)-.12*glow(r-15.9, .3)
           -.26*glow(r-13.9, 1.25)*fade(-.17, .82, np.cos(18*t))+.04*np.cos(6.9*r)
           -.48*glow(r, 2.1)+.22*glow(r-2., 1.1)*np.cos(t-.47))
    cap = palette(die, brass_ramp)
    cap = mix(cap, np.stack([die*228+34, die*199+39, die*163+51], axis=-1), fade(8.7, 6.1, r))
    rgb = mix(rgb, cap, fade(22, 21, r))
    rgb = mix(rgb, np.array([20., 13., 10.]), fade(15, 13, np.hypot(x-114, y-69)))
    return mesh, texture(rgb)


def facet_body(rings, tips, levels):
    """Open a meridian and unwrap the cut facets into one contiguous 128px map."""
    mesh = Mesh()
    count = len(rings[0])
    rows = [[tips[0]]*count, *rings, [tips[1]]*count]
    for k in range(len(rows)-1):
        for i in range(count):
            faces = [(0, 1, 2), (0, 2, 3)]
            px, nx = round(i*127/count), round((i+1)*127/count)
            py, ny = levels[k], levels[k+1]
            uv = [(px, py), (nx, py), (nx, ny), (px, ny)]
            if k == 0:
                faces = [(0, 2, 3)]
                uv[0] = (round((px+nx)/2), py)
            elif k == len(rows)-2:
                faces = [(0, 1, 2)]
                uv[2] = (round((px+nx)/2), ny)
            elif (k+i)%3 == 2:
                faces = [(0, 1, 3), (1, 2, 3)]
            pos = [rows[l][j%count] for l, j in ((k, i), (k, i+1), (k+1, i+1), (k+1, i))]
            for tri in faces:
                mesh.tri([pos[j] for j in tri], [uv[j] for j in tri])
    return mesh


def creases(mesh):
    """Weight only physical breaks, then share normals across shallow bends."""
    adjacent = {}
    corners = {}
    normals = []
    bevels = np.zeros((len(mesh.faces), 3))
    for i, (p, _, n) in enumerate(mesh.faces):
        normals.append(n[0])
        for j in range(3):
            a, b = tuple(p[(j+1)%3]), tuple(p[(j+2)%3])
            adjacent[(a, b)] = i, j
            corners.setdefault(tuple(p[j]), []).append((i, j))
    normals = np.array(normals)
    for (a, b), (i, j) in adjacent.items():
        neighbour, _ = adjacent[b, a]
        cosine = normals[i]@normals[neighbour]
        bevels[i, j] = fade(.99, .61, cosine)
    for entries in corners.values():
        # One bounded cone per corner group. Large bends keep their crease.
        groups = [[p] for p in entries]
        while len(groups) > 1:
            choices = []
            for i, group in enumerate(groups):
                for j in range(i):
                    combined = group+groups[j]
                    ns = normals[[f for f, c in combined]]
                    center = ns.mean(0)
                    norm = np.linalg.norm(center)
                    if norm > .001:
                        score = min(ns@(center/norm))
                        if score > .903:
                            choices.append((score, i, j))
            if not choices:
                break
            _, i, j = max(choices)
            groups[j].extend(groups.pop(i))
        for group in groups:
            average = unit(normals[[f for f, c in group]].mean(0))
            for i, j in group:
                mesh.faces[i][2][j] = average
    return bevels


def surface(mesh, ss=3):
    """Bake continuous physical position and faceted relief with extra edge texels."""
    x, y = plane(ss)
    H = np.full(x.shape, -1.e6)
    B = H.copy()
    bevels = creases(mesh)
    N, P = np.zeros((*x.shape, 3)), np.zeros((*x.shape, 3))
    F = np.zeros_like(x)
    for i, (p, uv, n) in enumerate(mesh.faces):
        (u0, v0), (u1, v1), (u2, v2) = uv
        ext = ((uv.max(0)-uv.min(0))//2+4)
        xl, yl = np.maximum(0, (uv.min(0)-ext)*ss)
        xr, yr = np.minimum(W*ss, (uv.max(0)+ext)*ss)
        r = np.s_[yl:yr, xl:xr]
        area = (u1-u0)*(v2-v0)-(u2-u0)*(v1-v0)
        a = ((u1-x[r])*(v2-y[r])-(u2-x[r])*(v1-y[r]))/area
        b = ((u2-x[r])*(v0-y[r])-(u0-x[r])*(v2-y[r]))/area
        c = 1-a-b
        d = np.linalg.norm(uv-np.roll(uv, -1, axis=0), axis=1)
        h = np.minimum.reduce([a/d[1], b/d[2], c/d[0]])*abs(area)
        sub = h > H[r]
        N[r][sub] = n[0]
        P[r][sub] = a[sub, None]*p[0] + b[sub, None]*p[1]+c[sub, None]*p[2]
        F[r][sub] = i
        edge_dist = np.array([a/d[1], b/d[2], c/d[0]])*abs(area)
        strength = np.maximum(.005, bevels[i]*.999)[:, None, None]
        B[r][sub] = (np.abs(edge_dist)/strength).min(0)[sub]
        H[r][sub] = h[sub]
    return x, y, N.transpose(2, 0, 1), P.transpose(2, 0, 1), B, F


def aggregate(x, y, z, scale, seed, octaves=4):
    """A bounded sum of sinusoidal strata in object coordinates."""
    rng = np.random.default_rng(seed)
    v = np.zeros_like(x)
    for j in range(octaves):
        for k in range(5):
            q = unit(rng.normal(size=3))*scale*2.27**j
            v += (.62**j)*np.sin(q[0]*x+q[1]*y+q[2]*z+rng.uniform(-math.pi, math.pi))
    return v*.36


def ice():
    corners = 8
    angles = np.arange(corners)*TAU/corners
    rng = np.random.default_rng(64)
    rings = []
    for height, delta, radius, angle, dx, dy in [(-4.4, .76, 1.43, 0, -.26, -.14), (-3.06, .77, 2.20, .21, -.16, -.15),
                                             (.95, 1.09, 1.62, .12, .12, .12), (3.72, .64, .99, .04, .43, .23)]:
        a = angles+angle+rng.uniform(-.11, .11, corners)
        r = radius*rng.uniform(.81, 1.16, corners)
        rings.append(np.stack((dx+r*np.cos(a), dy+r*.87*np.sin(a),
                               height+rng.uniform(-delta, delta, corners)), axis=-1))
    mesh = facet_body(rings, [(-.76, .16, -5.42), (1.02, .64, 6.61)], [127, 111, 92, 49, 25, 0])
    x, y, (nx, ny, nz), (u, v, w), edge, index = surface(mesh)
    # Internal planes, inclusions and bright Fresnel-like edges are baked into
    # the opaque palette so depth testing remains entirely standard.
    ripple = aggregate(u, v, w, 2, 17)
    inner = np.abs(np.sin(.91*u-1.32*v+.65*w+.16*ripple))
    streak = .71*u-.38*v+.23*w+.06*ripple
    cool = .43+.16*np.sin(index*9.11)+.14*nx-.12*ny+.08*nz+.07*np.sin(w*.81+u*2.)
    cool += .12*glow(inner, .18)+.18*fade(.23, .52, inner)+.16*glow(streak, .17)
    cool += .14*glow(1.9*u+.41*w+.05*np.sin(v*4), .22)
    cool += .16*np.cos(1.74*u+1.1*v+1.04*w)+.16*glow(w-5.6, .9)
    cool += .30*glow(edge, .64)+.055*glow(edge, 2.31)-.06*glow(edge-1.45, .35)
    cool += .033*ripple+.06*glow(np.sin(4.2*streak+np.floor(v*1.6)), .17)
    rgb = palette(cool, [(-.08, (9, 24, 78)), (.17, (19, 68, 153)), (.39, (24, 136, 211)),
                         (.59, (60, 201, 241)), (.78, (154, 242, 255)), (.95, (225, 254, 255)), (1.1, (254, 255, 255))])
    # Bright fracture microveins fade in and out across the inclusion planes.
    scratch = glow(streak+.06*np.sin(6*w)+.015*np.sin(19*v), .044)
    rgb += (71*scratch*fade(-.14, .84, np.sin(w+.47*v)))[..., None]
    for _ in range(117):
        rx, ry = rng.uniform(0, 128, 2)
        rad = rng.uniform(.12, .64)
        # A 5-radius window is below a billionth of a texel in RGB8.
        y0, y1 = np.searchsorted(y[:, 0], (ry-5*rad, ry+5*rad))
        x0, x1 = np.searchsorted(x[0, :], (rx-5*rad, rx+5*rad))
        r = np.s_[y0:y1, x0:x1]
        rgb[r] += glow(x[r]-rx, rad)[..., None]*glow(y[r]-ry, rad)[..., None]*rng.uniform(25, 180)
    return mesh, texture(rgb)


def stone():
    sides = 11
    rings = []
    rng = np.random.default_rng(718)
    for z, r, h, turn in [(-2.64, 2.07, .46, .21), (-1.53, 3.51, .56, .02), (-.02, 4.19, .55, .33),
                       (1.68, 3.39, .44, .08), (2.93, 2.05, .44, .36)]:
        angles = np.arange(sides)*TAU/sides+turn+rng.uniform(-.14, .14, sides)
        d = r*rng.uniform(.78, 1.10, sides)
        rings.append(np.stack([np.cos(angles)*d+.11*z, np.sin(angles)*d*.88-.12*z,
                               z+rng.uniform(-h, h, sides)], axis=-1))
    mesh = facet_body(rings, [(.41, -.14, -3.32), (.27, .38, 3.57)], [127, 106, 84, 62, 43, 21, 0])
    x, y, (nx, ny, nz), (u, v, w), edge, index = surface(mesh)
    stone = aggregate(u, v, w, 3., 4377)
    fine = aggregate(u, v, w, 13., 3717)
    # Voronoi interfaces in object space cross UV seams and hand-cut facets.
    first, second = np.full_like(x, 1.e8), np.full_like(x, 1.e8)
    for q in unit(rng.normal(size=(12, 3)))*3.1:
        d = np.sqrt((u-q[0])**2+(v-q[1])**2+(w-q[2])**2)
        second = np.minimum(second, np.maximum(first, d))
        first = np.minimum(first, d)
    gap = np.abs(second-first+.13*stone+.055*fine)
    active = fade(-.61, .6, .36+.63*np.sin(1.19*u+.77*v-1.2*w)+.31*stone)
    lamina = np.sin(w*11+v*3+.3*fine+2.2*stone)
    tone = .35+.13*nz+.084*nx-.042*ny+.077*stone+.047*fine+.028*lamina-.063*np.cos(index*8.42)
    tone += .102*glow(edge, .66)*(.71+.27*fine)+.042*glow(edge, 1.75)
    tone += .20*fade(1.23, 1.83, fine)-.21*glow(gap, .183)
    tone += rng.normal(0, .043, x.shape)
    # The same piece leaves both a blast and a pressure wave. The colour
    # must still read as scorched aggregate after transient lighting ends.
    rgb = palette(tone, [(0, (11, 10, 9)), (.18, (35, 32, 29)), (.42, (78, 73, 68)),
                         (.59, (109, 106, 99)), (.83, (158, 158, 151)), (1, (212, 206, 191))])
    rgb += (glow(gap, .24)*active)[..., None]*[-19, -21, -21]
    rgb += (glow(gap, .077)*active)[..., None]*[46, 29, 18]
    rgb += (glow(gap, .039)*active**2)[..., None]*[74, 62, 49]
    rgb += (glow(gap, .082)*glow(lamina, .48)*active**2)[..., None]*[53, 51, 46]
    return mesh, texture(rgb)


def fleck():
    # Taper and bend two broad shear faces around a dark heat-affected core.
    rings = []
    contour = np.array([(-1, -.46), (-.69, -1.00), (-.22, -.83), (.63, -.95),
                        (1, -.40), (.91, .43), (.65, .95), (-.12, .97), (-.76, .80), (-1, .46)])
    rng = np.random.default_rng(840)
    for r, z, width, shift, h, roll in [(.91, -3.02, .68, -.18, .42, -.11), (1.09, -1.40, .91, -.23, .61, -.07),
                                   (.94, .61, .85, .12, .81, .09), (.68, 2.64, .59, .35, .66, .38)]:
        y, z0 = (contour*rng.uniform(.88, 1.15, contour.shape)).T
        y = y*r*1.94
        z0 = z0*width+.16*y*y+.24*np.abs(y-.43)
        a = np.cos(roll)*y-np.sin(roll)*z0
        b = np.sin(roll)*y+np.cos(roll)*z0
        rings.append(np.stack([z+rng.uniform(-h, h, len(y))+.22*y, shift+a, b], axis=-1))
    mesh = facet_body(rings, [(-4.21, .14, .44), (4.94, 1.86, 1.31)], [127, 105, 81, 52, 22, 0])
    x, y, (nx, ny, nz), (u, v, w), edge, index = surface(mesh)
    rough = aggregate(u, v, w, 3.3, 771)
    grain = aggregate(u, v, w, 14., 211)
    shear = np.sin(w*17.+v*27.+u*1.64+.25*grain)
    metal = .29+.084*rough+.079*grain+.026*shear-.06*np.cos(index*4.11)
    metal += .12*glow(edge, .65)+.054*glow(edge, 1.14)+.14*nz-.087*ny
    metal += .19*glow(shear, .17)+.12*glow(.54*v+.83*w+.13*u-.61, .16)
    metal += .20*glow(np.sin(14.3*v+.79*u+.34*rough), .143)*glow(w-.8, .68)
    metal += rng.normal(0., .047, x.shape)
    rgb = palette(metal, [(.0, (13, 12, 16)), (.24, (38, 36, 40)), (.48, (79, 77, 79)),
                          (.67, (139, 138, 132)), (.87, (200, 197, 178)), (1.1, (251, 240, 210))])
    # Torn edges, hot metal beneath dark oxide, fading heat tint on the flank.
    dist = np.minimum.reduce([u+3.28, 2.65-u+.34*v, 2.06-v+.16*u, 1.88+v-.12*u])
    dist += .19*rough+.05*grain
    vein = np.abs(.41*u+.77*v+.22*rough+.04*grain-.1)
    strength = np.maximum(fade(.61, -.17, dist), glow(vein, .09)*fade(2, .68, dist))
    heat = .26+.46*strength+.23*glow(dist+.02, .17)-.14*fade(-.22, -1.65, dist)+.13*rough+.047*grain
    heat += .11*glow(edge, .68)
    burnt = palette(heat, [(.15, (41, 12, 14)), (.34, (112, 25, 11)), (.52, (205, 41, 9)),
                           (.67, (251, 84, 13)), (.89, (255, 172, 30)), (1.07, (255, 241, 148)), (1.19, (255, 255, 237))])
    return mesh, texture(mix(rgb, burnt, sat(strength*1.3)))


def unpack(model):
    data = model.bodyparts[0]['models'][0]
    t = model.textures[0]
    raw = np.frombuffer(t['pixels'], np.uint8)
    image = raw[W*W:].reshape(-1, 3)[raw[:W*W].reshape(W, W)]
    mesh = data['meshes'][0]
    return (np.array(data['vertices']), np.array(data['normals']),
            np.array(mesh['triangles']), image)


def project(model, azimuth, elevation, scale=18., width=230, height=230, ss=2):
    """Orthographic CPU inspection of actual IDST vertices, normals and texels.

    Front faces follow the SDK's winding. This is a neutral preview with one soft
    directional term; no bloom, painted overdraw or assumed in-engine color curve.
    """
    verts, n, c, tex = unpack(model)
    az, el = np.deg2rad((azimuth, elevation))
    axis = np.array([-np.sin(az), np.cos(az), 0.])
    gaze = np.array([np.cos(el)*np.cos(az), np.cos(el)*np.sin(az), np.sin(el)])
    view = np.stack([axis, np.cross(axis, gaze), gaze], axis=1)
    normal = n@view
    screen = verts@view*scale*ss
    screen[:, :2] += (width*ss/2, height*ss/2)
    img = np.zeros((height*ss, width*ss, 4), np.float32)
    zbuf = np.full(img.shape[:2], -np.inf)
    key = unit(np.array([-.53, -.6, .81]))
    light = .77+np.clip(normal@key, -.46, 1.)*.29
    for tri in c:
        ix, jn, tx, ty = tri.T
        p = screen[ix]
        (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = p
        area = (x1-x0)*(y2-y0)-(y1-y0)*(x2-x0)
        if area < 1e-6:
            continue
        left, top = np.maximum(0, np.floor(p[:, :2].min(0)).astype(int))
        right, bottom = np.minimum((ss*width, ss*height), np.ceil(p[:, :2].max(0)).astype(int))
        if left >= right or top >= bottom:
            continue
        gy, gx = np.ogrid[top:bottom, left:right]
        gx, gy = gx+.5, gy+.5
        a = ((x1-gx)*(y2-gy)-(x2-gx)*(y1-gy))/area
        b = ((x2-gx)*(y0-gy)-(x0-gx)*(y2-gy))/area
        d = 1-a-b
        row = np.s_[top:bottom, left:right]
        depth = a*z0+b*z1+d*z2
        mask = (np.minimum(np.minimum(a, b), d) >= -1.e-8)&(depth > zbuf[row])
        if not mask.any():
            continue
        zbuf[row][mask] = depth[mask]
        weights = np.stack([a[mask], b[mask], d[mask]], axis=1)
        u = weights@tx-.5
        v = weights@ty-.5
        x = np.floor(u).astype(int)
        y = np.floor(v).astype(int)
        blend = np.zeros((len(x), 3))
        for dx, dy in ((0, 0), (0, 1), (1, 0), (1, 1)):
            coeff = (1-np.abs(u-x-dx))*(1-np.abs(v-y-dy))
            blend += tex[(y+dy)%W, (x+dx)%W]*coeff[:, None]
        img[row][mask, :3] = blend*(weights@light[jn])[:, None]
        img[row][mask, 3] = 255
    pic = Image.fromarray(np.uint8(np.clip(img+.5, 0, 255)))
    return pic.resize((width, height), Image.Resampling.LANCZOS)


VIEWS = {
    'ice': [(-84, 13), (13, 21), (116, -34), (221, 61)],
    'fleck': [(-69, 47), (70, 30), (140, -42), (-45, -15)],
    'brass': [(-99, 19), (-36, 22), (208, 17), (70, -27)],
    'coin': [(-90, 80), (-55, 34), (118, -41), (-100, 12)],
    'stone': [(-129, 27), (-38, 35), (62, -15), (-77, 78)]
}


def render(models, dest):
    canvas = Image.new('RGB', (1392, 1200), (21, 24, 29))
    draw = ImageDraw.Draw(canvas)
    fonts = {}
    def text(at, line, size=18, ink=(224, 229, 234)):
        if size not in fonts:
            fonts[size] = ImageFont.load_default(size=size)
        draw.text(at, line, fill=ink, font=fonts[size])
    text((34, 26), 'ENCHANTED AMMUNITION     /     STUDIO V10', 23)
    text((922, 33), 'CPU PREVIEW     /     DIFFUSE     /     NO BLOOM', 15, (163, 173, 183))
    dim = (131, 145, 160)
    for row, name in enumerate(VIEWS):
        model = models[name]
        v, n, t, im = unpack(model)
        top = 78+row*222
        draw.line([(33, top), (1356, top)], (48, 54, 62))
        text((34, top+62), name.upper(), 23)
        text((34, top+95), str(len(t))+' tris', 17, dim)
        text((34, top+118), f'{len(model.data)/1024:.1f} KiB', 17, dim)
        text((34, top+143), '128 x 128', 16, dim)
        scale = 202./np.max(np.linalg.norm(v, axis=1))/2
        for j, pose in enumerate(VIEWS[name]):
            shot = project(model, *pose, scale, width=224, height=214, ss=3)
            canvas.paste(shot, (163+j*229, top+5), shot)
        shot = project(model, *VIEWS[name][0], scale*.175, width=48, height=48, ss=3)
        canvas.paste(shot, (1098, top+87), shot)
        canvas.paste(Image.fromarray(im), (1217, top+47))
    canvas.save(dest)


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def check_crossings(vertices, triangles, edges):
    """Detect proper open edge/interior triangle intersections after SDK rounding."""
    eps = 1.e-7
    a, b, c = np.transpose(vertices[triangles], (1, 0, 2))
    normal = np.cross(b-a, c-a)
    for group in range(0, len(edges), 64):
        pairs = np.asarray(edges[group:group+64])
        p = vertices[pairs[:, 0]][:, None, :]
        q = vertices[pairs[:, 1]][:, None, :]
        d = ((a-p)*normal).sum(-1)
        e = ((a-q)*normal).sum(-1)
        i, j = np.nonzero((d*e < -eps**2)&(np.abs(d) > eps)&(np.abs(e) > eps))
        u = (d[i, j]/(d[i, j]-e[i, j]))[:, None]
        hit = p[i, 0]+u*(q[i, 0]-p[i, 0])
        inside = np.ones(len(i), bool)
        for l, r in ((a, b), (b, c), (c, a)):
            inside &= (np.cross(r[j]-l[j], hit-l[j])*normal[j]).sum(-1) > eps
        if inside.any():
            k = int(inside.argmax())
            raise ValueError(f'edge intersects a remote facet {pairs[i[k]]} / {triangles[j[k]]}')


def validate(m, name, original=None):
    require(m.string(8, 64) == name+'.mdl', 'unexpected file name')
    require(m.i(164) == m.i(172) == m.i(180) == m.i(204) == m.i(140) == 1, 'split resources')
    require(m.i(148) == m.i(212) == 0 and m.skins == [[0]], 'unexpected controls, attachments or skins')
    require(len(m.bodyparts[0]['models']) == len(m.bodyparts[0]['models'][0]['meshes']) == 1,
            'expected one model and one mesh')
    seq = m.i(168)
    require(m.string(seq, 32) == 'idle' and m.i(seq+56) == 2 and m.i(seq+120) == 1 and m.i(seq+156) == 0,
            'external groups or invalid sequence')
    require(m.bones[0]['parent'] == -1 and m.bones[0]['name'] == 'root'
            and m.bones[0]['pose'] == (0.,)*6 and m.channels(0, 0, 0) == m.channels(0, 1, 0) == [[0]*6],
            'non-static root')
    t = m.textures[0]
    require(t['width'] == t['height'] == W and t['flags'] == 0 and t['name'] == name+'.bmp', 'bad studio skin')
    v, n, c, tex = unpack(m)
    if original is not None:
        require(t['pixels'][:W*W] == original.tobytes() and np.array_equal(tex, original.convert('RGB')),
                'palette or texel mismatch')
    require(np.allclose(np.linalg.norm(n, axis=-1), 1, atol=.0001), 'unscaled normals')
    require(64 <= len(c) <= 300, 'triangle budget')
    require(np.max(abs(v.max(0)+v.min(0))) < .011 and 6 <= np.ptp(v, axis=0).max() <= 13,
            'off-center or out-of-range fragment')
    for offset in (88, 112, seq+96):
        bounds = np.array(m.f(offset, 6)).reshape(2, 3)
        require((bounds[0] <= v.min(0)+.001).all() and (bounds[1] >= v.max(0)-.001).all(), 'bad bounds')
    uv = c[..., 2:]
    require(uv.min() >= 0 and uv.max() < W, 'out of range UV')
    e, f = uv[:, 1]-uv[:, 0], uv[:, 2]-uv[:, 0]
    require((e[:, 0]*f[:, 1] != e[:, 1]*f[:, 0]).all(), 'collapsed UV')
    faces = c[..., 0]
    pairs = Counter((a, b) for tri in faces.tolist() for a, b in zip(tri, tri[1:]+tri[:1]))
    require(all(pairs[(b, a)] == count == 1 for (a, b), count in pairs.items()), 'nonmanifold edge')
    require(len(v)-len(pairs)//2+len(c) == 2, 'unexpected holes')
    check_crossings(v, faces, [(i, j) for i, j in pairs if i < j])
    a, b, d = np.transpose(v[faces], (1, 0, 2))
    normals = np.cross(b-a, d-a)
    require(np.linalg.norm(normals, axis=-1).min() > .0001, 'zero area')
    alignment = -(unit(normals)[:, None, :]*n[c[..., 1]]).sum(-1)
    require(alignment.min() > .86, 'normal parity or smoothing')
    volume = -(a*np.cross(b, d)).sum()/6.
    require(volume > .5, 'inverted geometry')
    mesh = m.i(m.i(m.i(208)+72)+76)
    cursor = m.i(mesh+4)
    strips = fans = corners = 0
    while True:
        count = struct.unpack_from('<h', m.data, cursor)[0]
        if not count:
            break
        strips += int(count > 0)
        fans += int(count < 0)
        corners += abs(count)
        cursor += 2+abs(count)*8
    return dict(file='models/goldcraft/ench/'+name+'.mdl', bytes=len(m.data), sha256=m.sha256,
                triangles=len(c), vertices=len(v), normals=len(n), strips=strips, fans=fans, corners=corners,
                colors=len(set(t['pixels'][:W*W])), texture_sha256=t['sha256'],
                size=np.ptp(v, axis=0).round(3).tolist(), volume=round(float(volume), 3),
                min_alignment=round(float(alignment.min()), 4), closed_edges=len(pairs)//2)


def negative_checks(model, name):
    """Ensure the validator rejects wrong handedness and split/corrupt resources."""
    at = model.i(168)
    model_at = model.i(model.i(208)+72)
    mesh_at = model.i(model_at+76)
    cursor = model.i(mesh_at+4)+2
    cases = {'version': (4, '<i', 11), 'sequence_group': (at+156, '<i', 1),
             'pose': (model.i(144)+64, '<f', 1.), 'texture_flags': (model.i(184)+64, '<i', 2),
             'uv': (cursor+4, '<h', 130), 'index': (cursor, '<h', 32767),
             'vertices': (model.i(model_at+88), '<f', 13.),
             'inverted_normal': (model.i(model_at+100), '<3f', tuple(-x for x in model.f(model.i(model_at+100), 3)))}
    rejected = []
    for key, (offset, fmt, value) in cases.items():
        data = bytearray(model.data)
        struct.pack_into(fmt, data, offset, *(value if isinstance(value, tuple) else (value,)))
        try:
            validate(Studio(data), name)
        except ValueError:
            rejected.append(key)
        else:
            raise ValueError(f'Validator accepted {key}')
    return rejected


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def save(path, data):
    if path.exists() and path.read_bytes() == data:
        return
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        f.write(data)
        source = Path(f.name)
    try:
        source.replace(path)
    finally:
        source.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--studiomdl', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--match', type=Path, help='require matching model digests from a prior receipt')
    parser.add_argument('--verify-repeat', action='store_true', help='repeat generation and require identical binaries')
    args = parser.parse_args()
    root = Path.cwd().resolve()
    output = args.output.resolve()
    require(output.is_relative_to(root/'build') and output != root/'build', 'choose a project build subdirectory')
    dest = (output/'models/goldcraft/ench').resolve()
    require(dest.is_relative_to(output), 'unexpected output redirection')
    dest.mkdir(exist_ok=True, parents=True)
    compiler = args.studiomdl.resolve(strict=True)
    models = {}
    report = {'format':'IDST v10', 'compiler_sha256':digest(compiler),
              'generator_sha256':digest(Path(__file__)), 'models':{},
              'inputs': {'python':sys.version.split()[0], 'numpy':np.__version__, 'pillow':Image.__version__},
              'repeat':args.verify_repeat}
    for make in (ice, fleck, brass, coin, stone):
        name = make.__name__
        elapsed = []
        for i in range(2 if args.verify_repeat else 1):
            start = time.process_time()
            geometry, atlas = make()
            bake = time.process_time()-start
            with tempfile.TemporaryDirectory(dir=output) as work:
                model = compile_one(name, geometry, atlas, compiler, Path(work))
            start = time.process_time()
            result = validate(model, name, atlas)
            elapsed.append(dict(bake_cpu_ms=round(bake*1000, 2),
                                check_cpu_ms=round((time.process_time()-start)*1000, 2)))
            if i:
                require(model.data == models[name].data, 'non-deterministic build '+name)
            else:
                models[name] = model
                report['models'][name] = result
        report['models'][name]['offline_cost'] = elapsed
    report['rejected_mutations'] = negative_checks(models['coin'], 'coin')
    if args.match:
        reference = json.loads(args.match.read_text(encoding='utf-8'))
        require({name:row['sha256'] for name, row in reference['models'].items()} ==
                {name:m.sha256 for name, m in models.items()}, 'model digest drift')
    for name, model in models.items():
        path = output/report['models'][name]['file']
        save(path, model.data)
        reopened = Studio.read(path)
        require(reopened.data == model.data, 'readback mismatch')
        models[name] = reopened
    report['totals'] = {key:sum(row[key] for row in report['models'].values())
                        for key in ('bytes', 'triangles', 'vertices', 'normals', 'strips', 'fans', 'corners')}
    report['totals']['texture_bytes_indexed'] = len(models)*(W*W+768)
    report['totals']['texture_bytes_rgba8_base_estimate'] = len(models)*W*W*4
    render_start = time.process_time()
    with tempfile.TemporaryDirectory(dir=output) as temp:
        pic = Path(temp)/'sheet.png'
        render(models, pic)
        report['render_cpu_ms'] = round((time.process_time()-render_start)*1000, 2)
        report['preview_sha256'] = digest(pic)
        save(output/'preview.png', pic.read_bytes())
    save(output/'receipt.json', (json.dumps(report, indent=2)+'\n').encode())
    print(report['totals'])


if __name__ == '__main__':
    main()
