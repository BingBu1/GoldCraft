#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack the supplied inventory artwork, without redrawing or resampling it.

Only private builds have the original common/ tree and the current CoF
presentation. Neither the artwork nor the resulting resource is published
in the source tree. Runtime uses a single texture and an integer UV table.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[2]
WEAPON = 2048
SIZE = 2048
EDGES = ("left", "center", "right")
SLICES = tuple(row + edge for row in ("top", "middle", "bottom") for edge in EDGES)


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(buf):
    return hashlib.sha256(buf).hexdigest()


def tga(data):
    skip, cmap, kind = data[:3]
    width, height, depth, flags = struct.unpack_from("<HHBB", data, 12)
    require(cmap == 0 and kind in (2, 10) and depth in (24, 32) and not flags & 0xD0,
            "unsupported TGA format")
    require(0 < width <= 1024 and 0 < height <= 1024, "TGA dimensions")
    count = width * height
    channels = depth // 8
    start = 18 + skip
    if kind == 2:
        encoded = data[start:start + count * channels]
    else:
        encoded = bytearray()
        while len(encoded) < count * channels:
            packet = data[start]
            start += 1
            n = (packet & 127) + 1
            length = channels if packet & 128 else n * channels
            encoded.extend(data[start:start + length] * (n if packet & 128 else 1))
            start += length
    require(len(encoded) == count * channels, "truncated TGA")
    result = bytearray(b"\xff" * (count * 4))
    for dst, src in enumerate((2, 1, 0, 3)[:channels]):
        result[dst::4] = encoded[src::channels]
    if not flags & 32:
        stride = width * 4
        result = b"".join(result[y:y + stride] for y in range(len(result) - stride, -1, -stride))
    return width, height, bytes(result)


def chunk(tag, payload):
    return (struct.pack(">I", len(payload)) + tag + payload +
            struct.pack(">I", zlib.crc32(tag + payload)))


def png(pixels, width, height):
    stride = width * 4
    lines = b"".join(b"\0" + pixels[y:y + stride] for y in range(0, len(pixels), stride))
    encoded = zlib.compress(lines, 9)
    require(zlib.decompress(encoded) == lines, "PNG round trip")
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", encoded) + chunk(b"IEND", b""))


def layout(tiles):
    # One duplicated edge texel avoids bleed between unrelated pieces when
    # the lobby is scaled. Never include that gutter in a visible rectangle.
    entries = []
    pixels = bytearray(SIZE * SIZE * 4)
    shelves = []
    top = 0
    for key in sorted(tiles, key=lambda i: (-tiles[i][1], -tiles[i][0], i)):
        w, h, data = tiles[key]
        require(len(data) == w * h * 4, f"invalid raw image {key}")
        row = next((s for s in shelves if s[0] + w + 2 <= SIZE), None)
        if row is None:
            row = [0, top]
            shelves.append(row)
            top += h + 2
        require(top <= SIZE, "inventory atlas overflow")
        x, y = row
        row[0] += w + 2
        entries.append((key, x + 1, y + 1, w, h))
        for i in range(-1, h + 1):
            src = max(0, min(i, h - 1)) * w * 4
            line = data[src:src + w * 4]
            dst = ((y + i + 1) * SIZE + x) * 4
            pixels[dst:dst + (w + 2) * 4] = line[:4] + line + line[-4:]
    # Check the decoded pixels via the actual table, including the 1px cuts.
    for key, x, y, w, h in entries:
        sample = b"".join(pixels[pos:pos + w * 4]
                           for pos in (((y + i) * SIZE + x) * 4 for i in range(h)))
        require(sample == tiles[key][2], f"UV round trip {key}")
    height = 1 << (top - 1).bit_length()
    texture = png(pixels[:SIZE * height * 4], SIZE, height)
    return sorted(entries), texture, height


def menu_images():
    source = (ROOT / "native/csol/buy_menu.cpp").read_text(encoding="utf8")
    aliases = {11: "fiveseven", 16: "usp45", 26: "deserteagle", 1002: "kevlar_helmet"}
    for raw_id, name in re.findall(
            r'\{\s*(\d+|\w+::Id)\s*,\s*(?:\d+|\w+::Category)\s*,"[^"]+","[^"]*","([^"]+)",', source):
        if not raw_id.isdigit():
            namespace = raw_id.split("::")[0]
            header = (ROOT / "native/csol/weapons" / (namespace + ".hpp")).read_text(encoding="utf8")
            raw_id = re.search(r"\bconstexpr int Id\s*=\s*(\d+)", header)[1]
        identity = int(raw_id)
        if name.startswith("cof_"):
            continue
        yield identity, aliases.get(identity, name)


def build(common, cstrike, ffmpeg):
    tiles, records = {}, {}
    keyvalues = runpy.run_path(str(ROOT / "tools/Prepare-CSOLCharacterMenu.py"))["keyvalues"]

    def read(base, name):
        path = (base / name).resolve(strict=True)
        require(path.is_relative_to(base), "resource escapes its input root")
        data = path.read_bytes()
        records[name] = {"sha256": digest(data), "bytes": len(data)}
        return data

    def add(index, name, base=common):
        require(index not in tiles, f"duplicate tile {index}")
        name = name if name.lower().endswith(".tga") else name + ".tga"
        tiles[index] = tga(read(base, name))
        records[name].update(tile=index, dimensions=tiles[index][:2])

    read(common, "resource/trackerscheme.res")
    scheme = next(iter(keyvalues(common / "resource/trackerscheme.res").values()))["basesettings"]
    for name, key in (("InventoryMainDlg_Ver3.res", "inventorymaindlg"),
                      ("inventorydlg_ver9.res", "inventorygridview"),
                      ("buymenueditorver3.res", "buymenueditorver2"),
                      ("Res/TaskBarVer8.res", "inventorybutton")):
        read(common, "resource/" + name)
        section = next(iter(keyvalues(common / "resource" / name).values()))[key]
        bounds = tuple(int(section[part]) for part in ("xpos", "ypos", "wide", "tall"))
        expected = {"inventorymaindlg": (0, 0, 1021, 685), "inventorygridview": (0, 0, 502, 551),
                    "buymenueditorver2": (32, 34, 451, 589), "inventorybutton": (590, 0, 62, 64)}
        require(bounds == expected[key], f"layout mismatch for {key}")
    for state, code in enumerate("no"):
        add(1 + state, "resource/taskbar/btn_myinfo@" + code)
        add(3 + state, "resource/Control/Button_List/gradient/Button_List_Gradient_ver2@" + code)
    add(5, "resource/icon/MyInfoArrow")
    add(6, "resource/Set/ItemboxSelect")
    add(7, "resource/WeaponFavorite/weapon_favorite_off")
    add(8, "resource/WeaponFavorite/weapon_favorite_on")
    add(9, "resource/control/textentry/pulldownarrow_default@n")
    for state, code in enumerate("noc"):
        add(10 + state, "resource/control/frame/btn_default_close@" + code)
        add(13 + state, "resource/Control/Button/recommended_weapon@" + code)
        add(16 + state, "resource/Control/Button/recommended_weapon_blue@" + code)
        for i, edge in enumerate(EDGES):
            k = state * 3 + i
            add(40 + k, scheme["button"][edge + code])
            add(50 + k, "resource/Control/Button/btn_invensort_" + edge + "@" + code)
            for first, size in ((60, "big"), (70, "small"), (120, "big"), (130, "small")):
                variant = "abled" if first < 100 else "disabled"
                add(first + k, f"resource/control/TabButton/tab_{size}_{variant}_{edge}_{code}")
        add(80 + state, scheme["scrollbarslider"]["buttonscrollup" + code])
        add(83 + state, scheme["scrollbarslider"]["buttonscrolldown" + code])
    add(19, "resource/character_rotate_zoom_icon")
    for i, edge in enumerate(SLICES):
        add(20 + i, scheme["frame"][edge])
        add(30 + i, scheme["textentry"][edge])
    for i, part in enumerate(("top", "center", "bottom")):
        add(86 + i, "resource/control/scrollbar/btn_default_scroll_bar_" + part + "@n")
    for i, suffix in enumerate(("", "_green", "_blue", "_purple", "_gold", "_red", "_violet")):
        add(90 + i, "resource/Itembox" + suffix)

    # The studio set preview includes K1A. It has no local purchase entry.
    read(common, "resource/StudioModelViewDlg_Ver4.res")
    add(140, "resource/Set/EquipSlot")
    add(141, "resource/Set/EquipTitleBg")
    add(142, "resource/Set/EquipSelect")
    add(143, "gfx/vgui/basket/k1a")
    for state, code in enumerate("noc"):
        add(144 + state, "resource/Control/Button_ClanNav/btn_page_prev@" + code)
        add(147 + state, "resource/Control/Button_ClanNav/btn_page_next@" + code)

    for identity, name in menu_images():
        add(WEAPON + identity, f"gfx/vgui/basket/{name}")
    definition = "models/csol/buymenu_v33.json"
    cards = json.loads(read(cstrike, definition))["images"]
    for entry in cards:
        identity = entry["id"]
        if 896 <= identity <= 912 or identity in (976, 977):
            add(WEAPON + identity, entry["path"], cstrike)
    expected = {e["id"] for e in cards} | {11, 16, 26, 1002}
    require({i - WEAPON for i in tiles if i >= WEAPON} == expected, "catalog mismatch")
    require(not {48, 50, 72} & expected and 68 in expected, "unexpected starter list")

    clip = "resource/inventory/buymenu_editor_slot_effect.webm"
    raw = read(common, clip)
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0) | getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    command = [str(ffmpeg), "-v", "error", "-threads", "1", "-c:v", "libvpx", "-i", "pipe:0",
               "-f", "rawvideo", "-pix_fmt", "rgba", "-threads", "1", "pipe:1"]
    decoded = subprocess.run(command, input=raw, stdout=subprocess.PIPE, check=True,
                             creationflags=flags, timeout=60).stdout
    stride = 336 * 48 * 4
    require(len(decoded) == 15 * stride and min(decoded[3::4]) == 0 and max(decoded[3::4]) > 0,
            "original effect needs all 15 frames and alpha")
    for frame in range(15):
        tiles[100 + frame] = (336, 48, decoded[frame * stride:(frame + 1) * stride])
    sounds = [read(common, f"sound/events/{name}_1.wav") for name in ("button", "tab")]
    for wave in sounds:
        require(wave[:4] == b"RIFF" and wave[8:12] == b"WAVE" and len(wave) < 65536, "sound format")
    entries, texture, height = layout(tiles)
    header = struct.pack("<8sHHHHIHH", b"CSOINV01", SIZE, height, len(entries), len(expected),
                         len(texture), len(sounds[0]), len(sounds[1]))
    index = b"".join(struct.pack("<5H", *entry) for entry in entries)
    result = header + index + texture + b"".join(sounds)
    require(len(result) < 4 * 1024 * 1024, "inventory exceeds decoder bound")
    return result, {"sha256": digest(result), "bytes": len(result), "atlas": [SIZE, height],
                    "tiles": len(entries), "cards": len(expected), "effect": [336, 48, 15, 25],
                    "files": records, "entries": entries}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--common", type=Path, required=True)
    parser.add_argument("--cstrike", type=Path, required=True)
    parser.add_argument("--ffmpeg", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    require(output.is_relative_to((ROOT / "build").resolve()), "write only to build/")
    require(output.parent.is_dir() and output.suffix == ".bin", "select an existing build directory")
    blob, receipt = build(args.common.resolve(strict=True), args.cstrike.resolve(strict=True),
                          args.ffmpeg.resolve(strict=True))
    for path, payload in ((output, blob), (output.with_suffix(".json"),
                            (json.dumps(receipt, indent=1, sort_keys=True) + "\n").encode("utf8"))):
        require(path == path.resolve(), "refuse redirected output")
        if path.exists():
            require(path.read_bytes() == payload, f"preserve existing build {path.name}")
        else:
            with path.open("xb") as stream:
                stream.write(payload)
        require(path.read_bytes() == payload, f"failed to verify {path.name}")
    print({key: val for key, val in receipt.items() if key not in ("files", "entries")})


if __name__ == "__main__":
    main()
