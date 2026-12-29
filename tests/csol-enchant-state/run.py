#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the header-only state, protocol and spectator tests with Windows x86 clang-cl."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SOURCE = Path(__file__).resolve().with_name("main.cpp")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True, type=Path)
    parser.add_argument("--environment", type=Path, help="Optional JSON environment from the x86 build")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    out = args.output.absolute()
    if (out.exists() or out.resolve() != out or not out.is_relative_to(ROOT / "build") or
            any(p.is_symlink() or getattr(p, "is_junction", lambda: False)() for p in (out, *out.parents))):
        raise ValueError("Use a new non-redirected directory below build/")
    env = os.environ.copy()
    if args.environment:
        env.update(json.loads(args.environment.read_text("utf-8-sig")))
    env["TEMP"] = env["TMP"] = str(out)
    flags = subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS
    inputs = [Path(__file__).resolve(), SOURCE, *(ROOT / "native" / x for x in (
        "include/goldcraft/csol_enchant_state.hpp", "csol/server/custom/enchant_menu.h",
        "csol/server/ammo_enchant_state.hpp", "csol/scenario/custom/ammo_enchant.hpp",
        "csol/client/scenario/core/ammo_enchant.hpp", "csol/client/scenario/core/enchant_cache.hpp",
        "csol/server/custom/ammo_enchant_config.hpp", "csol/server/ammo_enchant_effects_config.hpp",
        "csol/weapons/weapon_slots.hpp"))]
    before = {p.relative_to(ROOT).as_posix(): digest(p) for p in inputs}
    compiler = args.compiler.resolve()
    report = dict(success=False, compiler=digest(compiler), inputsBefore=before, steps=[],
                  revision=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT,
                                                   creationflags=flags, text=True).strip())
    out.mkdir(parents=True)
    exe = out / "enchant-state.exe"
    compile_cmd = [compiler, "/nologo", "--target=i686-pc-windows-msvc", "/std:c++20", "/utf-8",
                   "/EHsc", "/MT", "/clang:-O3", "/clang:-flto=thin", "/arch:AVX2", "/fp:precise",
                   "/clang:-fuse-ld=lld", SOURCE, "/Fe" + str(exe), "/Fo" + str(out / "main.obj"),
                   "/link", "/SUBSYSTEM:CONSOLE", "/threads:2", "/opt:lldltojobs=2"]
    for label, command in (("compile", compile_cmd), ("run", [exe])):
        proc = subprocess.run(command, cwd=out, env=env, creationflags=flags,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
        (out / (label + ".log")).write_bytes(proc.stdout)
        report["steps"].append(dict(name=label, exit=proc.returncode))
        report["changedInputs"] = [p for p, sha in before.items() if digest(ROOT / p) != sha]
        report["success"] = label == "run" and not proc.returncode and not report["changedInputs"]
        (out / "receipt.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
        print(label, proc.returncode, proc.stdout.decode("utf8", errors="replace"), flush=True)
        proc.check_returncode()
        if report["changedInputs"]:
            raise RuntimeError("Inputs changed, rerun in a fresh output directory")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
