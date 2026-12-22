"""Two-dimensional matte painting and pivoted cels for the launcher cutscene."""

import math

import cv2 as cv
import numpy as np

W, H, FPS, COUNT = 1440, 810, 24, 288
TAU = 2 * math.pi

Y, X = np.mgrid[0:H, 0:W].astype(np.float32)


def clamp(x):
    return np.clip(x, 0, 1)


def curve(a, b, v):
    t = clamp((v - a) / (b - a))
    return t * t * (3 - 2 * t)


def rgb(x):
    return np.array(x, np.float32)


def blur(m, d):
    return cv.GaussianBlur(m, (0, 0), d)


def sat(x):
    return np.clip(x, 0, 255).astype(np.uint8)


def mix(bg, fg, a):
    if not np.isscalar(a) and a.ndim == 2:
        a = a[:, :, None]
    return bg + (fg - bg) * a


def lut(v, pts):
    return np.stack(
        [np.interp(v, [p[0] for p in pts], [p[c] for p in pts]) for c in (1, 2, 3)],
        axis=2,
    ).astype(np.float32)


def transform(anchor, place, angle=0, scale=1):
    mat = np.eye(3)
    mat[:2] = cv.getRotationMatrix2D(
        tuple(float(v) for v in anchor), float(angle), float(scale)
    )
    mat[:2, 2] += np.subtract(place, anchor)
    return mat


def joint(pivot, angle, scale=1):
    return transform(pivot, pivot, angle, scale)


def point(mat, p):
    return (mat @ np.array([*p, 1.0]))[:2]


def polygon(alpha, points, soft=0.85):
    m = np.zeros(alpha.shape, np.uint8)
    cv.fillPoly(m, [np.array(points, np.int32)], 255, cv.LINE_AA)
    return blur(m.astype(np.float32) / 255, soft)


class Layer:
    """Keep paint premultiplied and transform only the occupied stage rectangle."""

    def __init__(self, rgb_pixels, alpha):
        x, y, w, h = cv.boundingRect((alpha > 0.002).astype("uint8"))
        self.box = np.array(
            [[x, y, 1], [x + w, y, 1], [x + w, y + h, 1], [x, y + h, 1]]
        ).T
        self.origin = (x, y)
        roi = np.s_[y : y + h, x : x + w]
        self.paint = np.dstack((rgb_pixels[roi] * alpha[roi][:, :, None], alpha[roi]))

    def draw(self, frame, matrix, light=1.0):
        m = matrix[:2].copy()
        vertices = m @ self.box
        x, y = np.maximum(0, np.floor(vertices.min(1) - 1).astype(int))
        x1, y1 = np.minimum((W, H), np.ceil(vertices.max(1) + 1).astype(int))
        if x >= x1 or y >= y1:
            return
        m[:, 2] += m[:, :2] @ self.origin - (x, y)
        pixels = cv.warpAffine(self.paint, m, (x1 - x, y1 - y), flags=cv.INTER_LINEAR)
        rect = frame[y:y1, x:x1]
        rect *= 1 - pixels[:, :, 3:4]
        rect += pixels[:, :, :3] * light


def glow(frame, center, sigma, tone):
    cx, cy = center
    x0, y0 = max(0, int(cx - 3 * sigma)), max(0, int(cy - 3 * sigma))
    x1, y1 = min(W, int(cx + 3 * sigma) + 1), min(H, int(cy + 3 * sigma) + 1)
    if x1 <= x0 or y1 <= y0:
        return
    roi = np.s_[y0:y1, x0:x1]
    value = np.exp(-((X[roi] - cx) ** 2 + (Y[roi] - cy) ** 2) / (2 * sigma * sigma))
    frame[roi] += value[:, :, None] * tone
