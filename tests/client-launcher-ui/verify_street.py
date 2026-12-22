"""Check the street battle's authored trajectories against the packed runtime JPEGs."""

import argparse
import json
import math
from pathlib import Path
import struct

import cv2 as cv
import numpy as np


def require(condition, message):
    if not condition:
        raise ValueError(message)


def highlight(luma, xy, radius):
    """Sample the actual bright tip and its background at the authored location."""
    x, y = map(round, xy)
    h, w = luma.shape
    require(15 <= x < w - 15 and 15 <= y < h - 15, f"Offscreen effect at {x},{y}")
    patch = luma[y - radius:y + radius + 1, x - radius:x + radius + 1]
    field = luma[y - 15:y + 16, x - 15:x + 16]
    return int(patch.max()), float(np.median(field))


def verify(composition, movie):
    data = json.loads(composition.read_text(encoding="utf-8"))
    frames, starts = data["frames"], data["shots"]
    require(len(starts) == 21 and starts == sorted(set(starts)), "Expected 21 distinct shots")
    require([row["n"] for row in frames] == list(range(288)), "Incomplete street loop")
    require(all(0 <= t < len(frames) for t in starts), "Shot outside loop")
    distances, streaks, casings, gaps = [], [], [], []
    previous = first = None
    with movie.open("rb") as stream:
        header = struct.unpack("<8s4i", stream.read(24))
        require(header == (b"BSCENE01", 1440, 810, 24, 288), "Wrong street film")
        sizes = struct.unpack("<288i", stream.read(4 * len(frames)))
        require(all(4 <= size <= 512 * 1024 for size in sizes) and
                sum(sizes) <= 64 * 1024 * 1024, "Invalid JPEG table")
        for row, size in zip(frames, sizes):
            n = row["n"]
            pixels = cv.imdecode(np.frombuffer(stream.read(size), np.uint8), cv.IMREAD_COLOR)
            require(pixels is not None and pixels.shape == (810, 1440, 3), f"Bad frame {n}")
            luma = cv.cvtColor(pixels, cv.COLOR_BGR2GRAY)
            if previous is None:
                first = luma
            else:
                gaps.append(float(cv.mean(cv.absdiff(previous, luma))[0]))
            previous = luma
            for ray in row["shots"]:
                age = ray["age"]
                start = (n - age) % len(frames)
                require(start in starts and 0 <= age <= 4, f"Unexpected tracer at {n}")
                peak, background = highlight(luma, ray["head"], 3)
                # At release the flash itself can fill the entire 31 px neighbourhood.
                require(peak >= 230 and (age == 0 or peak - background > 35),
                        f"Missing tracer at {n}")
                streaks.append((start, age))
            for start, x, y in row["cases"]:
                peak, background = highlight(luma, (x, y), 4)
                require(peak - background > 80, f"Missing ejected brass at {n}")
                casings.append((start, (n - start) % len(frames)))
        require(not stream.read(1), "Unexpected data after final frame")

    require(sorted(streaks) == [(s, age) for s in starts for age in range(5)],
            "Missing or duplicated tracer phase")
    require(sorted(casings) == [(s, age) for s in starts for age in range(1, 17)],
            "Missing or duplicated brass phase")
    for start in starts:
        muzzle = frames[start]["muzzle"]
        last = 0
        for age in range(5):
            row = frames[(start + age) % len(frames)]
            ray = next(r for r in row["shots"] if r["age"] == age)
            distance = math.dist(muzzle, ray["head"])
            require(ray["origin"] == muzzle and distance > last and
                    ray["head"][0] < ray["tail"][0] < muzzle[0],
                    f"Tracer detached from its firing pose or reversed at {start}+{age}")
            last = distance
        require(last > 200, f"Short flight at {start}")
        distances.append(last)
        heights = [next(y for s, _, y in frames[(start + age) % len(frames)]["cases"]
                        if s == start) for age in range(1, 17)]
        require(min(heights) < min(heights[0], heights[-1]) - 20,
                f"Brass did not rise and fall at {start}")

    seam = float(cv.mean(cv.absdiff(first, previous))[0])
    require(min(gaps) > 0 and 0 < seam <= np.percentile(gaps, 95),
            "Frozen frame or abrupt loop boundary")
    return dict(shots=len(starts), tracerSamples=len(streaks), brassSamples=len(casings),
                travelPixels=[round(min(distances), 2), round(max(distances), 2)],
                seamLumaDelta=round(seam, 3), frameLumaDeltaP95=round(float(np.percentile(gaps, 95)), 3))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("composition", type=Path)
    parser.add_argument("movie", type=Path)
    args = parser.parse_args()
    cv.setNumThreads(2)
    print(json.dumps(verify(args.composition, args.movie), indent=2))
