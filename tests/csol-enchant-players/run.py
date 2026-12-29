#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the standalone and controlled SDK player tests in an isolated x86 directory."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / "native/csol/server"
TEST = Path(__file__).resolve().parent
FROST = TEST.parent / "csol-player-frost"
SDK = ROOT / "external/ReGameDLL_CS/regamedll/msvc"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True, type=Path)
    parser.add_argument("--environment", required=True, type=Path)
    parser.add_argument("--server-inputs", required=True, type=Path,
                        help="Existing server build link-inputs.json, used only for include paths and defines")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    out = args.output.absolute()
    if (out.exists() or out.resolve() != out or not out.is_relative_to(ROOT / "build") or
            any(p.is_symlink() or getattr(p, "is_junction", lambda: False)() for p in (out, *out.parents))):
        raise ValueError("Use a fresh local build subdirectory")
    compiler = args.compiler.resolve(strict=True)
    command = json.loads(args.server_inputs.read_text(encoding="utf-8-sig"))["compileCommand"]
    # Reuse the host's SDK version, paths and ABI. Keep its PCH, object
    # directory, link outputs and other build options completely isolated.
    sdk_flags = []
    words = iter(command[1:])
    for word in words:
        if word in ("/D", "/I", "-D", "-I"):
            sdk_flags.append(word + next(words))
        elif word.startswith(("/D", "/I", "-D", "-I")):
            sdk_flags.append(word)
    if "/DREGAMEDLL_API" not in sdk_flags or "/DCLIENT_WEAPONS" not in sdk_flags:
        raise ValueError("Current ReGameDLL server flags required")

    units = {
        "sdk": TEST / "sdk.cpp",
        "adapter": SERVER / "ammo_enchant_player.cpp",
        "motion": SERVER / "scenario/core/scenario_player_motion.cpp",
        "engine": TEST.parent / "csol-scenario-entities/engine_stubs.cpp",
        "base": TEST.parent / "csol-scenario-player-scan/player_stubs.cpp",
    }
    files = [*units.values(), Path(__file__).resolve(), TEST / "main.cpp", FROST / "prepare.py",
             FROST / "sdk_fixture.hpp", FROST / "sdk_edges.inc", FROST / "sdk_tests.inc",
             SERVER / "scenario/core/scenario_player_runtime.cpp", SERVER / "scenario/core/scenario_player_runtime.h",
             SERVER / "ammo_enchant.h", SERVER / "ammo_enchant_player.h", SERVER / "ammo_enchant_effects.h",
             SERVER.parent / "scenario/core/equipment.cpp", SERVER.parent / "scenario/core/human_kick.hpp",
             *(SERVER.parent / "scenario/custom" / name for name in (
                 "standalone_stamina.hpp", "standalone_stamina_state.hpp", "standalone_movement.hpp",
                 "phase.hpp", "stamina.hpp", "enchant_kick.hpp"))]
    hashes = {path.relative_to(ROOT).as_posix(): digest(path) for path in files}
    out.mkdir(parents=True)
    env = {**os.environ, **json.loads(args.environment.read_text(encoding="utf-8-sig")),
           "TMP": str(out), "TEMP": str(out)}
    creation = subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, creationflags=creation, text=True)
    receipt = dict(success=False, compiler=digest(compiler), environment=digest(args.environment),
                   serverInputs=digest(args.server_inputs), revision=revision.strip(), inputs=hashes,
                   gameplay=False, deployed=False, steps=[])

    def run(name, argv, cwd=out):
        done = subprocess.run(argv, cwd=cwd, env=env, creationflags=creation, timeout=240,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (out / (name + ".log")).write_bytes(done.stdout)
        receipt["steps"].append(dict(name=name, exit=done.returncode))
        if done.returncode or name.startswith("run"):
            print(done.stdout.decode("utf8", "replace")[-3500:], flush=True)
        done.check_returncode()

    flags = [compiler, "/nologo", "--target=i686-pc-windows-msvc", "/std:c++20", "/EHsc", "/MT",
             "/utf-8", "/clang:-O3", "/clang:-flto=thin", "/arch:AVX2", "/fp:precise",
             "/I" + str(ROOT), "/I" + str(ROOT / "native/csol")]
    link = ["/link", "/machine:X86", "/OPT:REF", "/threads:1", "/opt:lldltojobs=1"]
    generated = out / "frost"
    try:
        run("standalone", [*flags, "-fuse-ld=lld", TEST / "main.cpp", "/Fe" + str(out / "standalone.exe"), *link])
        run("run-standalone", [out / "standalone.exe"])
        run("prepare", [sys.executable, "-B", FROST / "prepare.py", "--source", ROOT, "--output", generated])
        objects = []
        for name, source in units.items():
            obj = out / (name + ".obj")
            run(name, [*flags, *sdk_flags, "/I" + str(generated), "/c", "/Fo" + str(obj), source], cwd=SDK)
            objects.append(obj)
        run("link", [compiler, "/nologo", "--target=i686-pc-windows-msvc", "/MT", "-fuse-ld=lld",
                     *objects, "/Fe" + str(out / "sdk.exe"), *link])
        run("run-sdk", [out / "sdk.exe"])
        receipt["success"] = True
    finally:
        changed = [name for name, before in hashes.items() if digest(ROOT / name) != before]
        receipt["changed"] = changed
        receipt["success"] &= not changed
        (out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf8")
    return 0 if receipt["success"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
