#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run x86 effect schema and deterministic combat checks without a game process."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import time


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SERVER = ROOT / "native/csol/server"
MONSTERS = SERVER.parent / "scenario/monsters"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inputs():
    files = [Path(__file__).resolve(), HERE / "schema.cpp", HERE / "matrix.cpp",
             MONSTERS / "wave_capacity.hpp", MONSTERS / "monster_damage.cpp",
             MONSTERS / "monster_damage.hpp", SERVER / "ammo_enchant.h",
             SERVER / "ammo_enchant_combat.h"]
    files.extend(SERVER / ("ammo_enchant_effects" + suffix) for suffix in (
        ".h", "_world.h", "_runtime.hpp", "_config.hpp", "_direct.inl", "_procs.inl",
        "_dispatch.inl", "_zones.inl"))
    return {path.relative_to(ROOT).as_posix(): digest(path) for path in files}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True, type=Path)
    parser.add_argument("--environment", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--waves", type=Path, help="Additional map, HP, armor samples from the resource resolver")
    args = parser.parse_args()
    out = args.output.absolute()
    if (out.exists() or out.resolve() != out or not out.is_relative_to(ROOT / "build") or
            any(path.is_symlink() or getattr(path, "is_junction", lambda: False)()
                for path in (out, *out.parents))):
        raise ValueError("Use a new local directory below build/ without redirects")
    env = os.environ.copy()
    if args.environment:
        env.update(json.loads(args.environment.read_text("utf-8-sig")))
    env["TEMP"] = env["TMP"] = str(out)
    flags = subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS
    compiler = args.compiler.resolve()
    options = ["/nologo", "--target=i686-pc-windows-msvc", "/std:c++20", "/utf-8", "/MT",
               "/EHsc", "/clang:-O3", "/clang:-flto=thin", "/arch:AVX2", "/fp:precise",
               "/clang:-fuse-ld=lld", "/I" + str(ROOT)]
    report = dict(success=False, compiler=digest(compiler), before=inputs(), steps=[],
                  revision=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT,
                                                   creationflags=flags, text=True).strip())
    waves = args.waves.resolve(strict=True) if args.waves else None
    if waves:
        report["waves"] = digest(waves)
    out.mkdir(parents=True)

    def save():
        (out / "receipt.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    def run(name, args):
        start = time.perf_counter()
        process = subprocess.run(args, cwd=out, env=env, creationflags=flags, timeout=300,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log = out / (name + ".log")
        log.write_bytes(process.stdout)
        report["steps"].append(dict(name=name, exit=process.returncode, digest=digest(log),
                                    seconds=time.perf_counter() - start))
        print(name, process.returncode, process.stdout.decode("utf8", errors="replace")[-3000:], flush=True)
        save()
        process.check_returncode()

    for unit in ("schema", "matrix"):
        exe = out / (unit + ".exe")
        sources = [HERE / (unit + ".cpp")]
        if unit == "matrix":
            sources.append(MONSTERS / "monster_damage.cpp")
        run(unit + "-compile", [compiler, *options, *sources,
                                "/Fe" + str(exe), "/Fo" + str(out) + os.sep,
                                "/link", "/SUBSYSTEM:CONSOLE", "/threads:2", "/opt:lldltojobs=2"])
        run(unit + "-result", [exe, waves] if waves and unit == "matrix" else [exe])
    report["after"] = inputs()
    report["success"] = report["before"] == report["after"] and (not waves or report["waves"] == digest(waves))
    save()
    return 0 if report["success"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
