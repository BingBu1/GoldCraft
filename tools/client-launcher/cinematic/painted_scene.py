"""Composite the hand-directed 2D outbreak scene from a clean plate and painted cels."""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from functools import lru_cache
from hashlib import file_digest
import json
import math
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw

W, H, FPS, FRAMES, POSTER = 1671, 941, 24, 288, 164
TAU = 2.0 * math.pi
LANCZOS = Image.Resampling.LANCZOS
BICUBIC = Image.Resampling.BICUBIC

# All source coordinates use the original artwork, including the anchors.
# Each row gives the cel crop followed by its contact/waist/eye anchor.
PANELS = {
    "siren": [
        ((67, 0, 415, 742), (267, 721)), ((623, 2, 1029, 742), (782, 727)),
        ((1068, 63, 1548, 723), (1289, 697)), ((1632, 0, 2025, 742), (1801, 724)),
    ],
    "scp682": [
        ((116, 0, 1517, 348), (446, 321)), ((91, 341, 1527, 691), (468, 678)),
        ((65, 688, 1535, 1024), (411, 993)),
    ],
    "scp096": [
        ((11, 170, 448, 704), (244, 672)), ((480, 19, 1028, 721), (635, 695)),
        ((1033, 18, 1542, 723), (1271, 706)), ((1520, 0, 2172, 723), (1810, 704)),
    ],
    "smiler": [
        ((119, 38, 545, 496), (323, 185)), ((708, 21, 1234, 691), (883, 204)),
        ((1373, 16, 2108, 724), (1743, 211)),
    ],
    "gign": [
        ((12, 24, 757, 712), (622, 690)), ((755, 25, 1468, 713), (1224, 691)),
        ((1469, 107, 2172, 713), (1998, 691)),
    ],
    "sas": [
        ((18, 55, 764, 687), (610, 660)), ((764, 59, 1450, 687), (1278, 661)),
        ((1470, 145, 2161, 689), (1989, 660)),
    ],
    "workers": [
        ((0, 48, 342, 716), (169, 681)), ((344, 58, 711, 712), (526, 685)),
        ((710, 133, 1107, 676), (855, 668)), ((1112, 38, 1463, 717), (1290, 679)),
        ((1464, 62, 1824, 701), (1625, 667)), ((1807, 142, 2172, 693), (1934, 660)),
    ],
    "leader": [
        ((59, 1, 519, 724), (296, 701)), ((562, 2, 1058, 724), (830, 700)),
        ((1150, 0, 1627, 713), (1397, 695)), ((1703, 14, 2159, 724), (1918, 705)),
    ],
    "horde": [
        ((14, 46, 353, 681), (225, 651)), ((407, 56, 735, 685), (572, 652)),
        ((766, 104, 1093, 608), (909, 619)), ((1117, 52, 1487, 681), (1304, 649)),
        ((1487, 65, 1821, 681), (1653, 647)), ((1835, 113, 2172, 630), (2010, 621)),
    ],
}

# Receiver coordinates pair with the muzzle on each painted firearm prop.
MUZZLES = {
    "gign": [((27, 280), (318, 279)), ((766, 187), (1059, 257)), ((1490, 393), (1691, 363))],
    "sas": [((34, 291), (333, 281)), ((780, 190), (1061, 246)), ((1502, 486), (1684, 442))],
}
SHOTS = {
    "gign": (8, 12, 17, 45, 50, 54, 107, 111, 115, 167, 172, 177, 219, 224, 228, 260, 265),
    "sas": (27, 32, 36, 74, 79, 84, 129, 134, 139, 155, 159, 196, 201, 207, 246, 250, 274, 279),
}
PAUSES = {"gign": ((65, 82), (181, 201), (232, 248)), "sas": ((95, 112), (169, 186), (252, 269))}


def saturate(t):
    return max(0.0, min(1.0, t))


def smooth(t):
    t = saturate(t)
    return t * t * (3.0 - 2.0 * t)


def lerp(a, b, t):
    return a + (b - a) * t


def mix_rgb(a, b, t):
    return tuple(round(lerp(x, y, t)) for x, y in zip(a, b))


def interval_age(number, moments):
    return min((number - start) % FRAMES for start in moments)


@dataclass
class Cel:
    image: Image.Image
    pin: tuple[float, float]


def prepare_cels(file: Path, name: str):
    sheet = Image.open(file).convert("RGBA")
    result = []
    for rect, pin in PANELS[name]:
        if rect[2] > sheet.width or rect[3] > sheet.height:
            raise ValueError(f"{name} is not the recorded source sheet")
        rgba = np.asarray(sheet.crop(rect)).copy()
        alpha = rgba[:, :, 3]
        count, labels, stat, _ = cv2.connectedComponentsWithStats((alpha >= 88).astype(np.uint8))
        if count < 2:
            raise ValueError(f"{name} contains an empty cel")
        parts = np.flatnonzero(stat[1:, cv2.CC_STAT_AREA] > stat[1:, cv2.CC_STAT_AREA].max() * .005) + 1
        solid = np.isin(labels, parts).astype(np.uint8)
        islands = cv2.dilate(solid, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (9, 9)))
        # Keep antialiased edge paint, remove detached stray pixels and matte fringes.
        rgba[:, :, 3] = np.multiply(alpha, islands)
        ys, xs = np.nonzero(rgba[:, :, 3] > 0)
        x, y = max(0, xs.min() - 2), max(0, ys.min() - 2)
        right, bottom = min(rgba.shape[1], xs.max()+3), min(rgba.shape[0], ys.max()+3)
        result.append(Cel(Image.fromarray(rgba[y:bottom, x:right]),
                          (pin[0]-rect[0]-x, pin[1]-rect[1]-y)))
    return result


def graded(cel, rgb, contrast=1.06, lift=(0, 0, 0), shade=1.0, rim=None):
    source = np.array(cel.image)
    grey = np.sum(source[:, :, :3] * (0.24, .66, .10), axis=2)
    data = np.clip(((source[:, :, :3] - grey[:, :, None]) * .84 + grey[:, :, None]) *
                   np.array(rgb)[None, None, :] + np.asarray(lift)[None, None, :], 0, 255)
    data = 66 + (data - 66) * contrast
    if shade != 1.0:
        bottom = np.linspace(0., 1., data.shape[0]) ** 2
        data *= (1. - (1. - shade) * bottom[:, None, None])
    if rim:
        dx, dy, strength = rim
        alpha = source[:, :, 3].astype(np.float32) / 255.
        transform = np.array(((1.,0.,dx),(0.,1.,dy)), dtype=np.float32)
        outside = cv2.warpAffine(alpha, transform, alpha.shape[::-1],
                                 flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP)
        edge = cv2.GaussianBlur(np.maximum(0.,alpha-outside),(0,0),1.8) * alpha
        detail = .43 + .57 * np.clip((grey-21.)/96.,0.,1.)
        data += (edge * detail * strength)[...,None] * (1.,.67,.37)
    source[:, :, :3] = np.clip(data, 0, 255).astype(np.uint8)
    return Cel(Image.fromarray(source), cel.pin)


class Motion:
    """A few registered interpolations between separately painted keys."""
    def __init__(self, cels, morph):
        self.cels = cels
        self.morph = morph

    @lru_cache(maxsize=96)
    def between(self, start, end, weight):
        a, b = self.cels[start], self.cels[end]
        if start == end or not weight:
            return a
        if weight == 8:
            return b
        t = weight / 8.0
        first, second, grid, fwd, rev, pin = self.register(start, end)
        x, y = grid
        first = cv2.remap(first, x - t*fwd[..., 0], y - t*fwd[..., 1],
                          cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT)
        second = cv2.remap(second, x - (1-t)*rev[..., 0], y - (1-t)*rev[..., 1],
                           cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT)
        # Preserve one registered silhouette. Blend paint only in opaque overlap.
        visible, neighbor = (first, second) if t <= .5 else (second, first)
        unmultiply = lambda v: np.clip(v[..., :3]*255./np.maximum(1.,v[...,3:4]),0,255)
        rgb = unmultiply(visible)
        nearby = unmultiply(neighbor)
        overlap = np.minimum(visible[...,3],neighbor[...,3])/255.
        similar = np.maximum(0., 1.-np.max(np.abs(rgb-nearby),axis=2)/74.)
        blend = (min(t,1-t) * overlap**4 * similar)[...,None]
        mixed = np.concatenate((rgb + (nearby-rgb)*blend, visible[...,3:4]), axis=2)
        im = Image.fromarray(mixed.astype(np.uint8))
        return Cel(im, pin)

    @lru_cache(maxsize=32)
    def register(self, start, end):
        a, b = self.cels[start], self.cels[end]
        px, py = max(a.pin[0], b.pin[0])+6, max(a.pin[1], b.pin[1])+6
        w = math.ceil(px + max(a.image.width-a.pin[0], b.image.width-b.pin[0]) + 6)
        h = math.ceil(py + max(a.image.height-a.pin[1], b.image.height-b.pin[1]) + 6)
        def layer(cel):
            canvas = Image.new("RGBA", (w, h))
            canvas.paste(cel.image, (round(px-cel.pin[0]), round(py-cel.pin[1])))
            rgba = np.asarray(canvas).astype(np.float32)
            grey = cv2.cvtColor(rgba[:, :, :3], cv2.COLOR_RGB2GRAY)
            grey = (grey * .56 + 113.) * (rgba[:, :, 3] / 255.)
            grey = np.clip(grey, 0, 255).astype(np.uint8)
            rgba[:, :, :3] *= rgba[:, :, 3:4] / 255.
            return rgba, grey
        first, grey_a = layer(a)
        second, grey_b = layer(b)
        grid = np.meshgrid(np.arange(w, dtype=np.float32), np.arange(h, dtype=np.float32))
        # Use dense flow only to register neighboring painted keys. Cloth and
        # arms still have separately drawn shapes in each of the key images.
        if self.morph:
            size = (max(16, w//3), max(16, h//3))
            ga = cv2.resize(grey_a, size, interpolation=cv2.INTER_AREA)
            gb = cv2.resize(grey_b, size, interpolation=cv2.INTER_AREA)
            solver = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)
            def flow(left, right):
                result = solver.calc(left, right, None)
                result = cv2.GaussianBlur(result, (0, 0), 1.25)
                optimum = min(w,h) * .32 / 3
                length = np.sqrt(result[:, :, 0]**2 + result[:, :, 1]**2)
                result *= (optimum / np.maximum(optimum, length))[:, :, None]
                result = cv2.resize(result, (w,h), interpolation=cv2.INTER_LINEAR)
                result *= (w/size[0],h/size[1])
                return result
            forward, reverse = flow(ga, gb), flow(gb, ga)
        else:
            forward = reverse = np.zeros((h, w, 2), dtype=np.float32)
        return first, second, grid, forward, reverse, (px, py)

    def pose(self, start, end, t):
        weight = round(8 * saturate(t))
        return self.between(start, end, weight)


def curve(keys, number):
    """Interpolate motion values between ordered keys, including a cyclic end."""
    for (first, a), (last, b) in zip(keys, keys[1:]):
        if first <= number <= last:
            t = smooth((number - first) / (last - first))
            return lerp(a, b, t)
    raise ValueError(number)


def pivot_point(point, anchor, x, y, scale, angle=0):
    dx, dy = (point[0] - anchor[0]) * scale, (point[1] - anchor[1]) * scale
    s, c = math.sin(angle), math.cos(angle)
    return x + dx*c - dy*s, y + dx*s + dy*c


class Stage:
    def __init__(self, image, w, h):
        self.image = image
        self.sx, self.sy = w / W, h / H
        self.w, self.h = w, h

    def sprite(self, cel, x, y, scale, *, alpha=1., mirror=False, angle=0., flatten=1.):
        if scale <= .001 or alpha <= .001:
            return
        w = max(1, round(cel.image.width * scale * self.sx))
        h = max(1, round(cel.image.height * scale * self.sy * flatten))
        px = cel.pin[0] * scale * self.sx
        py = cel.pin[1] * scale * self.sy * flatten
        if not -w < x*self.sx-px < self.w or not -h < y*self.sy-py < self.h:
            return
        # Downsampling a close actor once with premultiplied alpha prevents
        # bright fringes. Tiny silhouettes still use the same cel artwork.
        method = LANCZOS if h >= 120 else Image.Resampling.BILINEAR
        layer = cel.image.resize((w, h), method)
        if mirror:
            layer = layer.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            px = w - px
        if angle:
            base = np.array([px-w*.5, py-h*.5])
            # Pillow rotates counterclockwise in screen coordinates.
            layer = layer.rotate(-math.degrees(angle), BICUBIC, expand=True)
            cs, sn = math.cos(angle), math.sin(angle)
            px = layer.width*.5 + cs*base[0]-sn*base[1]
            py = layer.height*.5 + sn*base[0]+cs*base[1]
        if alpha < .999:
            layer.putalpha(layer.getchannel("A").point([min(255, int(p*alpha)) for p in range(256)]))
        self.image.alpha_composite(layer, (round(x*self.sx-px), round(y*self.sy-py)))


def film_grain(seed, w, h):
    noise = np.random.default_rng(seed).normal(0., 1., (h, w)).astype(np.float32)
    return noise * 1.15


@dataclass
class Runner:
    start: int
    duration: int
    origin: float
    end_x: float
    end_y: float
    size: float
    speed: float
    stride: float
    phase: float
    bank: int
    flip: bool
    grade: int
    weight: float


class PaintedScene:
    def __init__(self, assets, width, height, seed, morph=True):
        self.w, self.h, self.sx, self.sy = width, height, width/W, height/H
        self.seed = seed
        self.plate = self.prepare_plate(assets / "tunnel.png")
        loaded = {k: prepare_cels(assets / (k + ".png"), k) for k in PANELS}
        shades = {"siren": ((.65,.59,.57), 1.10, .65, (-5,-4,38)),
                  "scp682": ((.77,.69,.62), 1.12, .75, (-4,-5,48)),
                  "scp096": ((.67,.64,.62), 1.10, .77, (5,-3,32)),
                  "smiler": ((.84,.79,.72), 1.08, .90, None),
                  "gign": ((.92,.93,.98), 1.08, .70, (-5,-4,42)),
                  "sas": ((.98,.91,.82), 1.08, .65, (-4,-4,45))}
        self.actors = {n: Motion([graded(c, tone, contrast, shade=shade, rim=rim) for c in loaded[n]], morph)
                       for n, (tone, contrast, shade, rim) in shades.items()}
        # Keep the smile and the hand while allowing the alcove texture to show.
        for sprite in self.actors["smiler"].cels:
            pixels = np.array(sprite.image)
            lum = np.max(pixels[:, :, :3], axis=2).astype(np.float32)
            visible = np.clip((lum-7.0)/43.0,0.0,1.0)
            pixels[:, :, 3] = (pixels[:, :, 3]*(.11 + .89*visible**.92)).astype(np.uint8)
            sprite.image = Image.fromarray(pixels)
        self.crowd = []
        for tone in ((.53,.50,.44), (.64,.57,.50), (.78,.68,.61), (.81,.74,.66), (.77,.73,.67)):
            layers = [graded(c, tone, 1.14, shade=.58) for c in loaded["horde"]]
            workers = [graded(c, tone, 1.14, shade=.63) for c in loaded["workers"]]
            lead = [graded(c, tone, 1.15, shade=.61) for c in loaded["leader"]]
            self.crowd.append((layers[:3], layers[3:], workers[:3], workers[3:], lead))
        self.lead = Motion(self.crowd[4][-1], morph)
        self.horde_motion = tuple(tuple(Motion(c, morph) for c in grade[:4]) for grade in self.crowd)
        self.motes = []
        self.shadows = self.make_shadows()
        self.left_rail, self.right_rail = self.make_rails()
        self.cover = self.make_cover()
        self.haze = self.make_haze()
        self.door_haze = self.make_haze(color=(238,138,60), seed_offset=19)
        self.grain = film_grain(seed, self.w, self.h)
        y, x = np.ogrid[:self.h, :self.w]
        light = np.exp(-(((x/self.w-.65)/.23)**2 + ((y/self.h-.47)/.54)**2))
        self.cool_shadow = .32 + .68*(1.-light)
        rng = np.random.default_rng(seed)
        self.runners = self.make_runners(rng)
        for _ in range(70):
            self.motes.append((rng.uniform(375, 1700), rng.uniform(95, 820), rng.uniform(6, 76),
                               rng.uniform(0, TAU), rng.uniform(.22, .81), rng.uniform(.25, 1.65)))

    def prepare_plate(self, source):
        plate = Image.open(source).convert("RGB")
        if abs(plate.width-W) > 2 or abs(plate.height-H) > 2:
            raise ValueError(f"Expected a {W} by {H} tunnel painting")
        a = np.asarray(plate.resize((self.w,self.h), LANCZOS), dtype=np.float32)
        grey = np.sum(a * (.24,.68,.08), axis=2, keepdims=True)
        a[:] = (a * .91 + grey * .09) * np.array((.94,.98,1.035))
        ys, xs = np.ogrid[:self.h, :self.w]
        xv, yv = xs / self.w, ys / self.h
        alcove = np.exp(-((xv-.88)/.095)**2-((yv-.204)/.123)**2)
        grade = .96 - .12*((xv - .60)**4 + (yv-.48)**4) - .16*np.maximum(0., yv-.62)**.95 - .32*alcove
        a *= grade[:, :, None]
        aperture = np.exp(-(((xv-.639)/.132)**2 + ((yv-.391)/.239)**2))
        light = np.clip((a[...,0]-69.)/157.,0.,1.) * aperture
        a += light[...,None] * (22.,27.,22.)
        return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8)).convert("RGBA")

    def layer(self, polygon, lines=(), fill=255, blur=.65):
        """Copy a painted obstruction from the clean plate as a foreground layer."""
        coords = lambda pts: [(round(x*self.sx), round(y*self.sy)) for x,y in pts]
        cover = Image.new("L", (self.w, self.h))
        draw = ImageDraw.Draw(cover)
        if polygon:
            draw.polygon(coords(polygon), fill=fill)
        for p, width, value in lines:
            draw.line(coords(p), fill=value, width=max(1, round(width*self.sx)), joint="curve")
        if blur:
            cover = Image.fromarray(cv2.GaussianBlur(np.asarray(cover), (0, 0), blur))
        alpha = cover.getbbox()
        if not alpha:
            return Image.new("RGBA", (1, 1)), (0, 0)
        sprite = self.plate.crop(alpha)
        sprite.putalpha(cover.crop(alpha))
        return sprite, alpha[:2]

    def make_rails(self):
        left = (((552,267),(816,431)), ((551,304),(822,456)), ((568,305),(574,388)),
                ((612,332),(613,403)), ((680,368),(683,431)), ((729,393),(731,448)),
                ((782,415),(783,466)), ((803,426),(805,469)))
        left_cover = [(540,368),(570,385),(657,420),(741,448),(830,473),(860,502),
                      (860,535),(540,523)]
        right = (((1294,431),(1625,293)), ((1298,461),(1631,355)),
                 ((1549,325),(1549,403)), ((1492,352),(1490,423)), ((1418,381),(1416,446)),
                 ((1379,400),(1377,455)), ((1334,413),(1330,465)))
        right_cover = [(1290,463),(1365,451),(1467,430),(1556,407),(1628,388),
                       (1655,375),(1671,387),(1671,511),(1290,511)]
        return (self.layer(left_cover, [(p, 3.5, 245) for p in left]),
                self.layer(right_cover, [(p, 2.6, 178) for p in right], fill=238))

    def make_cover(self):
        pts = [(806,941),(817,906),(831,890),(836,862),(893,851),(917,839),
               (931,814),(963,793),(1012,788),(1102,782),(1174,764),(1267,750),
               (1335,742),(1397,735),(1501,715),(1627,709),(1671,706),(1671,941)]
        # The two curved iron handles are traced separately on the clean plate.
        handles = [
            ([(919,815),(921,793),(931,766),(942,751),(951,746),(961,749),(969,760),(970,776)], 8, 245),
            ([(1053,776),(1057,749),(1064,729),(1073,720),(1084,719),(1095,724),(1100,735),(1099,753)], 9, 255),
        ]
        return self.layer(pts, handles)

    @staticmethod
    def make_shadows():
        y, x = np.mgrid[-1.:1.:32j, -1.:1.:96j]
        f = np.exp(-((x/.47)**2 + (y/.44)**2) * 1.5)
        out = Image.new("RGBA", (96, 32), (13, 11, 9, 0))
        out.putalpha(Image.fromarray((f*148.).astype(np.uint8)))
        return Cel(out, (48,16))

    def make_haze(self, color=(182,119,70), seed_offset=7):
        rng = np.random.default_rng(self.seed+seed_offset)
        w, h = 424, 124
        yy, xx = np.mgrid[-1.:1.:complex(h), -1.:1.:complex(w)]
        radius = np.clip(1.0-xx**2-(yy/.84)**2, 0., 1.) ** 1.75
        noise = np.zeros((h, w), dtype=np.float32)
        for factor, scale in [(1., 8), (.44, 19), (.18, 43), (.07, 105)]:
            sample = rng.uniform(0.,1.,(max(4,scale//3),scale)).astype(np.float32)
            noise += factor * cv2.resize(sample, (w,h), interpolation=cv2.INTER_CUBIC)
        mask = np.clip((noise-.49)*1.43, 0., 1.) * radius
        haze = Image.new("RGBA", (w,h), (*color,0))
        haze.putalpha(Image.fromarray(np.clip(mask*110,0,255).astype(np.uint8)))
        return Cel(haze, (w*.5,h*.5))

    def make_runners(self, rng):
        runners = []
        for level, (number, far_x, floor_y, depth, visible) in enumerate([
            (50, (859,1285), (635, 737), (122, 183), (87, 133)),
            (36, (779,1315), (805, 974), (223, 338), (107, 156)),
            (16, (783,1327), (1110,1245), (374, 528), (107, 160)),
        ]):
            for i in range(number):
                side = -1 if i % 3 else 1
                origin = rng.uniform(*far_x)
                end_x = (rng.uniform(295,1010) if side < 0 else rng.uniform(985,1555))
                if level == 0:
                    end_x = origin*.27 + end_x*.73
                end_y = rng.uniform(*floor_y)
                height = rng.uniform(*depth)
                runners.append(Runner(
                    round((i+.41)*FRAMES/number + rng.uniform(-4,4)) % FRAMES,
                    round(rng.uniform(*visible)), origin, end_x, end_y, height/600.,
                    rng.uniform(.86,1.16), rng.uniform(10.8,14.9), rng.uniform(0.,TAU),
                    (i+level) % 4, bool(rng.integers(0,2)),
                    int(rng.integers(0, 2 if level == 0 else 4)), float(rng.uniform(.82,1.0))))
        # At the threshold, narrow files pass through the open gate and fan out
        # as they advance. These figures remain behind the main approach.
        for i in range(42):
            origin = rng.uniform(982,1144)
            runners.append(Runner(
                round((i+.3)*FRAMES/42+rng.uniform(-2,2)) % FRAMES,
                round(rng.uniform(66,105)), origin, rng.uniform(838,1285),
                rng.uniform(605,660), rng.uniform(.105,.167),
                rng.uniform(.88,1.10), rng.uniform(13.0,17.0), rng.uniform(0.,TAU),
                i % 4, bool(i%2), 0, rng.uniform(.74,.94)))
        # Two separate entrances for the lead infected. Each pose uses a
        # contact location matched to the painted foot and a different stride.
        runners.append(Runner(223, 141, 1008, 490, 1268, .89, 1., 13.7, .0, 2, False, 4, 1.0))
        runners.append(Runner(83, 143, 1037, 397, 1240, .86, 1., 14.3, 1.2, 2, True, 4, 1.0))
        return runners

    def gate_haze(self, stage, n):
        t = n * TAU / FRAMES
        stage.sprite(self.door_haze, 1058+19*math.sin(t), 463+15*math.cos(t), 1.44,
                     alpha=.58, flatten=1.72)
        stage.sprite(self.door_haze, 1030-38*math.cos(t), 540+11*math.sin(t*2), 1.94,
                     alpha=.54, flatten=.67, mirror=True)

    def fog(self, stage, n, foreground=False):
        t = n * TAU / FRAMES
        clouds = [(1013,497,1.91,.62,.31), (1210,554,1.48,.56,.19),
                  (824,531,1.82,.81,.32), (1430,475,1.20,1.,.23)]
        if foreground:
            clouds = [(821,659,2.62,.66,.12),(692,820,2.32,.82,.12),(1320,703,2.11,.61,.13)]
        for i, (x,y,scale,flat,alpha) in enumerate(clouds):
            dx = (28+12*i)*math.sin(t+i*1.2)
            dy = 13*math.sin(t*2+i*1.48)
            stage.sprite(self.haze, x+dx,y+dy,scale,alpha=alpha, flatten=flat,mirror=i%2)

    def special(self, stage, n, report):
        t = n*TAU/FRAMES
        keys = (
            ("siren", [(0,0), (32,1), (61,1), (109,2), (152,2), (200,3), (235,3), (288,0)],
             [(0,1106),(69,1083),(118,1086),(158,1051),(205,1083),(246,1105),(288,1106)],
             [(0,588),(69,604),(118,610),(158,628),(205,604),(246,590),(288,588)],
             [(0,.695),(69,.728),(118,.737),(158,.768),(205,.726),(246,.700),(288,.695)]),
            ("scp096", [(0,0),(36,0),(66,1),(89,1),(116,2),(140,2),(160,3),(188,3),(215,2),(255,1),(288,0)],
             [(0,684),(36,684),(87,661),(130,690),(182,746),(215,695),(264,666),(288,684)],
             [(0,402),(36,402),(87,407),(130,428),(182,446),(215,429),(264,402),(288,402)],
             [(0,.328),(94,.323),(167,.348),(224,.338),(288,.328)]),
            ("smiler", [(0,0),(50,0),(80,1),(116,1),(159,2),(184,2),(218,1),(258,0),(288,0)],
             [(0,1477),(47,1466),(107,1450),(171,1442),(205,1446),(250,1471),(288,1477)],
             [(0,170),(47,172),(107,186),(171,191),(205,187),(250,168),(288,170)],
             [(0,.255),(82,.287),(157,.331),(207,.298),(288,.255)]),
            ("scp682", [(0,0),(73,0),(105,1),(124,1),(149,2),(170,2),(202,1),(248,0),(288,0)],
             [(0,1342),(67,1346),(111,1310),(151,1258),(178,1276),(212,1320),(247,1343),(288,1342)],
             [(0,429),(67,430),(111,444),(151,468),(178,444),(212,436),(247,430),(288,429)],
             [(0,.434),(71,.442),(112,.465),(154,.498),(213,.448),(288,.434)]),
        )
        for name, poses, xx, yy, zz in keys:
            for (first,a),(last,b) in zip(poses,poses[1:]):
                if first <= n <= last:
                    weight = smooth((n-first)/(last-first))
                    cel = self.actors[name].pose(a,b,weight)
                    break
            x = curve(xx,n)+2.0*math.sin(t*2)
            y = curve(yy,n)+1.6*math.sin(t*3+.6)
            scale = curve(zz,n)
            opacity = {"smiler":.95, "siren":.97, "scp096":.99, "scp682":1.}[name]
            angle = .013 * math.sin(t*3+.8) if name in ("siren","scp096") else .01*math.cos(t*2)
            if name == "scp096":
                stage.sprite(self.shadows,x,y-1,1.36,alpha=.84,flatten=.45)
            elif name == "scp682":
                stage.sprite(self.shadows,x+111,y-6,5.48,alpha=.87,flatten=.26)
            stage.sprite(cel,x,y,scale,alpha=opacity,angle=angle)
            report[name] = [round(x,2),round(y,2),round(scale,4),a,b,round(weight,3)]
            if name == "scp096": stage.image.alpha_composite(*self.left_rail)
            elif name == "scp682": stage.image.alpha_composite(*self.right_rail)

    def runner_paths(self, number):
        visible = []
        for runner in self.runners:
            delta = (number-runner.start) % FRAMES
            if delta >= runner.duration:
                continue
            u = delta/runner.duration
            p = u**(1.79/runner.speed)
            scale = runner.size * lerp(.29,1.,p)
            stride = delta/runner.stride + runner.phase
            bob = math.sin(stride*TAU) * 2.6 * (scale/.27)
            x = lerp(runner.origin,runner.end_x,p) + math.sin(stride*math.pi)*6.*p
            y = lerp(545.0+runner.origin%13,runner.end_y,p)
            alpha = runner.weight * smooth(delta/7.) * (smooth((runner.duration-delta)/12.) if runner.end_y < H+40 else 1.)
            if runner.grade == 4:
                cell = (stride*4.)%4
                keys = self.lead
            else:
                cell = (stride*3) % 3
                keys = self.crowd[runner.grade][runner.bank]
            first = int(cell)
            if runner.grade == 4:
                cel = keys.pose(first, (first+1)%4, smooth((cell-first)*.92+.06))
            elif scale > .23:
                cel = self.horde_motion[runner.grade][runner.bank].pose(first,(first+1)%3,
                                                                        smooth((cell-first)*.84+.08))
            else:
                cel = keys[first]
            visible.append((y, x, scale, bob, alpha, cel, stride, runner))
        return sorted(visible,key=lambda u:u[0])

    @staticmethod
    def dot(draw, x, y, r, color):
        if r < 1.15:
            draw.point((round(x),round(y)),fill=color)
        else:
            draw.ellipse((x-r,y-r,x+r,y+r),fill=color)

    def rain_and_steps(self, stage, n, current):
        # Rain is only visible where the door or a lamp backlights it.
        effect = Image.new("RGBA",(self.w,self.h))
        d = ImageDraw.Draw(effect)
        for i,(x,y,rate,p,opacity,sz) in enumerate(self.motes):
            u = (n + int(p*47)) % FRAMES / FRAMES
            phase = math.sin(u*TAU+p)
            xx = x - 27*phase + rate*math.cos(u*TAU*2+p)*.32
            yy = y + 19*math.cos(u*TAU*2+p)
            strength = opacity * smooth((xx-590)/560.) * (.64 + .36*phase)
            if strength < .04:
                continue
            r = sz if i%3 else sz*.66
            self.dot(d,xx*self.sx,yy*self.sy,r*self.sx,(209,156,106,int(126*strength)))
            if i%7==0 and strength > .26:
                d.line((xx*self.sx,yy*self.sy,xx*self.sx-.9,yy*self.sy+5*r*self.sy),fill=(197,159,121,int(105*strength)),width=1)
        for y,x,scale,_,alpha,_cel,stride,runner in current:
            progress = (stride * 2. + .10)%1.
            if scale < .16 or y > H+6 or y < 620 or progress > .70:
                continue
            for i in range(6):
                spread = ((i*13 + (runner.start*7))%67)/33.-1
                dx = spread * progress * 45 * scale * 2
                dy = -(3 + i % 3*3) * math.sin(progress * math.pi) * math.pi * scale
                opacity = round((.7-progress) * alpha * 134)
                self.dot(d,(x+dx)*self.sx,(y+dy)*self.sy,(.4 + .35*(i%3))*self.sx,(205,162,129,opacity))
        stage.image.alpha_composite(effect)

    def defender_state(self, frame, name):
        recent = interval_age(frame, SHOTS[name])
        recoil = 1. if recent == 0 else .64 if recent == 1 else .31 if recent == 2 else .11 if recent == 3 else 0.
        crouch = 0.
        for first,last in PAUSES[name]:
            if first <= frame <= last:
                crouch = smooth((frame-first)/5.) * smooth((last-frame)/6.)
                break
        x,y,scale = (1533.,949.,.756) if name=="gign" else (1637.,789.,.648)
        t = frame*TAU/FRAMES
        x += 3.8*math.sin(t*3+2.) + 4.5*recoil - 4.*crouch
        y += 3.2*math.sin(t*5+1.4) + 10.*crouch - 2.*recoil
        # Recoil turns around the waist with the weapon, hands and flash
        # in the same coordinate space.
        angle = math.sin(t*5+2.2)*.008 + (.039 if name=="sas" else .033)*recoil
        # The flash stays at the firing pose. The separately painted stock,
        # shoulder and hands reach their recoil pose on the next frame.
        kick = .375 if recent == 1 else .25 if recent == 2 else .125 if recent == 3 else 0.
        return x, y, scale, angle, crouch, kick

    def aim(self, frame, name):
        x,y,scale,angle,crouch,_ = self.defender_state(frame,name)
        points = []
        for sharp, lowered in zip(MUZZLES[name][0],MUZZLES[name][2]):
            point = []
            for pose, p in ((0,sharp),(2,lowered)):
                point.append(pivot_point(p,PANELS[name][pose][1],x,y,scale,angle))
            points.append(tuple(lerp(a,b,round(crouch*8)/8) for a,b in zip(*point)))
        return tuple(points)

    def defender(self, stage, frame, name, report):
        x,y,scale,angle,crouch,kick = self.defender_state(frame,name)
        if crouch > 0.:
            cel = self.actors[name].pose(0,2,crouch)
        else:
            cel = self.actors[name].pose(0,1,kick)
        report[name] = [round(x,2),round(y,2),round(angle,3),round(crouch,2),round(kick,3)]
        stage.sprite(cel,x,y,scale,angle=angle)

    def flashes(self, stage, n, name, report):
        recent = interval_age(n,SHOTS[name])
        if recent > 3:
            return
        shotnum = (n-recent) % FRAMES
        tip,body = self.aim(shotnum,name)
        norm = math.hypot(tip[0]-body[0],tip[1]-body[1])
        dx,dy = (tip[0]-body[0])/norm,(tip[1]-body[1])/norm
        # Strong diagonal read in a scaled application window. This is an
        # electronic illustration cue. All distances are only screen pixels.
        if shotnum%3 == 1: dy += .006
        if recent == 0:
            self.muzzle_light(stage, tip, (dx,dy), shotnum)
        off = [18,146,277,393][recent]
        length = [34,88,81,42][recent]
        lead = (tip[0]+dx*(off+length),tip[1]+dy*(off+length))
        tail = (tip[0]+dx*off,tip[1]+dy*off)
        self.projectile(stage, lead, tail, recent, shotnum)
        if recent > 0:
            self.cartridge(stage, body, recent, shotnum)
        report.setdefault("tracers",[]).append({
            "name":name,"age":recent,"muzzle":[round(p,2) for p in tip],
            "tail":[round(p,2) for p in tail],"head":[round(p,2) for p in lead],
        })

    def muzzle_light(self, stage, pos, vec, shot):
        radius = 99
        cx,cy = [round(pos[0]*self.sx),round(pos[1]*self.sy)]
        x0, y0 = max(0,cx-radius),max(0,cy-radius)
        x1,y1 = min(self.w,cx+radius+1),min(self.h,cy+radius+1)
        if x1<=x0 or y1<=y0:
            return
        yy,xx = np.ogrid[y0:y1,x0:x1]
        x = (xx-cx)/self.sx
        y = (yy-cy)/self.sy
        dx,dy = vec
        along = x * dx + y * dy
        perp = y * dx - x * dy
        energy = np.exp(-( (along-11)**2/(40**2) + perp**2/(25**2) )*2.1)
        energy += .36 * np.exp(-((x/92)**2+(y/82)**2)*1.86)
        source = np.array(stage.image.crop((x0,y0,x1,y1)))
        addition = (energy[...,None]*np.array((92,57,22))).astype(np.uint16)
        source[:,:,:3] = np.minimum(source[:,:,:3].astype(np.uint16)+addition,255).astype(np.uint8)
        stage.image.paste(Image.fromarray(source),(x0,y0))
        effect = Image.new("RGBA",(self.w,self.h))
        draw = ImageDraw.Draw(effect)
        def coords(points):
            return [((pos[0]+dx*a-dy*b)*self.sx,(pos[1]+dy*a+dx*b)*self.sy) for a,b in points]
        p = shot%4
        draw.polygon(coords([(-1,-2),(11,-4),(19,-10+p),(22,-4),(42+p*3,0),(23,3),
                             (17,8-p),(10,5),(-1,2)]),fill=(238,142,55,229))
        draw.polygon(coords([(0,-1),(12,-2),(19,-4),(21,-2),(37+p*2,0),(17,2),(8,3),(0,1)]),
                     fill=(255,228,168,255))
        for i in range(7):
            b = ((i*13+shot)%19-9) * .93
            a = 8 + (i*17+shot)%45
            r = coords([(a,b),(a+(i%3+1),b*.87)])
            draw.line(r, fill=(240,155,73,88+i*19),width=1)
        stage.image.alpha_composite(effect)

    def projectile(self, stage, head, tail, age, shot):
        coords = lambda p:(p[0]*self.sx,p[1]*self.sy)
        p,q = coords(head),coords(tail)
        color = (255,214,126) if shot%3 else (249,201,138)
        trail = Image.new("RGBA",(self.w,self.h))
        d = ImageDraw.Draw(trail)
        width = max(1,round(2.45*self.sx))
        def seg(a,b): return ((lerp(q[0],p[0],a),lerp(q[1],p[1],a)),
                              (lerp(q[0],p[0],b),lerp(q[1],p[1],b)))
        for i in range(8):
            s,e = i/8,(i+1)/8
            a = int((10 + s**.73*186) * (1-.18*age))
            d.line(seg(s,e),fill=(232,123,46,a//3),width=width+4)
            d.line(seg(s,e),fill=(*color,a),width=width+2)
            d.line(seg(s,e),fill=(255,237,183,min(255,a+35)),width=width)
        self.dot(d,*p,max(1.,1.94*self.sx),(255,247,213,255-age*22))
        stage.image.alpha_composite(trail)

    def cartridge(self, stage, body, age, shot):
        layer = Image.new("RGBA",(self.w,self.h))
        d = ImageDraw.Draw(layer)
        x = (body[0]+8+17*age)*self.sx
        y = (body[1]-9-12*age + 2.0*age*age)*self.sy
        angle = age*1.16+shot*.6
        ww = 3.1 * self.sx
        d.line((x,y,x+ww*math.cos(angle),y+ww*math.sin(angle)),fill=(202,145,76,202-age*24),width=2)
        stage.image.alpha_composite(layer)


    def reflection(self, stage, cel, x, y, scale, alpha, mirror, frame):
        # Broken reflections are limited to wet foreground tiles near a foot.
        # Ripples hide the exact reflection outside the contact region.
        w = max(1,round(cel.image.width*scale*self.sx))
        h = max(1,round(cel.image.height*scale*self.sy*.33))
        if w < 4 or h < 4:
            return
        px = round(cel.pin[0]*scale*self.sx)
        py = round(cel.pin[1]*scale*self.sy*.33)
        top = max(0,h-py)
        if top >= h:
            return
        layer = cel.image.resize((w,h),Image.Resampling.BILINEAR).transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        if mirror:
            layer = layer.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
            px = w-px
        a = np.array(layer)[top:]
        a = cv2.GaussianBlur(a,(5,3),1.12)
        rows = np.arange(len(a),dtype=np.float32)
        ripples = (.4+.6*np.sin(rows*2.71+y*.27+.12*frame)**2) * np.exp(-rows/max(7.,h*.34))
        a[...,3] = np.clip(a[...,3]*ripples[:,None]*alpha*.25,0,255).astype(np.uint8)
        a[...,:3] = np.multiply(a[...,:3],(.44,.38,.34)).astype(np.uint8)
        stage.image.alpha_composite(Image.fromarray(a),(round(x*self.sx)-px,round((y+1)*self.sy)))

    def frame(self, n, camera=True):
        stage = Stage(self.plate.copy(),self.w,self.h)
        report = {"frame":n}
        self.gate_haze(stage,n)
        self.special(stage,n,report)
        self.fog(stage,n)
        crowd = self.runner_paths(n)
        for y,x,scale,bob,alpha,cel,stride,runner in crowd:
            if 570 < y < H and alpha > .1:
                if scale >= .24:
                    self.reflection(stage,cel,x,y,scale,alpha,runner.flip,n)
                stage.sprite(self.shadows,x+(4 if runner.flip else -4),y+1,scale*2.49,
                             alpha=alpha*.87,flatten=.71)
        for y,x,scale,bob,alpha,cel,stride,runner in crowd:
            stage.sprite(cel,x,y+bob,scale,alpha=alpha,mirror=runner.flip)
        report["movingInfected"] = len(crowd)
        report["nearInfected"] = [[round(x,1),round(y,1),round(s,3),round(phase%1.,2)]
                                  for y,x,s,_,_,_,phase,_ in crowd if s > .26 and y < H+30]
        self.fog(stage,n,foreground=True)
        self.rain_and_steps(stage,n,crowd)
        stage.image.alpha_composite(*self.cover)
        for name in ("sas","gign"):
            self.defender(stage,n,name,report)
        for name in ("sas","gign"):
            self.flashes(stage,n,name,report)
        rgb = stage.image.convert("RGB")
        t = n*TAU/FRAMES
        if camera:
            depth = 1.006 + .023*(.5 - .5*math.cos(t))
            sx, sy = self.w/depth, self.h/depth
            x = (self.w - sx)*(.664 + .11*math.sin(t))
            y = (self.h - sy)*(.45 + .15*math.sin(t*2))
            rgb = rgb.transform(rgb.size, Image.Transform.EXTENT, (x,y,x+sx,y+sy), BICUBIC)
        # A fine common grain unifies cutout edges with the environment. The
        # low amplitude keeps it from becoming the most animated part of frame.
        g = np.roll(self.grain, ((n*7)%17, (n*11)%29), axis=(0,1))
        a = np.asarray(rgb).astype(np.float32)
        luma = np.sum(a * (.21,.71,.08),axis=2)
        cool = self.cool_shadow * np.clip((129.0-luma)/112.0,0.,1.)
        a[:,:,0] *= 1.-.12*cool
        a[:,:,1] *= 1.-.026*cool
        a[:,:,2] = a[:,:,2]*(1.+.20*cool)+2.1*cool
        rgb = Image.fromarray(np.clip(a+g[:,:,None], 0, 255).astype(np.uint8))
        return rgb, report


def sha(file):
    with file.open("rb") as handle:
        return file_digest(handle,"sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plates",type=Path,required=True)
    parser.add_argument("--output",type=Path,required=True)
    parser.add_argument("--width",type=int,default=1440)
    parser.add_argument("--height",type=int,default=810)
    parser.add_argument("--seed",type=int,default=73944889)
    parser.add_argument("--frames",help="Comma-separated frame numbers or ranges. Defaults to all 288 frames.")
    parser.add_argument("--without-flow",action="store_true",help="Skip optical-flow registration when comparing cel edges.")
    args = parser.parse_args()
    if not (640<=args.width<=1920 and 360<=args.height<=1080) or args.width*9!=args.height*16:
        parser.error("Use a 16:9 canvas from 640x360 to 1920x1080.")
    cv2.setNumThreads(3)
    args.output.mkdir(parents=True,exist_ok=True)
    scene = PaintedScene(args.plates,args.width,args.height,args.seed,morph=not args.without_flow)
    updates = []
    selected = list(range(FRAMES))
    if args.frames:
        numbers = []
        for item in args.frames.split(","):
            first, sep, last = item.partition("-")
            numbers.extend(range(int(first),int(last)+1) if sep else [int(first)])
        selected = sorted(set(numbers))
        if not selected or selected[0]<0 or selected[-1]>=FRAMES:
            parser.error("Frame number out of range.")
    for n in selected:
        frame, row = scene.frame(n)
        updates.append(row)
        frame.save(args.output/f"frame-{n:04d}.png", compress_level=3)
        if n%12==0 or len(selected)<28: print(f"painted frame {n} | {row['movingInfected']} moving silhouettes",flush=True)
    config = {p.name:sha(p) for p in sorted(args.plates.glob("*.png")) if p.stem in (*PANELS,"tunnel")}
    report = dict(medium="2D painted cels",width=args.width,height=args.height,fps=FPS,frames=FRAMES,
                  posterFrame=POSTER,seed=args.seed,plates=config,animation=updates)
    (args.output/"composition.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print("READY",flush=True)


if __name__ == "__main__":
    main()
