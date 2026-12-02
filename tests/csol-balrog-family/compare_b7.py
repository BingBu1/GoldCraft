#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare the actual host TU with private SHA-guarded original B7 replays.

Run the private original replays first. This checker consumes their numeric
outputs, never loads or distributes original game binaries.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def flatten(value):
    if isinstance(value, list):
        return [item for child in value for item in flatten(child)]
    return [value]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    particles_path = args.evidence / "b7-client-particle-replay-20261202.json"
    targets_path = args.evidence / "b7-target-original-replay-20261202.json"
    original = json.loads(particles_path.read_text("utf8"))
    targets = json.loads(targets_path.read_text("utf8"))
    assert original["clientSha256"] == "f4145136edbd229c219ea793bb3a6dcacea0b406ccc1e610138abbb8063bcbfd"
    assert targets["sampleSha256"] == "39f962f34816411e615f01e5279d914204f7fd07c5a5112b0b303acafe0308b2"
    assert original["failures"] == targets["failures"] == 0
    payload = "\n".join(row["messageHex"] for row in original["rows"]) + "\n"
    run = subprocess.run([str(args.exe.resolve()), "--b7-original"], input=payload,
                         text=True, capture_output=True, timeout=60)
    assert run.returncode == 0, (run.stdout, run.stderr)
    actual = [json.loads(line) for line in run.stdout.splitlines()]
    assert len(actual) == len(original["rows"]) == 2
    fields = 0
    failures = []
    for case, (left, right) in enumerate(zip(original["rows"], actual)):
        assert len(left["ticks"]) == len(right["ticks"]) == 10
        for tick, (source, host) in enumerate(zip(left["ticks"], right["ticks"])):
            for key in ("now", "size", "alpha", "die"):
                fields += 1
                if bits(source[key]) != bits(host[key]):
                    failures.append(dict(case=case, tick=tick, field=key,
                                         original=source[key], host=host[key]))
            # The original replay asserts frame==0 before each draw; its
            # JSON retains the actual frame in the sprite callback record.
            frames = [x[2] for x in source["draws"] if x[0] == "sprite"]
            fields += 1
            if frames and any(frame != host["frame"] for frame in frames):
                failures.append(dict(case=case, tick=tick, field="frame", original=frames, host=host["frame"]))
            for key, value in (("origin", source["origin"]),
                               ("vertices", [x[1] for x in source["draws"] if x[0] == "vertex"]),
                               ("colors", [x[1:] for x in source["draws"] if x[0] == "color"])):
                found = host[key]
                if key == "colors" and value:
                    assert found[-1] == [1, 1, 1, 1], "explicit host GL white-state restore"
                    found = found[:-1]
                expected_flat, found_flat = flatten(value), flatten(found)
                fields += len(expected_flat)
                if len(expected_flat) != len(found_flat) or any(
                        bits(a) != bits(b) for a, b in zip(expected_flat, found_flat)):
                    failures.append(dict(case=case, tick=tick, field=key,
                                         original=value, host=found))
            modes = [x[1] for x in source["draws"] if x[0] == "mode"]
            fields += len(modes)
            if modes != host["modes"]:
                failures.append(dict(case=case, tick=tick, field="modes", original=modes, host=host["modes"]))
    payload = "\n".join(" ".join(map(str, (
        row["sourceContents"], row["targetWater"], row["takedamageBits"],
        int(row["self"]), bits(row["distance"]), 500, bits(140)))) for row in targets["rows"]) + "\n"
    run = subprocess.run([str(args.exe.resolve()), "--b7-target-original"],
                         input=payload, text=True, capture_output=True, timeout=60)
    assert run.returncode == 0, (run.stdout, run.stderr)
    actual_targets = [list(map(int, line.split())) for line in run.stdout.splitlines()]
    assert len(actual_targets) == len(targets["rows"]) == 384
    for index, (row, found) in enumerate(zip(targets["rows"], actual_targets)):
        expected = [int(row["record"] is not None), row["damageCalls"], row["damageBits"] or 0]
        fields += 3
        if expected != found:
            failures.append(dict(target=index, original=expected, host=found))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    result = dict(success=not failures, comparedFields=fields, failures=failures,
                  particleCases=2, ticks=20, targetCases=384,
                  executableSha256=hashlib.sha256(args.exe.read_bytes()).hexdigest(),
                  evidence={str(path): hashlib.sha256(path.read_bytes()).hexdigest()
                            for path in (particles_path, targets_path)},
                  boundaries=["original engine and Triangle callbacks are fixtures",
                              "host RAII white GL restore checked separately",
                              "no full weapon, complete DLL, game or real GL"])
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", "utf8")
    print(json.dumps(result, ensure_ascii=False))
    return bool(failures)


if __name__ == "__main__":
    raise SystemExit(main())
