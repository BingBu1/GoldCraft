#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the reconnect regression against the wave and shock objects in a linked client."""
import argparse
import importlib.util
import json
import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client-build", type=Path, required=True)
    parser.add_argument("--environment", type=Path, required=True)
    parser.add_argument("--link-response", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    build = args.client_build.resolve(strict=True)
    output = args.output.resolve()
    if not output.is_relative_to(ROOT / "build"):
        parser.error("Select a test output inside build")
    output.mkdir(parents=True, exist_ok=True)
    spec = importlib.util.spec_from_file_location("client_build", ROOT / "tools/Build-CSOLCrcBaseline.py")
    helper = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(helper)
    env = dict(os.environ)
    env.update(json.loads(args.environment.read_text("utf-8-sig")))
    entries = helper.read(build / "compile_commands.json")
    entry = next(e for e in entries if Path(e["file"]).name == "overlay_layers.cpp")
    compiler, *flags = entry.get("arguments") or helper.split_windows(entry["command"])
    flags = [a for a in flags if a not in ("-c", "/c", "--") and
             not a.lower().startswith(("/fo", "/fd")) and a != entry["file"] and
             Path(a).name != "overlay_layers.cpp"]
    obj = output / "client.obj"
    exe = output / "regression.exe"
    rsp = args.link_response.read_text("utf-8-sig")
    linked = helper.split_windows("link " + " ".join(rsp.splitlines()))[1:]
    objects = []
    for name in ("siren_wave.cpp.obj", "siren_shock.cpp.obj"):
        matches = [Path(a) for a in linked if Path(a).name == name]
        if len(matches) != 1:
            parser.error(f"Expected one linked {name}")
        objects.append((build / matches[0]).resolve(strict=True))
    subprocess.run([compiler, *flags, "/c", "/Fo" + str(obj), "/Fd" + str(output / "fixture.pdb"),
                    "--", Path(__file__).with_name("client.cpp")], cwd=build, env=env, check=True)
    subprocess.run([compiler, "--target=i686-pc-windows-msvc", "-fuse-ld=lld", "/MT", *objects,
                    obj, "/Fe" + str(exe), "/link", "/OPT:REF", "/threads:1"], cwd=output, env=env, check=True)
    return subprocess.run([exe], cwd=output, env=env).returncode


if __name__ == "__main__":
    raise SystemExit(main())
