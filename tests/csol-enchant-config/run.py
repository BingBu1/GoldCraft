#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build and run the real x86 configuration parser and shared Windows writer."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / "native/csol/server"
CUSTOM = SERVER / "custom"
RAPID = ROOT / "external/MetaHookSv-20261007/MetaHook/thirdparty/rapidjson/include"


def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--environment", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    args = parser.parse_args()
    out = args.output.absolute()
    if (out.exists() or out.resolve() != out or not out.is_relative_to(ROOT / "build") or
            any(p.is_symlink() or getattr(p, "is_junction", lambda: False)() for p in (out, *out.parents))):
        raise ValueError("Use a fresh local build subdirectory without redirects")
    out.mkdir(parents=True)
    env = dict(os.environ)
    env.update(json.loads(args.environment.read_text("utf-8-sig")))
    env["TMP"] = env["TEMP"] = str(out)
    compiler = args.compiler.resolve()
    units = [CUSTOM / "settings_store.cpp", CUSTOM / "ammo_enchant_config.cpp",
             ROOT / "native/csol/scenario/custom/settings.cpp", Path(__file__).with_name("main.cpp")]
    example = SERVER / "config" / "ammo_enchant.json"
    inputs = [*units, example, Path(__file__).resolve(), CUSTOM / "settings_store.hpp", CUSTOM / "settings_writer.hpp",
              CUSTOM / "ammo_enchant_config.hpp", SERVER / "ammo_enchant_effects_config.hpp",
              ROOT / "native/csol/scenario/custom/ammo_enchant.hpp",
              ROOT / "native/csol/scenario/custom/settings.hpp", ROOT / "native/csol/weapons/weapon_slots.hpp",
              ROOT / "native/guest/cof/light_equipment.hpp", ROOT / "native/guest/cof/catalog.hpp",
              ROOT / "native/guest/cof/arsenal.hpp", *sorted(RAPID.rglob("*.h"))]
    hashes = {str(path.relative_to(ROOT)): digest(path) for path in inputs}
    flags = subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS
    receipt = dict(success=False, compiler=digest(compiler), inputsBefore=hashes, steps=[],
                   revision=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT,
                                                    creationflags=flags, text=True).strip())

    def save():
        (out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")

    def run(label, cmd):
        start = time.perf_counter()
        done = subprocess.run(cmd, cwd=out, env=env, creationflags=flags, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=300)
        (out / (label + ".log")).write_bytes(done.stdout)
        receipt["steps"].append(dict(name=label, exit=done.returncode, seconds=time.perf_counter() - start))
        save()
        print(label, done.returncode, flush=True)
        if label == "run" or done.returncode:
            print(done.stdout.decode("utf8", errors="replace")[-4800:], flush=True)
        done.check_returncode()

    executable = out / "enchant-config.exe"
    run("compile", [compiler, "/nologo", "--target=i686-pc-windows-msvc", "/std:c++20", "/EHsc", "/MT",
                    "/utf-8", "/clang:-O3", "/clang:-flto=thin", "/arch:AVX2", "/fp:precise",
                    "/clang:-fuse-ld=lld", "/I" + str(RAPID), *units, "/Fe" + str(executable),
                    "/Fo" + str(out) + "/", "/link", "/SUBSYSTEM:CONSOLE", "/threads:2", "/opt:lldltojobs=2"])
    run("run", [executable, out / "data"])
    receipt["changedInputs"] = [name for name, value in hashes.items() if digest(ROOT / name) != value]
    template = out / "data" / "first" / "addons/goldcraft/config/ammo_enchant.json.bak2"
    receipt["template"] = digest(template)
    receipt["matchesExample"] = template.read_text("utf8") == example.read_text("utf8")
    receipt["success"] = receipt["matchesExample"] and not receipt["changedInputs"]
    if not receipt["matchesExample"]:
        print("Update native/csol/server/config/ammo_enchant.json to match the generated defaults")
    save()
    return 0 if receipt["success"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
