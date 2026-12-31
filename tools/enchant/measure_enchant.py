#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Measure tail peak bounds for an offline synth_enchant.py output directory.

Run with Python 3.11 and NumPy 1.26.4. No playback, network or output files.
Print the initializer with --print-rows, or verify its rows in a .cpp with
--check path/to/ammo_enchant_effects_world.cpp. A source patch is accepted.
"""
from __future__ import annotations

import argparse
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
import re
import sys
import wave

for key in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
    os.environ[key] = "1"

import numpy as np

RATE = 22050
BINS = (0, 20, 40, 80, 160, 320, 640)
UPSAMPLE = 8


def reconstruct(signal, count, factor):
    """Zero-extend before interpolation. Split the old Nyquist coefficient."""
    if len(signal) > count:
        raise ValueError("Unexpected sample length, adjust the transform size")
    spectrum = np.fft.rfft(signal, count)
    spectrum[-1] *= 0.5
    return factor * np.fft.irfft(spectrum, count * factor)


def bounds(signal, count=32768):
    x = np.abs(reconstruct(signal, count, UPSAMPLE))
    bounds = [np.max(x[ms * RATE * UPSAMPLE // 1000:], initial=0.0) for ms in BINS]
    return np.ceil(255 * np.asarray(bounds)).astype(int)


def fuse_bounds(x):
    # All pitches are integral. A 200x grid represents every 1/100 input
    # sample exactly. Also exercise left-neighbour and linear interpolation
    # as conservative alternatives to ideal reconstruction.
    count = 1 << (len(x) + 511).bit_length()
    grid = reconstruct(x, count, 200)
    original = np.arange(len(x))
    result = bounds(x)
    for pitch in range(100, 127):
        size = (100 * len(x) + pitch - 1) // pitch
        index = np.arange(size) * pitch
        for variant in (grid[2 * index], x[index // 100],
                        np.interp(index / 100, original, x, right=0.0)):
            result = np.maximum(result, bounds(variant, count))
    return result


def read_bank(root):
    rows = json.loads((root / "manifest.json").read_bytes())["items"]
    if len(rows) != 30:
        raise ValueError("Expected all 30 samples in manifest.json")
    for ident, row in enumerate(rows, 1):
        name = f"sound/goldcraft/ench/e{ident:02}.wav"
        if row["id"] != ident or row["file"] != name:
            raise ValueError(f"Expected {name}")
        raw = (root / name).read_bytes()
        if sha256(raw).hexdigest() != row["sha256"]:
            raise ValueError(f"{name} does not match manifest.json")
        with wave.open(BytesIO(raw), "rb") as w:
            if w.getparams()[:5] != (1, 2, RATE, row["frames"], "NONE"):
                raise ValueError(f"Invalid mono PCM format for {name}")
            x = np.frombuffer(w.readframes(w.getnframes()), "<i2") / 32768.0
        if len(x) != row["frames"] or not 0 < len(x) < 32768:
            raise ValueError(f"Invalid frame count for {name}")
        peaks = fuse_bounds(x) if ident == 24 else bounds(x)
        if peaks[0] > 255 or (np.diff(peaks) > 0).any():
            raise ValueError(f"Invalid peak bounds for {name}")
        yield tuple(map(int, peaks))


def format_table(rows):
    return "".join("    {" + ", ".join(f"{j:3d}" for j in row)
                   + f"}},  // e{i:02}\n" for i, row in enumerate(rows, 1))


def check_table(path, expected):
    source = path.read_text(encoding="utf-8")
    # Accept annotated raw rows, source or unified patches.
    rows = re.findall(r"^[+ \t]*\{([0-9, \t]+)\},[ \t]*//[ \t]*e(\d\d)[ \t]*$", source, re.M)
    if len(rows) != len(expected):
        raise ValueError(f"Expected {len(expected)} annotated eNN rows, got {len(rows)}")
    for ident, ((raw, label), want) in enumerate(zip(rows, expected, strict=True), 1):
        have = tuple(map(int, raw.split(",")))
        if label != f"{ident:02}" or have != want:
            raise ValueError(f"Expected e{ident:02} {want}, got e{label} {have}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--check", type=Path)
    parser.add_argument("--print-rows", action="store_true")
    args = parser.parse_args()
    rows = list(read_bank(args.root))
    if args.check:
        check_table(args.check, rows)
    table = format_table(rows)
    if args.print_rows or not args.check:
        sys.stdout.write(table)
    print(f"{len(rows)} x 7 peaks, initializer SHA-256 {sha256(table.encode()).hexdigest()}", file=sys.stderr)


if __name__ == "__main__":
    main()
