#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the three x86 enchant combat regressions with the server's SDK and toolchain."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

TEST = Path(__file__).resolve().parent
ROOT = TEST.parents[1]
SERVER = ROOT / "native/csol/server"
SDK = ROOT / "external/ReGameDLL_CS/regamedll/msvc"
DAMAGE = SERVER.parent / "scenario/monsters/monster_damage.cpp"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def sdk_flags(command):
    # Reuse only defines and include paths. Never reuse a PCH or write
    # production objects when compiling an independent regression executable.
    flags = []
    words = iter(command[1:])
    for word in words:
        if word in ("/I", "/D", "-I", "-D"):
            flags.append(word + next(words))
        elif word.startswith(("/I", "/D", "-I", "-D")):
            flags.append(word)
    if "/DREGAMEDLL_API" not in flags or "/DCLIENT_WEAPONS" not in flags:
        raise ValueError("Expected the ReGameDLL server compile command")
    return flags


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("compiler", "environment", "server-inputs", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    out = args.output.absolute()
    if (out.exists() or out.resolve() != out or not out.is_relative_to(ROOT / "build") or
            any(p.is_symlink() or getattr(p, "is_junction", lambda: False)() for p in (out, *out.parents))):
        parser.error("--output must name a fresh local directory under build")
    compiler = args.compiler.resolve(strict=True)
    linker = compiler.with_name("lld-link.exe").resolve(strict=True)
    command = json.loads(args.server_inputs.read_text(encoding="utf-8-sig"))["compileCommand"]
    flags = sdk_flags(command)
    env = {**os.environ, **json.loads(args.environment.read_text(encoding="utf-8-sig")),
           "TMP": str(out), "TEMP": str(out)}
    creation = subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS
    cases = ("host", "motion", "pipeline")
    sources = [TEST / (name + ".cpp") for name in cases] + [DAMAGE]
    files = [*sources, Path(__file__).resolve(), DAMAGE.with_suffix(".hpp"),
             SERVER / "scenario/monsters/scenario_monster_speed.h",
             *(SERVER / name for name in ("ammo_enchant.h", "ammo_enchant_combat.h",
               "ammo_enchant_effects.h", "ammo_enchant_effects_config.hpp",
               "ammo_enchant_effects_runtime.hpp", "ammo_enchant_effects_direct.inl"))]

    def inputs():
        return {path.relative_to(ROOT).as_posix(): digest(path) for path in files}

    def run(cmd, cwd):
        return subprocess.run(cmd, check=True, cwd=cwd, env=env, creationflags=creation,
                              stdout=subprocess.PIPE, text=True, timeout=300).stdout.strip()

    out.mkdir(parents=True)
    receipt = {"revision": run(["git", "rev-parse", "HEAD"], ROOT), "compiler": digest(compiler),
               "linker": digest(linker), "inputs": inputs(), "results": [], "liveGame": False}
    for source in sources:
        run([compiler, "/c", "/nologo", "/Y-", "/EHsc", "/MT", "/std:c++20", "/utf-8",
             "--target=i686-pc-windows-msvc", "/arch:AVX2", "/fp:precise", "/clang:-ffp-contract=off",
             "/clang:-O3", "/clang:-flto=thin", *flags, "/I" + str(ROOT),
             "/Fo" + str(out / (source.stem + ".obj")), "/Fd" + str(out / (source.stem + ".pdb")),
             source], SDK)
    for case in cases:
        objects = [case + ".obj"] + ([] if case == "motion" else ["monster_damage.obj"])
        binary = out / (case + ".exe")
        run([linker, "/machine:x86", "/threads:1", "/opt:ref", "/subsystem:console",
             "/out:" + str(binary), *objects, "kernel32.lib", "user32.lib"], out)
        result = run([binary], out)
        print(result)
        receipt["results"].append({"name": case, "result": result, "sha256": digest(binary)})
    if receipt["inputs"] != inputs():
        raise RuntimeError("Inputs changed during the test run")
    (out / "exercise.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
