#!/usr/bin/env python3
"""Run the dependency-free ammunition transfer and timing regression."""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--compiler", default=os.getenv("CXX", "clang-cl" if os.name == "nt" else "c++"))
parser.add_argument("--build", type=Path, default=root / "build" / "csol-enchant-weapons")
args = parser.parse_args()
build = args.build.resolve()
if not build.is_relative_to((root / "build").resolve()):
    parser.error("--build must be in the workspace build directory")
build.mkdir(exist_ok=True, parents=True)
compiler = Path(shutil.which(args.compiler) or args.compiler).resolve(strict=True)
cof = root / "native" / "guest" / "cof"
inputs = [Path(__file__).with_name("main.cpp").resolve()]
inputs.extend(cof / (name + ".cpp") for name in (
    "magazine_actions", "magazine_reload", "g43_control", "m16_control",
    "shotgun_control", "shotgun_frame", "famas_reload"))
headers = [p.with_suffix(".hpp") for p in inputs[1:]]
headers.extend((root / "native/csol/scenario/custom/ammo_enchant.hpp",
                root / "native/csol/weapons/balrog_state.hpp", cof / "shotgun_shot.hpp",
                cof / "round_reload.hpp"))
output = build / ("transfer.exe" if os.name == "nt" else "transfer")
flags = (subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS) if os.name == "nt" else 0


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def manifest():
    return {p.relative_to(root).as_posix(): digest(p) for p in inputs + headers}


before = manifest()
if compiler.stem.lower() == "clang-cl":
    command = [compiler, "/nologo", "/EHsc", "/MT", "/std:c++20", "/utf-8",
               "--target=i686-pc-windows-msvc", "/arch:AVX2", "/fp:precise",
               "/clang:-ffp-contract=off", "/clang:-O3", "/clang:-flto=thin",
               "/clang:-fuse-ld=lld", "/Fe:" + str(output), *inputs,
               "/link", "/machine:x86", "/threads:1", "/opt:ref"]
else:
    command = [compiler, "-std=c++20", "-O3", "-ffp-contract=off", "-o", output, *inputs]
subprocess.run(command, check=True, cwd=build, creationflags=flags)
if before != manifest():
    raise SystemExit("test sources changed during compilation")
result = subprocess.run([output], check=True, cwd=build, creationflags=flags,
                        capture_output=True, text=True)
print(result.stdout, end="")
receipt = {"inputs": before, "compiler": digest(compiler), "executable": digest(output),
           "checks": result.stdout.strip()}
(build / "transfer.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf8")
