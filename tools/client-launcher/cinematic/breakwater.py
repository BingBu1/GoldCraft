"""Render the street firefight offline from the original layered artwork."""

import argparse
import json
import math
import random
import time
from functools import lru_cache
from hashlib import file_digest
from pathlib import Path

import cv2 as cv
import numpy as np
from ink import (
    COUNT,
    FPS,
    TAU,
    H,
    Layer,
    W,
    X,
    Y,
    blur,
    clamp,
    curve,
    glow,
    joint,
    lut,
    mix,
    point,
    polygon,
    rgb,
    sat,
    transform,
)
from PIL import Image

cv.setNumThreads(2)
SHOTS = (
    8,
    13,
    18,
    43,
    48,
    53,
    86,
    91,
    122,
    127,
    132,
    159,
    164,
    191,
    196,
    201,
    238,
    243,
    266,
    271,
    276,
)


def density(path, rect):
    with Image.open(path) as im:
        return (
            np.array(
                im.crop(rect).convert("L").resize((W, H), Image.Resampling.LANCZOS),
                np.float32,
            )
            / 255
        )


def grit(art):
    paper = density(art / "paper/concrete_wall_003.jpg", (110, 182, 1910, 1195))
    dust = density(art / "paper/concrete_floor_worn_001.jpg", (145, 45, 1840, 998))
    scab = density(art / "paper/rough_plaster_broken.jpg", (85, 450, 1900, 1471))
    return (
        (paper - blur(paper, 22)) * 58
        + (dust - blur(dust, 26)) * 175
        + (scab - blur(scab, 27)) * 43
    )


@lru_cache(None)
def cell(plates, plate, index=0):
    with Image.open(plates / (plate + ".png")) as source:
        im = source.convert("RGBA")
    alpha = np.asarray(im)[:, :, 3]
    _, l, s, c = cv.connectedComponentsWithStats((alpha > 25).astype("uint8"))
    big = sorted(range(1, len(s)), key=lambda k: -s[k][4])[
        : {"gign": 3, "leader": 4, "horde": 6, "workers": 6}[plate]
    ]
    k = sorted(big, key=lambda k: c[k, 0])[index]
    x, y, w, h, _ = s[k]
    b = (
        max(0, x - 4),
        max(0, y - 4),
        min(im.width, x + w + 4),
        min(im.height, y + h + 4),
    )
    mask = cv.dilate((l == k).astype("uint8"), np.ones((7, 7), "uint8"))
    im.putalpha(Image.fromarray(alpha * mask))
    return np.array(im.crop(b), np.float32)


def tint(im, fg=False):
    # Preserve the source colours at low saturation. Warm the sun-facing edge of coats
    # and pick up the cool skylight on the guard's helmet and rifle.
    r, g, b, a = cv.split(im)
    value = r * 0.29 + g * 0.59 + b * 0.12
    weight = 1.12 if fg else 1
    value = np.maximum(0, value + (value - blur(value, 2)) * 0.32)
    if fg:
        colors = [
            (0, 6, 11, 14),
            (22, 13, 19, 23),
            (42, 26, 34, 40),
            (71, 58, 66, 70),
            (98, 98, 109, 119),
            (141, 185, 190, 188),
            (228, 255, 250, 207),
        ]
    else:
        colors = [
            (0, 4, 8, 11),
            (27, 9, 14, 17),
            (52, 32, 34, 34),
            (79, 63, 58, 49),
            (115, 122, 107, 100),
            (153, 178, 159, 142),
            (222, 255, 224, 163),
        ]
    col = lut(value, colors)
    edge = clamp((r - b - 11) / 83) * clamp((value - 37) / 45)
    warm = lut(
        value,
        [
            (0, 60, 11, 5),
            (54, 145, 29, 12),
            (91, 222, 53, 24),
            (150, 255, 110, 66),
            (225, 255, 231, 151),
        ],
    )
    col = mix(col, warm, edge * (0.98 if fg else 0.77))
    alpha = clamp(a / 255)
    rim = clamp(
        alpha
        - cv.warpAffine(
            alpha, np.float32([[1, 0, 2 if fg else -3], [0, 1, 4]]), alpha.shape[::-1]
        )
    )
    col += rim[:, :, None] * rgb((224, 68, 39)) * (0.35 if fg else 0.63)
    return col * weight, alpha


def connected(alpha):
    _, labels, s, _ = cv.connectedComponentsWithStats((alpha > 0.16).astype(np.uint8))
    label = 1 + np.argmax(s[1:, cv.CC_STAT_AREA])
    return alpha * cv.dilate(
        (labels == label).astype(np.uint8), np.ones((5, 5), np.uint8)
    )


def cut(col, alpha, outline, repair=None, clone=False):
    """Separate a painted joint. Leave a cuff under rotating sleeves and a neck under the head."""
    mask = polygon(alpha, outline)
    layer = Layer(col, connected(alpha * mask))
    if repair:
        repair_mask = polygon(alpha, repair, 1.5)
        if clone:
            # Use a swatch of the opposite lapel behind the reaching hand.
            tile = cv.flip(col[193:290, 141:232], 1)
            panel = np.tile(tile, (8, 5, 1))[: col.shape[0], : col.shape[1]]
            col[:] = mix(col, panel * 0.77, mask * repair_mask)
        alpha *= 1 - mask * (1 - repair_mask)
    else:
        alpha *= 1 - mask
    return layer


class Infected:
    def __init__(self, plates, kind, index):
        col, a = tint(cell(plates, kind, index))
        if kind == "leader":
            self.pivot = (210, 267)
            self.neck = (216, 138)
            self.shoulder = (116, 130)
            self.other = (306, 116)
            self.elbow = (98, 183)
            # Mouth and hair follow the neck. Lead hand and wrist rotate at the elbow.
            self.forearm = cut(
                col,
                a,
                [
                    (56, 185),
                    (85, 165),
                    (127, 154),
                    (191, 151),
                    (206, 144),
                    (231, 148),
                    (234, 169),
                    (207, 167),
                    (225, 188),
                    (231, 218),
                    (217, 215),
                    (189, 202),
                    (181, 215),
                    (159, 213),
                    (152, 226),
                    (127, 211),
                    (73, 229),
                ],
                [(62, 153), (266, 140), (249, 230), (68, 235)],
                True,
            )
            self.arm = cut(
                col,
                a,
                [
                    (50, 250),
                    (45, 70),
                    (130, 57),
                    (151, 84),
                    (166, 134),
                    (140, 191),
                    (110, 247),
                ],
                [(110, 51), (178, 55), (165, 176), (96, 243), (71, 226), (85, 153)],
            )
            self.backward = cut(
                col,
                a,
                [
                    (283, 32),
                    (438, 52),
                    (438, 342),
                    (345, 366),
                    (316, 178),
                    (290, 153),
                    (285, 117),
                ],
                [(270, 46), (309, 60), (336, 150), (316, 241), (281, 189)],
            )
            self.head = cut(
                col,
                a,
                [
                    (158, 68),
                    (165, 0),
                    (285, 0),
                    (267, 81),
                    (251, 130),
                    (248, 149),
                    (214, 162),
                    (178, 136),
                ],
                [(144, 76), (285, 65), (278, 177), (171, 178)],
            )
        else:
            male = kind == "workers"
            self.pivot = (168, 279)
            self.neck = (218, 85)
            self.shoulder = (264, 144)
            self.other = (104, 99)
            self.elbow = (279, 214)
            if male:
                self.forearm = cut(
                    col,
                    a,
                    [
                        (257, 195),
                        (339, 182),
                        (346, 384),
                        (258, 389),
                        (247, 365),
                        (242, 344),
                        (222, 329),
                        (229, 303),
                        (260, 277),
                    ],
                    [(226, 186), (311, 171), (298, 225), (246, 223)],
                )
                self.arm = cut(
                    col,
                    a,
                    [
                        (226, 99),
                        (262, 75),
                        (348, 80),
                        (339, 225),
                        (263, 241),
                        (246, 202),
                        (242, 161),
                    ],
                    [(208, 72), (304, 122), (259, 187), (243, 231), (222, 163)],
                )
                self.backward = cut(
                    col,
                    a,
                    [(0, 22), (132, 34), (122, 106), (83, 134), (51, 281), (0, 284)],
                    [(80, 59), (165, 35), (145, 127), (84, 140)],
                )
                self.head = cut(
                    col,
                    a,
                    [(180, 0), (295, 0), (276, 83), (248, 110), (217, 101), (189, 68)],
                    [(155, 50), (245, 74), (261, 115), (168, 130)],
                )
            else:
                self.forearm = cut(
                    col,
                    a,
                    [
                        (247, 203),
                        (355, 170),
                        (344, 318),
                        (227, 323),
                        (224, 264),
                        (257, 232),
                    ],
                    [(236, 188), (315, 168), (313, 224), (248, 223)],
                )
                self.arm = cut(
                    col,
                    a,
                    [
                        (225, 90),
                        (282, 83),
                        (352, 174),
                        (356, 228),
                        (267, 221),
                        (249, 211),
                        (241, 153),
                    ],
                    [(208, 74), (271, 92), (263, 175), (235, 213)],
                )
                self.backward = cut(
                    col,
                    a,
                    [(0, 41), (130, 44), (119, 116), (78, 183), (52, 270), (0, 279)],
                    [(91, 47), (150, 40), (135, 120), (72, 144)],
                )
                self.head = cut(
                    col,
                    a,
                    [(181, 0), (287, 0), (266, 80), (253, 111), (223, 105), (182, 65)],
                    [(169, 58), (245, 69), (269, 123), (186, 109)],
                )
        self.torso = Layer(col, connected(a))

    def draw(self, frame, m, step, reach, turn, weight):
        self.backward.draw(frame, m @ joint(self.other, step * 12 - reach * 7), weight)
        self.torso.draw(frame, m, weight)
        self.head.draw(frame, m @ joint(self.neck, turn, 1 + 0.024 * reach), weight)
        shoulder = m @ joint(self.shoulder, step * 7 + reach * 3)
        self.arm.draw(frame, shoulder, weight)
        grasp = shoulder @ joint(self.elbow, reach * 12 - 5 * step, 1 + 0.10 * reach)
        self.forearm.draw(frame, grasp, weight)
        return [
            point(m, self.neck).tolist(),
            point(grasp, (self.elbow[0] + 98, self.elbow[1] + 7)).tolist(),
        ]


class Defender:
    def __init__(self, plates):
        col, a = tint(cell(plates, "gign"), True)
        self.helmet = cut(
            col,
            a,
            [
                (314, 0),
                (611, 0),
                (592, 139),
                (535, 164),
                (426, 208),
                (348, 231),
                (313, 139),
            ],
            [(399, 120), (593, 106), (612, 190), (364, 250), (351, 162)],
        )
        # The forearm retains the sleeve fabric beneath the raised stock.
        self.weapon = cut(
            col,
            a,
            [
                (0, 146),
                (370, 151),
                (396, 207),
                (345, 254),
                (275, 316),
                (235, 312),
                (203, 300),
                (172, 313),
                (0, 315),
            ],
            [(191, 256), (296, 242), (344, 199), (399, 212), (426, 328), (208, 337)],
        )
        self.body = Layer(col, connected(a))

    @staticmethod
    def pose(n):
        t = TAU * n / COUNT
        age = min((n - f) % COUNT for f in SHOTS)
        kick = (0.1, 1, 0.51, 0.17, -0.04, -0.08, -0.05)[age] if age < 7 else 0
        lift = math.sin(3 * t + 0.35)
        recoil = 13 * kick
        shoulder = (359, 251)
        root = transform(
            shoulder,
            (
                1186 + 23 * math.sin(2 * t - 0.2) + recoil * 0.64,
                524 + 23 * lift - 6 * math.sin(7 * t),
            ),
            0.9 * lift - 1.4 * math.sin(t) + kick * 1.7,
            1.092 + 0.044 * math.sin(2 * t),
        )
        # The sight travels between attackers during the lull in each burst.
        # Solve in the shoulder frame so that breathing does not aim over a target.
        target = target_at(n)
        grip = (359 + recoil * 0.4, 251 + 1.5 * kick)
        delta = point(np.linalg.inv(root), target) - grip
        bearing = math.degrees(math.atan2(delta[1], -delta[0]))
        aim = bearing + 1.88 - kick * 2.3 + 0.27 * math.sin(9 * t)
        weapon = root @ transform(shoulder, grip, aim)
        helmet = root @ joint((466, 176), 1.9 * math.sin(4 * t) - kick * 2.2)
        return root, weapon, helmet

    @staticmethod
    def aim(n):
        _, m, _ = Defender.pose(n)
        muzzle = point(m, (5, 238))
        direction = m[:2, :2] @ [-1.0, -0.030]
        return muzzle, direction / np.linalg.norm(direction)

    def draw(self, frame, n):
        body, weapon, head = self.pose(n)
        self.body.draw(frame, body)
        self.weapon.draw(frame, weapon)
        self.helmet.draw(frame, head)
        return point(head, (456, 7)).tolist()


def target_at(n):
    # Unwrap the adjacent charge across the last-to-first transition.
    for k, (last, kind, x, y, scale, _) in enumerate(RUSH):
        until = (last - n) % COUNT
        previous, prior, px, py, size, _ = RUSH[k - 1]
        span = (last - previous) % COUNT
        if until >= span:
            continue
        start = span - 10 if last - 10 in SHOTS else span - 5
        transfer = float(curve(4, start - 3, span - until))
        old = np.array([px, py + size * (77 if prior == 2 else 54)])
        new = np.array([x, y + scale * (77 if kind == 2 else 54)])
        # Approach is fastest on the final steps. Lead by the projectile flight time.
        approach = 1 / (1 + 0.019 * max(0, until - 4))
        new[0] = new[0] * approach + 805 * (1 - approach)
        return mix(old, new, transfer)
    raise ValueError("Invalid firing beat")


def oscillations(n):
    t = TAU * n / COUNT
    return math.sin(t), math.sin(2 * t + 0.3), math.sin(3 * t - 0.7)


def turbulent(seed, x_scale, y_scale):
    rng = np.random.default_rng(seed)
    pattern = np.zeros((H, W), np.float32)
    for octave in (1, 2, 4, 8, 16, 32, 64):
        size = (max(3, round(octave * y_scale)), max(4, round(octave * x_scale)))
        sample = rng.normal(0, 1, size).astype(np.float32)
        pattern += (
            cv.resize(sample, (W, H), interpolation=cv.INTER_CUBIC) / octave**0.57
        )
    return pattern


class Heavy:
    """Foreground arm, skull, jaw and shoulder follow independent arcs during a swing."""

    def __init__(self, path):
        with Image.open(path) as source:
            if source.size != (1024, 1024):
                raise ValueError("Expected the square heavy infected artwork.")
            src = np.asarray(source.convert("RGB"), np.float32)
        r, g, b = cv.split(src)
        green = g - np.maximum(r, b)
        alpha = connected(curve(196, 14, green))
        src[:, :, 1] = np.minimum(g, np.maximum(r, b) + 2)
        # Cold ambient sky and a hot red reflection from below the jaw.
        tone = src * rgb((0.90, 0.90, 0.91)) + rgb((3, 6, 10))
        edge = cv.dilate(alpha, np.ones((7, 7), np.uint8))
        tone = mix(tone, cv.GaussianBlur(tone, (0, 0), 2.4), (edge - alpha) * 0.65)

        # The inner coat and neck underlap the head. Repaint the hidden collar
        # with an actual strip of coat rather than leaving holes on the downstroke.
        def take(vertices, overlap=None):
            m = polygon(alpha, vertices, 0.98)
            part = Layer(tone, alpha * m)
            if overlap is None:
                alpha[:] *= 1 - m
            else:
                keep = polygon(alpha, overlap, 3)
                alpha[:] *= 1 - m * (1 - keep)
                tile = cv.resize(
                    tone[298:423, 214:366], (1024, 1024), interpolation=cv.INTER_CUBIC
                )
                tone[:] = mix(tone, tile * 0.5, keep * m)
            return part

        self.fist = take(
            [
                (17, 730),
                (53, 662),
                (83, 632),
                (131, 601),
                (161, 595),
                (192, 586),
                (229, 594),
                (259, 606),
                (331, 657),
                (405, 689),
                (485, 754),
                (550, 775),
                (559, 900),
                (488, 909),
                (438, 863),
                (335, 879),
                (299, 945),
                (232, 1024),
                (0, 1024),
                (0, 780),
            ],
            [
                (0, 495),
                (246, 543),
                (569, 771),
                (576, 936),
                (330, 881),
                (197, 866),
                (1, 855),
            ],
        )
        self.arm = take(
            [
                (0, 286),
                (242, 227),
                (303, 228),
                (354, 277),
                (414, 375),
                (403, 478),
                (356, 573),
                (322, 637),
                (281, 737),
                (188, 884),
                (0, 882),
            ],
            [(248, 195), (394, 207), (503, 437), (372, 715), (312, 716), (236, 410)],
        )
        self.jaw = take(
            [
                (635, 200),
                (605, 229),
                (588, 264),
                (608, 286),
                (667, 312),
                (684, 277),
                (698, 222),
                (722, 233),
                (717, 280),
                (663, 365),
                (588, 345),
                (540, 290),
                (571, 220),
            ],
            [(545, 199), (703, 208), (714, 310), (649, 374), (529, 320)],
        )
        self.head = take(
            [
                (400, 0),
                (865, 0),
                (871, 289),
                (761, 325),
                (681, 315),
                (618, 385),
                (564, 346),
                (536, 287),
                (535, 231),
                (502, 166),
                (423, 145),
            ],
            [(457, 124), (683, 188), (757, 277), (675, 399), (556, 351), (496, 264)],
        )
        self.chest = Layer(tone, alpha)

    def draw(self, frame, n):
        t = n * TAU / COUNT
        # Three attacks per loop. A long windup, abrupt lunge and longer recovery.
        phase = (n + 18) % 96
        push = float(curve(22, 37, phase) * curve(80, 44, phase))
        breath = math.sin(4 * t)
        root = transform(
            (541, 329),
            (
                880 + 34 * math.sin(t) - 46 * push,
                231 - 24 * math.cos(3 * t) + 48 * push,
            ),
            -8 + 4.7 * math.cos(3 * t) - 7 * push,
            0.496 + 0.025 * breath + 0.082 * push,
        )
        head = root @ joint((569, 271), 6.3 * math.sin(3 * t + 0.4) - 9 * push)
        chin = head @ joint(
            (567, 234), -4 * math.cos(6 * t) + 6 * push, 1 + 0.049 * push
        )
        near = root @ joint((313, 344), -18 + 24 * push + 9 * math.sin(3 * t + 0.44))
        fist = near @ joint(
            (215, 616), 7 * math.cos(3 * t) + 10 * push, 1.075 + 0.24 * push
        )
        self.chest.draw(frame, root)
        self.head.draw(frame, head)
        self.jaw.draw(frame, chin)
        self.arm.draw(frame, near)
        self.fist.draw(frame, fist)
        return {
            "eye": point(head, (637, 143)).tolist(),
            "hand": point(fist, (267, 790)).tolist(),
        }


class Avenue:
    """The hand-painted buildings and independent flare, smoke and soot layers."""

    def __init__(self, art):
        with Image.open(art / "exhibition/avenue.png") as image:
            street = np.asarray(
                image.convert("RGB")
                .crop((0, 0, 1536, 880))
                .resize((W, H), Image.Resampling.LANCZOS),
                np.float32,
            )
        skin = grit(art / "art")
        density_map = turbulent(721, 9, 5) + 0.30 * turbulent(658, 28, 15)
        self.plume = clamp(0.49 + 0.26 * density_map + 0.008 * skin)
        self.grain = (skin * 0.085)[:, :, None]
        self.falloff = (curve(559, 863, Y + 17 * density_map) * 0.44)[:, :, None]
        self.sky = mix(
            street, rgb((245, 242, 233)), curve(656, 440, X) * curve(386, 126, Y) * 0.24
        )
        self.sky = (self.sky - 102) * 1.077 + 99
        fire = curve(523, 220, X) * curve(303, 573, Y + density_map * 18)
        soot = clamp(0.54 + turbulent(254, 6, 9) * 0.28)
        self.fumes = Layer(
            np.zeros_like(street) + rgb((222, 51, 28)), fire * soot * 0.93
        )
        self.fog = Layer(
            np.zeros_like(street) + rgb((237, 115, 76)),
            self.plume * curve(268, 480, Y) * curve(720, 506, Y) * 0.53,
        )
        bank = clamp(0.44 + turbulent(538, 7, 9) * 0.29)
        bank *= curve(288, 467, Y) * curve(669, 444, Y)
        self.ash = Layer(np.zeros_like(street) + rgb((132, 124, 118)), bank * 0.43)
        smoke = (
            clamp(0.48 - density_map * 0.29) * curve(223, 479, Y) * curve(734, 449, Y)
        )
        self.red = Layer(
            np.zeros_like(street) + rgb((198, 45, 30)),
            smoke * curve(984, 332, X) * 0.96,
        )

    def draw(self, n):
        a, b, c = oscillations(n)
        # Overscan: cover the whole window even at the extremes of the slow tracking move.
        m = transform(
            (744, 499), (743 + 14 * a, 500 + 8 * b), 0.21 * c, 1.044 + 0.011 * b
        )
        frame = cv.warpAffine(self.sky, m[:2], (W, H), borderMode=cv.BORDER_REFLECT_101)
        self.fumes.draw(
            frame, transform((236, 512), (210 + 75 * a, 478 + 36 * b), 2 * c, 1.15)
        )
        return frame

    def atmosphere(self, frame, n):
        t = TAU * n / COUNT
        a, b, c = oscillations(n)
        flare = 0.86 + 0.13 * math.sin(13 * t) + 0.09 * math.cos(27 * t)
        self.red.draw(
            frame, transform((455, 466), (407 + 90 * b, 453 + 41 * c), 2 * a, 1.24)
        )
        glow(frame, (493 + 54 * b, 481 + 35 * c), 142, rgb((153, 44, 15)) * flare)
        self.ash.draw(
            frame, transform((671, 447), (690 - 70 * a, 436 + 21 * b), 1.8 * c, 1.23)
        )

    def finish(self, frame):
        frame[:] = mix(frame, rgb((8, 10, 13)), self.falloff)
        frame += self.grain


def distant_wave(plates):
    rng = random.Random(594)
    waves = []
    for row, (top, height, opacity) in enumerate(
        [(426, 161, 0.33), (445, 227, 0.51), (469, 328, 0.69), (476, 502, 0.84)]
    ):
        x = int(193 - 121 * row)
        wave = []
        while x < 1270:
            sheet = rng.choice(["workers", "horde"])
            k = rng.randrange(6)
            im = cell(plates, sheet, k)
            h = height * rng.uniform(0.83, 1.17)
            scale = h / im.shape[0]
            w = int(scale * im.shape[1])
            actor = cv.resize(im, (w, int(h)), interpolation=cv.INTER_AREA)
            if rng.random() > 0.6:
                actor = actor[:, ::-1]
            y = top - 0.014 * (x - 745) + rng.uniform(-17, 14) + 12 * math.sin(x / 105)
            val = actor[:, :, :3].mean(2)
            detail = np.clip(val - 38, 0, 210)[:, :, None]
            c = rgb((9, 15, 17)) + detail * rgb((0.59, 0.50, 0.41))
            a = actor[:, :, 3] / 255
            rim = clamp(
                a
                - cv.warpAffine(
                    a, np.float32([[1, 0, 2 * scale], [0, 1, 4 * scale]]), (w, int(h))
                )
            )
            c += rim[:, :, None] * rgb((199, 79, 23))
            paint = mix(rgb((164, 73, 58)), c, opacity)
            wave.append((Layer(paint, a), x, y, w, h, rng.random() * TAU))
            x += max(19, int(w * rng.uniform(0.50, 0.79)))
        waves.append(wave)
    return waves


# One beat per attacker. The hit frame is derived from the last tracer in the burst.
# A runner enters behind the others, pushes into the foreground, then falls out of shot.
RUSH = (
    (18, 2, 502, 454, 1.15, -12),
    (53, 0, 336, 434, 1.15, 8),
    (91, 1, 482, 422, 1.12, -4),
    (132, 2, 439, 384, 1.35, -8),
    (164, 1, 334, 445, 1.07, 10),
    (201, 0, 493, 399, 1.21, -8),
    (243, 2, 477, 439, 1.05, 8),
    (276, 0, 311, 452, 0.98, -6),
)


class Siege:
    def __init__(self, plates, art):
        self.sky = Avenue(art)
        self.heavy = Heavy(art / "exhibition/rescue.png")
        self.waves = distant_wave(plates)
        self.guard = Defender(plates)
        self.charge = [
            Infected(plates, name, 0) for name in ("workers", "horde", "leader")
        ]
        self.lanes = []
        for sheet, i, x, y, h in [
            ("workers", 3, 158, 451, 555),
            ("workers", 5, 1040, 397, 609),
            ("horde", 4, 51, 470, 680),
        ]:
            ink, alpha = tint(cell(plates, sheet, i))
            self.lanes.append(
                (Layer(ink, alpha), x, y, h / alpha.shape[0], alpha.shape[1] / 2)
            )

    def crowd(self, frame, n):
        t = TAU * n / COUNT
        marks = []
        for i, row in enumerate(self.waves):
            for j, (actor, x, y, w, h, phase) in enumerate(row):
                footfall = t * (13 + (i + j) % 5) + phase
                drift = math.sin(2 * t + phase)
                advance = 0.047 * math.sin(4 * t + phase)
                p = w * 0.5, h * 0.65
                q = (
                    x + p[0] + (6 + i * 4) * drift,
                    y + p[1] - (5 + i * 3) * math.sin(footfall),
                )
                actor.draw(
                    frame, transform(p, q, 4 * math.cos(footfall + 0.25), 1 + advance)
                )
            if i == 1:
                self.sky.fog.draw(
                    frame,
                    transform(
                        (682, 506),
                        (705 + 71 * math.sin(t), 539 + 37 * math.cos(2 * t)),
                        0,
                        1.17,
                    ),
                )
            if i == 2:
                marks.extend(self.attackers(frame, n, rear=True))
                glow(frame, (751 + 90 * math.cos(2 * t), 412), 122, rgb((91, 42, 12)))
        for k, (actor, x, y, scale, w) in enumerate(self.lanes):
            phase = (11 + k) * t + k * 1.34
            reach = 0.5 + 0.5 * math.sin(4 * t + k)
            at = (
                x + 26 * math.cos(phase + 0.12) + 33 * math.sin(3 * t + k),
                y + 51 - 22 * math.sin(phase) + 27 * math.sin(4 * t + k),
            )
            actor.draw(
                frame,
                transform(
                    (w, 49),
                    at,
                    7 * math.cos(phase) - 3 * reach,
                    scale * (0.91 + 0.16 * reach),
                ),
                0.74,
            )
        self.sky.ash.draw(
            frame,
            transform(
                (718, 437),
                (682 - 62 * math.sin(2 * t), 449 + 35 * math.cos(t)),
                0,
                1.18,
            ),
        )

        marks.extend(self.attackers(frame, n, rear=False))
        return marks

    def attackers(self, frame, n, rear):
        marks = []
        entries = []
        for start, i, x, y, size, turn in RUSH:
            age = (n - start + 82) % COUNT - 82
            if -57 <= age < 26 and (age < -28 if rear else age >= -34):
                entries.append((age, start, i, x, y, size, turn))
        for age, start, i, x, y, size, turn in sorted(entries):
            # The head stays near eye level until the first hit. Depth changes inversely
            # with distance. Alternating shoulders and a leading wrist break the stride.
            actor = self.charge[i]
            phase = n * TAU / 16 + i * 0.9 + start * 0.54
            reach = math.sin(phase * 0.5 + i * 0.7)
            step = math.sin(phase)
            lean = math.cos(phase)
            fall = max(0, age - 4)
            # The head clears the back row first. Transition between depth groups
            # over six frames as the runner crosses the last rank of silhouettes.
            entrance = float(curve(-57, -39, age))
            front = float(curve(-34, -28, age))
            progress = 1 / (1 + 0.019 * max(0, -age))
            recoil = sum(
                22 * math.exp(-0.49 * (age - 5 - s))
                for s in (-10, -5, 0)
                if 0 <= age - 5 - s < 6 and start + s in SHOTS
            )
            scale = size * progress * (1 + 0.025 * lean + 0.012 * fall)
            ax = (
                x
                + (805 - x) * (1 - progress)
                + step * 22 * progress
                - recoil
                - fall * 7
            )
            ay = y + (437 - y) * (1 - progress) + lean * 17 * progress
            ay += (
                72 * (1 - entrance)
                + max(0, -age - 16) * 0.51
                + min(7, age) * 0.1
                + 1.58 * fall**2
            )
            roll = turn + 5 * step + 0.45 * recoil + 1.82 * fall
            pose = transform((actor.neck[0], 22), (ax, ay), roll, scale)
            weight = (0.65 + 0.38 * progress) * (0.78 if i == 0 else 1.0)
            opacity = entrance if rear else front
            if opacity <= 0:
                continue
            if opacity < 1:
                before = frame.copy()
            limbs = actor.draw(
                frame, pose, step, reach, 6 * lean + 0.49 * recoil, weight
            )
            if opacity < 1:
                cv.addWeighted(frame, opacity, before, 1 - opacity, 0, dst=frame)
            if not rear or front <= 0:
                marks.append(
                    {
                        "start": start,
                        "age": age,
                        "points": limbs,
                        "origin": [ax, ay],
                        "scale": scale,
                    }
                )
        return marks

    def draw(self, n):
        frame = self.sky.draw(n)
        heavy = self.heavy.draw(frame, n)
        self.sky.atmosphere(frame, n)
        marks = self.crowd(frame, n)
        smoke(frame, n, self.sky.plume)
        helmet = self.guard.draw(frame, n)
        self.sky.finish(frame)
        wind(frame, n)
        events = fire(frame, n, self.sky.plume)
        casings = brass(frame, n)
        return sat(frame), {
            "n": n,
            "heavy": heavy,
            "attacks": marks,
            "helmet": helmet,
            "muzzle": Defender.aim(n)[0].tolist(),
            "shots": events,
            "cases": casings,
        }


def wind(frame, n):
    """Looping embers and paper shreds with independent depth, drag and tumble."""
    t = n / COUNT
    # Keep particle colours and trajectories deterministic when neighbours exit the frame.
    rng = random.Random(952)
    sheet = frame.copy()
    for i in range(181):
        phase = rng.uniform(0, 1)
        z = rng.uniform(0.24, 1)
        progress = (t * rng.randrange(1, 4) + phase) % 1
        u = TAU * progress
        x = int(rng.uniform(-175, W) + progress * 245 + math.sin(u + phase) * 33)
        y = int((1 - progress) * 952 - 68 + 13 * math.sin(3 * u))
        size = rng.uniform(1.4, 8.1) * z
        col = rng.choice([(242, 208, 161), (237, 52, 31), (17, 16, 14), (255, 119, 43)])
        if min(y + 50, x + 35, H - y + 50, W - x + 35) < 0 or x * 0.47 + y < 540:
            continue
        if y < 304:
            col = (55, 36, 29)
        if i % 3 == 1 and y > 384:
            dx, dy = round(size * 1.5), round(size * -2)
            cv.line(sheet, (x, y), (x + dx, y + dy), col, 1)
        else:
            a = -0.8 + math.sin(u * 3 + i) * 0.58
            axis = np.array([math.cos(a), math.sin(a)])
            ortho = np.array([-axis[1], axis[0]])
            tip = np.array([x, y])
            poly = np.array(
                [
                    tip + axis * size * 2,
                    tip + ortho * size * 0.52 * math.cos(u * 2),
                    tip - axis * size,
                    tip - ortho * size * 0.39 + axis * size * 0.29,
                ]
            )
            cv.fillConvexPoly(sheet, poly.astype(np.int32), col)
    cv.addWeighted(frame, 0.23, sheet, 0.77, 0, dst=frame)


def smoke(frame, n, fog):
    for start in SHOTS:
        age = (n - start) % COUNT
        if not 1 <= age <= 21:
            continue
        origin, direction = Defender.aim(start)
        center = (
            origin + direction * (31 + age * 5.3) - [0, 0.21 * age * age + age * 1.3]
        )
        x, y = center
        width = 46 + age * 4
        height = 12 + age * 2.25
        left, top = max(0, int(x - 2 * width)), max(0, int(y - 3 * height))
        roi = np.s_[top : int(y + 3 * height), left : int(x + 2 * width)]
        vapor = np.exp(
            -0.5 * (((X[roi] - x) / width) ** 2 + ((Y[roi] - y) / height) ** 2)
        )
        fine = fog[
            start * 2 % 336 : start * 2 % 336 + vapor.shape[0],
            80 + age * 6 : 80 + age * 6 + vapor.shape[1],
        ]
        frame[roi] = mix(
            frame[roi],
            rgb((179, 168, 156)),
            vapor * (1 - age / 22) ** 1.45 * fine * 0.5,
        )


def flash(frame, origin, direction, n, plume):
    """Paint a short off-axis gas cone and the local bounce light on the sleeve."""
    x, y = origin
    perp = direction[::-1] * [-1, 1]
    box = np.s_[int(y) - 118 : int(y) + 118, int(x) - 209 : int(x) + 87]
    u, v = X[box] - x, Y[box] - y
    rng = random.Random(n)
    length = rng.uniform(100, 151)
    taper = u * direction[0] + v * direction[1]
    distance = u * perp[0] + v * perp[1]
    detail = plume[n + 45 : n + 45 + u.shape[0], n * 2 : n * 2 + u.shape[1]]
    core = np.exp(-0.5 * ((taper - 23) ** 2 / 23**2 + distance**2 / 10**2)) * curve(
        -9, 3, taper
    )
    jet = (
        curve(-2, 6, taper)
        * curve(length, 16, taper)
        * np.exp(-0.5 * (distance / (4 + 0.10 * abs(taper))) ** 2)
    )
    # The powder jets fan above and below the barrel axis, fading unevenly.
    rays = 0
    for slope in (-1.16, 1.4, -0.45, 0.53, 0.1):
        ratio = rng.uniform(0.71, 1.35) * slope
        span = length * rng.uniform(0.35, 0.66)
        rays += (
            curve(0, 12, taper)
            * curve(span, 3, taper)
            * np.exp(-0.5 * ((distance - taper * ratio) / (5 + 0.01 * abs(taper))) ** 2)
        )
    field = (0.59 + detail * 1.25) * (2.1 * core + 1.53 * jet + 1.72 * rays)
    frame[box] += field[:, :, None] * rgb((239, 130, 58))
    glow(frame, origin, 41, rgb((184, 71, 14)))
    glow(frame, origin - direction * 72, 166, rgb((64, 28, 5)))
    for k in range(13):
        p0 = origin + direction * rng.uniform(17, 136) + perp * rng.uniform(-42, 42)
        p1 = p0 + direction * rng.uniform(3, 18) + perp * rng.uniform(-3, 3)
        cv.line(
            frame,
            tuple(np.rint(p0).astype(int)),
            tuple(np.rint(p1).astype(int)),
            (255, 193, 93),
            1,
        )


def tracer(frame, origin, direction, age, distance_to_target):
    # Use the release pose throughout flight, even as the rifle kicks back.
    # The projected streak narrows slightly as it moves deeper into the crowd.
    start = (0.012, 0.101, 0.299, 0.524, 0.759)[age] * distance_to_target
    size = (0.097, 0.221, 0.246, 0.256, 0.241)[age] * distance_to_target
    tail, head = origin + direction * start, origin + direction * (start + size)
    px, py = tail
    qx, qy = head
    box = np.s_[
        int(min(py, qy)) - 21 : int(max(py, qy)) + 22, int(qx) - 27 : int(px) + 28
    ]
    u, v = X[box] - px, Y[box] - py
    along = (u * direction[0] + v * direction[1]) / size
    distance = u * direction[1] - v * direction[0]
    ramp = curve(-0.14, 0.75, along) * curve(1.05, 0.96, along)
    line = np.exp(-0.5 * (distance / 1.37) ** 2)
    hot = np.exp(-0.5 * (distance / 4.1) ** 2)
    streak = line[:, :, None] * rgb((255, 235, 171)) + hot[:, :, None] * rgb(
        (160, 65, 12)
    )
    frame[box] += streak * ramp[:, :, None]
    glow(frame, head, 9, rgb((141, 69, 13)))
    glow(frame, head, 2.55, rgb((220, 209, 157)))
    return {
        "age": age,
        "origin": origin.tolist(),
        "tail": tail.tolist(),
        "head": head.tolist(),
    }


def brass(frame, n):
    """Projection of a spinning case. Launch velocity and origin are fixed at the shot."""
    casings = []
    for start in SHOTS:
        age = (n - start) % COUNT
        if not 1 <= age <= 16:
            continue
        _, gun, _ = Defender.pose(start)
        origin = point(gun, (254, 230))
        drift = 5.3 + 2.35 * math.sin(start * 0.63)
        t = age - 0.56
        x, y = origin + [
            drift * t + 1.3 * math.sin(t * 0.31),
            -t * (22 + 4 * math.cos(start)) + 1.79 * t * t,
        ]
        v = np.array((x, y))
        if y > H + 22 or x > W + 22:
            continue
        a = t * (0.55 + 0.16 * math.cos(start)) + 0.5
        long = np.array((math.cos(a), math.sin(a)))
        side = np.array((-long[1], long[0]))
        half = (7.7 + 0.18 * t) * (0.49 + 0.51 * abs(math.cos(1.4 * a)))

        def stroke(dx, dy, ex, ey, c, size, v=v, long=long, half=half, side=side):
            u = np.rint(v + long * (dx * half) + side * dy).astype(int)
            w = np.rint(v + long * (ex * half) + side * ey).astype(int)
            cv.line(frame, tuple(u), tuple(w), c, size)

        stroke(-1, 0, 1, 0, (44, 28, 22), 5)
        stroke(-1, 0, 1, 0, (160, 92, 40), 3)
        stroke(-0.85, -1, 1, -1, (251, 209, 119), 1)
        stroke(-0.87, -2, -0.87, 2, (234, 152, 72), 2)
        stroke(0.91, -1, 0.91, 1, (89, 51, 31), 2)
        glow(frame, v, 6, rgb((51, 31, 5)) * max(0.08, 1 - 0.056 * age))
        casings.append([start, float(x), float(y)])
    return casings


def fire(frame, n, plume):
    events = []
    for start in SHOTS:
        age = (n - start) % COUNT
        if age > 11:
            continue
        origin, direction = Defender.aim(start)
        travel = (target_at(start)[0] - origin[0]) / direction[0]
        if age == 0:
            flash(frame, origin, direction, n, plume)
        if age <= 4:
            events.append(tracer(frame, origin, direction, age, travel))
        elif age <= 9:
            # A shower of flecks after impact contrasts with the slower ambient cinders.
            impact = origin + direction * travel
            dust = random.Random(start * 847)
            glow(frame, impact, 27, rgb((130, 50, 8)) * (1 - (age - 5) / 5))
            for _ in range(8):
                v = np.array([dust.uniform(-14, 7), dust.uniform(-16, 5)])
                p1 = impact + v * (age - 4) + [0, (age - 5) ** 2 * 0.75]
                p0 = p1 - v * 0.63
                cv.line(
                    frame,
                    tuple(p0.astype(int)),
                    tuple(p1.astype(int)),
                    (251, 153, 62),
                    1,
                )
    return events


def sha(path):
    with path.open("rb") as f:
        return file_digest(f, "sha256").hexdigest()


def render(args):
    refs = [
        args.plates / (name + ".png") for name in ("gign", "leader", "workers", "horde")
    ]
    refs.extend(
        args.art / name
        for name in (
            "art/paper/rough_plaster_broken.jpg",
            "art/paper/concrete_wall_003.jpg",
            "art/paper/concrete_floor_worn_001.jpg",
            "exhibition/avenue.png",
            "exhibition/rescue.png",
        )
    )
    inputs = {p.name: sha(p) for p in refs}
    frames = (
        range(COUNT)
        if args.frames is None
        else sorted({int(v) for v in args.frames.split(",")})
    )
    if not frames or frames[0] < 0 or frames[-1] >= COUNT:
        raise ValueError("Frame index outside the loop")
    args.output.mkdir(parents=True, exist_ok=True)
    stage = Siege(args.plates, args.art)
    timeline = []
    elapsed = []
    for num in frames:
        tick = time.perf_counter()
        image, marks = stage.draw(num)
        elapsed.append(time.perf_counter() - tick)
        Image.fromarray(image).save(
            args.output / f"frame-{num:04d}.png", compress_level=1
        )
        timeline.append(marks)
        if len(timeline) % 24 == 0 or len(timeline) == len(frames):
            print(
                f"{len(timeline)}/{len(frames)} ({sum(elapsed) / len(elapsed):.3f} s/frame)",
                flush=True,
            )
    report = {
        "width": W,
        "height": H,
        "fps": FPS,
        "inputs": inputs,
        "shots": SHOTS,
        "frames": timeline,
        "renderSeconds": elapsed,
    }
    (args.output / "composition.json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("art", "plates", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--frames", help="Comma-separated frame numbers for art review")
    render(parser.parse_args())
