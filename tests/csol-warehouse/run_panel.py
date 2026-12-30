#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the real inventory panel against controlled input and Surface2 boundaries on Windows."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[2]
ATLAS = "2863b99155e93714e9338dff88f139656f92c4428305dd5d4226b13fe616bbb0"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require(value, message):
    if not value:
        raise ValueError(message)


def revision():
    return subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True,
                                   creationflags=subprocess.CREATE_NO_WINDOW).strip()


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for arg in ("compile-database", "environment", "atlas", "resources", "output"):
        cli.add_argument("--" + arg, type=Path, required=True)
    args = cli.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    for name, path in vars(args).items():
        resolved = path.resolve()
        require(path.absolute() == resolved and resolved.is_relative_to(ROOT), "workspace path required")
        setattr(args, name, resolved)
    out = args.output
    require(out.is_relative_to(ROOT / "build") and not out.exists(), "choose a fresh build directory")
    require(digest(args.atlas) == ATLAS, "unexpected original inventory atlas")
    font = args.resources / "resource/font/df_gb_y9.ttf"
    require(font.is_file() and font.resolve() == font, "missing original client font")
    # The toolchain manifest is partial. Keep SystemRoot and the running OS
    # environment so COM can initialize the same WIC factory used by the game.
    env = os.environ | json.loads(args.environment.read_bytes())
    db = json.loads(args.compile_database.read_bytes())
    entry = next(x for x in db if x["file"].replace("\\", "/").endswith("/client/rooms/lobby_ui.cpp"))
    controls = Path(entry["directory"]).resolve(strict=True) / "csol_damage_vgui.lib"
    require(controls.is_relative_to(ROOT) and controls.is_file(), "missing matched VGUI controls")
    command = shlex.split(entry["command"], posix=False)
    compiler = command[0].replace("\\\\", "\\")
    flags = [x.replace("\\\\", "\\") for x in command[1:-1]
             if x not in ("-c", "--", "-TP") and not x.startswith(("/Fo", "/Fd"))]
    flags.extend(["/I" + str(ROOT),
                  "/I" + str(ROOT / "external/MetaHookSv-20261007/MetaHook/thirdparty/sdl2-compat-fork/include")])
    flags = [x.replace("-DCSOL_RESOURCE_REFRESH=0", "-DCSOL_RESOURCE_REFRESH=1") for x in flags]
    sdk = next(Path(part) / "rc.exe" for key, value in env.items() if key.lower() == "path"
               for part in value.split(";") if (Path(part) / "rc.exe").is_file())
    client = ROOT / "native/csol/client"
    sources = [Path(__file__).resolve().with_name("panel.cpp"), client.parent / "buy_menu.cpp",
               client.parent / "image_codec.cpp", client.parent / "scenario/core/map_vote.cpp",
               client.parent / "scenario/core/map_vote_presentation.cpp"]
    inputs = [*sources, Path(__file__).resolve(), args.atlas, controls, font, args.compile_database,
              args.environment, ROOT / "tests/csol-buy-menu/direct.cpp", ROOT / "tests/csol-warehouse/direct.hpp",
              client / "buy_menu.cpp", client / "rooms/paint.hpp", client / "rooms/scene.cpp",
              client / "rooms/layout.hpp", client / "rooms/lobby_media.hpp",
              client / "rooms/scene.hpp", client / "rooms/warehouse_panel.hpp",
              client / "rooms/warehouse_layout.hpp", *sorted(client.glob("warehouse_*.hpp"))]

    def fingerprints():
        return {path.relative_to(ROOT).as_posix(): digest(path) for path in inputs}

    receipt = {"revision": revision(), "before": fingerprints(), "steps": {}, "passed": False,
               "boundaries": "Recorded Surface2 draw commands, preview calls and WAV requests. No live gameplay."}
    out.mkdir(parents=True)
    env.update(TEMP=str(out), TMP=str(out))

    def run(label, argv):
        proc = subprocess.run(argv, cwd=out, env=env, capture_output=True, timeout=180,
                              creationflags=subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS)
        log = proc.stdout + proc.stderr
        (out / (label + ".log")).write_bytes(log)
        receipt["steps"][label] = proc.returncode
        if label == "test" or proc.returncode:
            print(log.decode("utf-8", "replace")[-3000:])
        proc.check_returncode()

    try:
        (out / "inventory.rc").write_text(f'2301 RCDATA "{args.atlas.as_posix()}"\n', encoding="utf-8")
        run("resource", [sdk, "/nologo", "/c65001", "/fo", "inventory.res", "inventory.rc"])
        objects = []
        for i, source in enumerate(sources):
            obj = f"unit{i}.obj"
            objects.append(obj)
            run(f"compile-{i}", [compiler, *flags, "/c", source, "/Fo" + obj])
        run("link", [compiler, "/nologo", "--target=i686-pc-windows-msvc", "-fuse-ld=lld", "/MT",
                     *objects, controls, "inventory.res", "/Fepanel.exe", "/link", "/machine:x86",
                     "/OPT:REF", "/OPT:ICF", "user32.lib", "gdi32.lib", "imm32.lib", "winmm.lib",
                     "advapi32.lib", "ole32.lib", "windowscodecs.lib", "cabinet.lib"])
        run("test", [out / "panel.exe", font])
        receipt["after"] = fingerprints()
        require(revision() == receipt["revision"] and receipt["before"] == receipt["after"],
                "panel inputs changed during the run")
        receipt["passed"] = True
    finally:
        (out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
