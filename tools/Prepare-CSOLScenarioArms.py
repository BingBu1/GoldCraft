#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage the three scenario primaries and the shared road box from the owner's local common tree."""

import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import stat
import struct
import subprocess

from csol_material_stage import prepare_materials, resource_name

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "native/csol/weapons/scenario_arms_models.inc"
SVD_PLAYER = "models/p_svdex.mdl"
ALIAS = "#256257svdex_p.bmp"
TEXTURE_DIGEST = "2142c338f3231cc1712a57a4a6d61aa010a38a2f9aa0778c678091d2ab48aee7"
SPAWN_SOUND = "sound/zombi/zombi_box.wav"
SPAWN_DIGEST = "e01460d170d78590dc072898210aec98c0db718240b98be8b78adfaede0bf906"
EVENTS = ("ak47l", "mp7a1d_left", "mp7a1d_right", "svdex", "svdex2")
SOUNDS = ("ak_long-1", "Dmp7-1", "svdex-1", "svdex-launcher", "svdex_Exp", "debris1", "debris2", "debris3")
SPRITES = ("smoke", "muzzleflash12", "fexplo", "eexplo", "zbt_supplybox", "scope_vip_grenade")
HUD = {
    "ak47l": (("weapon", "640hud32", 0, 0, 170, 45), ("weapon_s", "640hud32", 0, 45, 170, 45),
              ("ammo", "640hud7", 72, 72, 24, 24)),
    "mp7a1d": (("weapon", "640hud21", 0, 0, 170, 45), ("weapon_s", "640hud21", 0, 45, 170, 45),
               ("ammo", "640hud7", 230, 72, 24, 24)),
    "svdex": (("weapon", "640hud36", 0, 180, 170, 45), ("weapon_s", "640hud41", 0, 180, 170, 45),
              ("ammo", "640hud7", 72, 72, 24, 24), ("ammo2", "640hud7", 192, 124, 24, 24),
              ("autoaim", "scope_vip_grenade", 0, 0, 256, 256)),
}


ATLAS_DIGESTS = {
    "640hud7": "1d60497c8d534cdfb92f446a4720a045664ec9dd53abca7ba7ae02b0035eea58",
    "640hud21": "efa395bccb331e14f6ea116b2d610714cb7120d3817af4a056f2a4afde310a20",
    "640hud32": "387a6853656d30fb6e2b576dc5a808093cc5e6098cd52e8c3571c6d41b4020fe",
    "640hud36": "935cffb62ab5168d52349b7d977b313d2b612ebcf15e0ea56a8071f5dcdf506d",
    "640hud41": "7c034a65af64c46bf63b4619894d7c8b59c04e50f2d9fbaa92bdbd3ca86471fb",
}


def modern_cards(payloads):
    spec = importlib.util.spec_from_file_location("hud", ROOT / "tools/Prepare-CSOLHud.py")
    hud = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(hud)
    decoded = {}
    cards = {}
    for gun, rows in HUD.items():
        files = {"weapon": gun, "weapon_s": gun + "_s",
                 "ammo": "mp7" if gun == "mp7a1d" else "rifle", "ammo2": "grenade"}
        for kind, name, x, y, w, h in rows:
            if kind == "autoaim":
                continue
            if name not in decoded:
                raw = payloads["sprites/" + atlas(name) + ".spr"]
                if sha(raw) != ATLAS_DIGESTS[name]:
                    raise ValueError("Unreviewed weapon sprite " + name)
                decoded[name] = hud.decode_sprite(raw)
            aw, ah, rgba, _ = decoded[name]
            if x + w > aw or y + h > ah:
                raise ValueError("Weapon rectangle overflow")
            pixels = b"".join(rgba[((y+i)*aw+x)*4:((y+i)*aw+x+w)*4] for i in range(h))
            hud.validate_weapon_pixels(pixels, gun + "/" + kind)
            image = hud.tga(w, h, pixels)
            path = "resource/csol/hud/arms1/" + files[kind] + ".tga"
            if cards.setdefault(path, image) != image:
                raise ValueError("Inconsistent shared ammunition art")
    header = MANIFEST.with_name("scenario_arms_hud.hpp").read_text("utf8")
    if set(cards) != set(re.findall(r'"(resource/csol/hud/arms1/[a-z0-9_]+\.tga)"', header)) or len(cards) != 9:
        raise ValueError("Weapon HUD package and consumers disagree")
    payloads.update(cards)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verified_models():
    rows = re.findall(r'\{"(models/[\w.]+)", (\d+), "([0-9a-f]{64})"\},', MANIFEST.read_text("ascii"))
    models = {name: (int(version), digest) for name, version, digest in rows}
    if len(models) != len(rows) or len(rows) != 13 or SVD_PLAYER not in models:
        raise ValueError("Invalid scenario Studio manifest")
    return models


def canonical(path):
    for part in (path, *path.parents):
        if part.is_symlink() or (part.exists() and getattr(part.lstat(), "st_file_attributes", 0)
                                 & stat.FILE_ATTRIBUTE_REPARSE_POINT):
            raise ValueError("Resource link: " + str(part))
    if path.resolve() != path or ".." in path.parts:
        raise ValueError("Noncanonical resource path")
    return path


def collect(executable, root, models, option):
    result = subprocess.run([str(executable), str(root), option, *models], capture_output=True,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.returncode:
        raise ValueError(result.stderr.decode("utf8", "replace"))
    items = json.loads(result.stdout)
    actual = [r["path"] for r in items if r["path"].lower().endswith(".mdl")]
    if sorted(actual) != sorted(models):
        raise ValueError("Model dependency set changed")
    return items


def player_texture(data):
    # The original CP949 slot cannot be a v4 download name. The existing
    # bindTex consumer overrides only texture zero, leaving the Studio bytes intact.
    count, offset = struct.unpack_from("<ii", data, 180)
    if count != 1 or offset < 244 or offset + 80 > len(data):
        raise ValueError("Unexpected SVD EX texture table")
    name = data[offset:offset+64].split(b"\0", 1)[0]
    if name != bytes.fromhex("233235363235376a756e655f43534f5fc0afc5ba5f702e424d50"):
        raise ValueError("Unexpected SVD EX player texture")
    return "models/texture/" + name.decode("cp949").lower()


def atlas(name):
    if name == "scope_vip_grenade":
        return name
    return "csol/" + ("640hud7_v2" if name == "640hud7" else name)


def hud_list(raw, gun, read, payloads):
    lines = [line.split() for line in raw.decode("ascii").splitlines() if line.strip()]
    expected = HUD[gun]
    if not lines or lines[0] != [str(len(expected))] or len(lines) != len(expected) + 1:
        raise ValueError("HUD length changed: " + gun)
    output = [str(len(expected))]
    for line, (item, name, x, y, width, height) in zip(lines[1:], expected):
        coords = list(map(str, (x, y, width, height)))
        if line != [item, "640", name, *coords]:
            raise ValueError("HUD record changed: " + gun)
        sprite = read("sprites/" + name + ".spr")
        if sprite[:4] != b"IDSP" or len(sprite) < 40:
            raise ValueError("Invalid sprite: " + name)
        sw, sh = struct.unpack_from("<ii", sprite, 20)
        if sw < x + width or sh < y + height:
            raise ValueError("HUD rectangle outside atlas: " + name)
        payloads["sprites/" + atlas(name) + ".spr"] = sprite
        output.append(" ".join((item, "640", atlas(name), *coords)))
    return ("\n".join(output) + "\n").encode("ascii")


def stage(source, collector, output):
    source, collector, output = map(canonical, (source, collector, output))
    if not source.is_dir() or not collector.is_file() or output.exists() or not output.is_relative_to(ROOT / "build"):
        raise ValueError("Use an existing common directory and collector, and a fresh build output")
    inputs = {}

    def read(name):
        if name != "models/texture/#256257june_cso_유탄_p.bmp":
            resource_name(name, 128)
        path = canonical(source / name)
        if not path.is_file() or not path.is_relative_to(source):
            raise FileNotFoundError(name)
        data = path.read_bytes()
        identity = dict(bytes=len(data), sha256=sha(data))
        if inputs.setdefault(name, identity) != identity:
            raise ValueError("Input changed: " + name)
        return data

    models = verified_models()
    for name, (version, digest) in models.items():
        data = read(name)
        if (sha(data) != digest or data[:4] != b"IDST" or struct.unpack_from("<i", data, 4)[0] != version
                or struct.unpack_from("<i", data, 72)[0] != len(data)):
            raise ValueError("Unverified Studio model: " + name)
    source_texture = player_texture(read(SVD_PLAYER))
    if sha(read(source_texture)) != TEXTURE_DIGEST:
        raise ValueError("SVD EX texture mismatch")
    if any((source / ("models/p_svdex" + suffix)).exists() for suffix in (".json", ".mat.json", "_mat.json")):
        raise ValueError("Review existing SVD EX sidecar before binding")
    entries = collect(collector, source, [name for name in models if name != SVD_PLAYER], "--relocatable-json")
    texture = "models/texture/" + ALIAS
    entries.extend([
        dict(path=SVD_PLAYER, source=SVD_PLAYER),
        dict(path=texture, source=source_texture),
        dict(path="models/p_svdex.json", content=json.dumps(
            {"bindTex": [{"texIndex": 0, "texName": ALIAS}]}, separators=(",", ":"))),
    ])
    payloads, conversions = prepare_materials(entries, read)
    if payloads[texture] != read(source_texture):
        raise ValueError("Texture alias content changed")
    cue = read(SPAWN_SOUND)
    if sha(cue) != SPAWN_DIGEST:
        raise ValueError("Unverified supply spawn sound")
    payloads[SPAWN_SOUND] = cue
    for group, names, suffix in (("events/", EVENTS, ".sc"), ("sound/weapons/", SOUNDS, ".wav"),
                                 ("sprites/", SPRITES, ".spr")):
        for name in names:
            key = group + name + suffix
            payloads[key] = read(key)
    for gun in HUD:
        payloads[f"sprites/csol/weapon_{gun}_v1.txt"] = hud_list(
            read(f"sprites/weapon_{gun}.txt"), gun, read, payloads)
    modern_cards(payloads)
    for name, data in payloads.items():
        resource_name(name)
        if not data or (name.endswith(".wav") and (data[:4] != b"RIFF" or data[8:12] != b"WAVE")):
            raise ValueError("Invalid download: " + name)
    if len(set(name.lower() for name in payloads)) != len(payloads):
        raise ValueError("Case-insensitive resource collision")
    output.mkdir(parents=True)
    for name, data in sorted(payloads.items()):
        file = output / name
        file.parent.mkdir(parents=True, exist_ok=True)
        with file.open("xb") as stream:
            stream.write(data)
    closure = collect(collector, output, list(models), "--json")
    missing = {row["path"] for row in closure} - set(payloads)
    if missing or texture not in {row["path"] for row in closure}:
        raise ValueError("Unresolved prepared model dependencies: " + repr(missing))
    for name, data in payloads.items():
        if (output / name).read_bytes() != data:
            raise ValueError("Staged content changed: " + name)
    return dict(models=models, inputs=inputs, materialConversions=conversions,
                textureAlias=dict(path=texture, source=source_texture, sha256=TEXTURE_DIGEST),
                dependencies=len(closure), files=[dict(path=k, bytes=len(v), sha256=sha(v))
                                                  for k, v in sorted(payloads.items())])


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for option in ("source", "collector", "output"):
        cli.add_argument("--" + option, type=Path, required=True)
    args = cli.parse_args()
    output = args.output.absolute()
    receipt = output.with_name(output.name + ".json")
    if receipt.exists():
        raise FileExistsError(receipt)
    result = stage(args.source.absolute(), args.collector.absolute(), output)
    with receipt.open("x", encoding="utf8") as stream:
        json.dump(result, stream, indent=2, ensure_ascii=False)
    print(f"Verified {len(result['models'])} models, {len(result['files'])} downloads")


if __name__ == "__main__":
    main()
