#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the optional 692 bundle from the operator's local original materials."""
import argparse
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import re
import struct
import subprocess

from csol_material_stage import prepare_materials, resource_name

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "native/csol/weapons/soulreaperex_resources.hpp"


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / ("Prepare-CSOL" + name + ".py"))
    item = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(item)
    return item


def images(read, payload):
    hud = module("Hud")
    records = read("sprites/weapon_soulreaperex.txt").decode("ascii").splitlines()
    actual = [line.split() for line in records if line.strip()]
    rows = (("weapon", 260, 0, 90, 170, 45), ("weapon_s", 260, 0, 135, 170, 45),
            ("ammo", 260, 1, 231, 24, 24), ("ammo2", 224, 49, 231, 24, 24),
            ("kill", 260, 172, 16, 48, 16))
    lines = ["5"]
    if len(actual) != 6 or actual[0] != ["5"]:
        raise ValueError("Unexpected 692 sprite list")
    for idx, (name, number, x, y, w, h) in enumerate(rows, 1):
        atlas = "640hud" + str(number)
        if actual[idx] != [name, "640", atlas, *map(str, (x, y, w, h))]:
            raise ValueError("Unexpected original sprite rectangle " + name)
        lines.append(f"{name} 640 csol/{atlas} {x} {y} {w} {h}")
        raw = read("sprites/" + atlas + ".spr")
        payload["sprites/csol/" + atlas + ".spr"] = raw
        aw, ah, rgba, _ = hud.decode_sprite(raw)
        if x + w > aw or y + h > ah:
            raise ValueError("HUD rectangle overflow")
        if name != "kill":
            pixels = b"".join(rgba[((y + i)*aw + x)*4:((y + i)*aw + x + w)*4] for i in range(h))
            hud.validate_weapon_pixels(pixels, "soulreaperex/" + name)
            payload["resource/csol/hud/soul1/" + name + ".tga"] = hud.tga(w, h, pixels)
    payload["sprites/csol/weapon_soulreaperex_v1.txt"] = ("\n".join(lines) + "\n").encode("ascii")


def overlays(source, ffmpeg, read, payload, header):
    from PIL import Image
    table = re.findall(r'\{"(sprites/csol/soul_\w+\.spr)", (\d+)\}', header)
    if [int(x[1]) for x in table] != [15, 12, 12, 20]:
        raise ValueError("Review 25 fps overlay contracts")
    width, height = 1024, 768
    stride = width * height * 4
    for mode, indices in (("Bmode", (0,)), ("avoid", (1, 2)), ("loop", (3,))):
        path = "sprites/soulreaperex_" + mode + ".webm"
        read(path)
        count = sum(int(table[i][1]) for i in indices)
        result = subprocess.run([str(ffmpeg), "-nostdin", "-v", "error", "-c:v", "libvpx", "-i",
                                 str(source / path), "-map", "0:v:0", "-frames:v", str(count + 1),
                                 "-pix_fmt", "rgba", "-f", "rawvideo", "-"], check=True, capture_output=True,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if len(result.stdout) != stride * count or min(result.stdout[3:stride:4]) == 255:
            raise ValueError("Missing alpha or unexpected frame count " + path)
        offset = 0
        for i in indices:
            target, n = table[i]
            # Full-size BC3 blocks. One 24-frame stream would overflow
            # ReHLDS's 24-bit sign-on file length, so avoid has two pages.
            data = io.BytesIO()
            data.write(struct.pack("<4siiifiiifi", b"IDSP", 3, 2, 1, 640., width, height, int(n), 0., 0))
            for _ in range(int(n)):
                frame = Image.frombytes("RGBA", (width, height), result.stdout[offset:offset + stride])
                offset += stride
                encoded = io.BytesIO()
                frame.save(encoded, format="DDS", pixel_format="DXT5")
                dds = encoded.getvalue()
                if len(dds) != width * height + 128 or dds[84:88] != b"DXT5":
                    raise ValueError("DXT5 encoder unavailable")
                data.write(dds)
            payload[target] = data.getvalue()


def stage(source, collector, ffmpeg, output):
    arm = module("ScenarioArms")
    source, collector, output = map(arm.canonical, (source, collector, output))
    if not source.is_dir() or not collector.is_file() or output.exists() or not output.is_relative_to(ROOT / "build"):
        raise ValueError("A fresh build output and local source and collector are required")
    inputs = {}

    def read(name):
        resource_name(name, 128)
        # The fallback 260 atlas contains a flat placeholder in its ammo cell.
        file = (module("Hud").common_resource(source, name) if name.startswith("sprites/640hud")
                else arm.canonical(source / name))
        if not file.is_relative_to(source.parent if name.startswith("sprites/640hud") else source) or not file.is_file():
            raise FileNotFoundError(name)
        b = file.read_bytes()
        digest = hashlib.sha256(b).hexdigest()
        if inputs.setdefault(name, digest) != digest:
            raise ValueError("Resource changed during export " + name)
        return b

    header = HEADER.read_text("utf8")
    resources = set(re.findall(r'"((?:models|sprites|resource|weapons)/[^"\n]+)"', header))
    models = sorted(p for p in resources if p.endswith(".mdl"))
    for name in models:
        data = read(name)
        if data[:8] != b"IDST\x0a\0\0\0" or struct.unpack_from("<I", data, 72)[0] != len(data):
            raise ValueError("Unexpected studio model " + name)
    entries = arm.collect(collector, source, models, "--relocatable-json")
    payload, conversions = prepare_materials(entries, read)
    images(read, payload)
    overlays(source, ffmpeg, read, payload, header)
    for name in resources:
        if name.startswith("weapons/"):
            name = "sound/" + name
        if name not in payload:
            payload[name] = read(name)
    for path, data in sorted(payload.items()):
        resource_name(path)
        if not 0 < len(data) < 1 << 24:
            raise ValueError("Invalid resource length " + path)
        file = output / path
        file.parent.mkdir(parents=True, exist_ok=True)
        with file.open("xb") as stream:
            stream.write(data)
    closure = arm.collect(collector, output, models, "--json")
    if {row["path"] for row in closure} - payload.keys():
        raise ValueError("Incomplete model closure")
    rows = []
    for name, b in sorted(payload.items()):
        if (output / name).read_bytes() != b:
            raise ValueError("Readback failed " + name)
        rows.append(dict(path=name, bytes=len(b), sha256=arm.sha(b)))
    return dict(weapon=692, inputs=inputs, conversions=conversions, dependencies=len(closure), files=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("source", "collector", "ffmpeg", "output"):
        parser.add_argument("--" + arg, type=Path, required=True)
    args = parser.parse_args()
    out = args.output.absolute()
    report = stage(args.source.absolute(), args.collector.absolute(), args.ffmpeg.absolute(), out)
    with out.with_name(out.name + ".manifest.json").open("x", encoding="utf8") as f:
        json.dump(report, f, ensure_ascii=False, indent=2)
    print(len(report["files"]), "files,", report["dependencies"], "model dependencies")
