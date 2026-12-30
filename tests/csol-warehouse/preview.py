#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a private, bounded lobby model resource from the supplied shop files."""
from __future__ import annotations

import argparse
import ast
import csv
import ctypes as ct
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import re
import struct
import sys

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from cryoffear_studio import Studio, inverse, multiply, transform

HEADER = struct.Struct("<8s12I")
MESH = struct.Struct("<7I")
VERTEX = struct.Struct("<3h2eBB")
ATLAS = 2368
POSES = (0, 2, 4, 6, 8, 14)
DEFAULT_PRIMARY = 1024  # Display only. Outside the purchase and ownership tables.
LIMIT = 2350000


def check(ok, what):
    if not ok:
        raise ValueError(what)


def compress(data):
    # Windows LZMS. Verify the actual decompression API used in the UI.
    cab = ct.WinDLL("cabinet", use_last_error=True)
    result = ct.create_string_buffer(len(data) * 2)
    size = ct.c_size_t()
    handle = ct.c_void_p()
    check(cab.CreateCompressor(5, None, ct.byref(handle)), "create compressor")
    try:
        check(cab.Compress(handle, data, ct.c_size_t(len(data)), result, ct.c_size_t(len(result)),
                           ct.byref(size)), "LZMS")
        packed = result.raw[:size.value]
    finally:
        cab.CloseCompressor(handle)
    check(cab.CreateDecompressor(5, None, ct.byref(handle)), "create decompressor")
    try:
        check(cab.Decompress(handle, packed, ct.c_size_t(len(packed)), result, ct.c_size_t(len(data)),
                             ct.byref(size)), "LZMS verification")
        check(size.value == len(data) and result.raw[:size.value] == data, "mesh round trip")
    finally:
        cab.CloseDecompressor(handle)
    return packed


def identities():
    source = (ROOT / "tools/Prepare-CSOLBuyMenu.py").read_text("utf8")
    tables = [ast.literal_eval(node.value) for node in ast.walk(ast.parse(source))
              if isinstance(node, ast.Assign) and getattr(node.targets[0], "id", "") == "item_identity"]
    check(len(tables) == 1 and tables[0][68] == (243, "WaterGun", 68, 3), "shop IDs changed")
    return {DEFAULT_PRIMARY: (36, "K1A", 38, 3), **tables[0]}


def extended(model, blocks):
    # See AppendSequences. Old absolute offsets only encode the spacing.
    output = bytearray(model)
    count, offset = struct.unpack_from("<ii", model, 164)
    check(count == 12, "shop base sequences")
    records = bytearray(model[offset:offset + 176 * count])
    for block in blocks:
        n, start = struct.unpack_from("<ii", block)
        check(n == 2 and len(block) == start + 176 * n, "unexpected external sequence table")
        entries = bytearray(block[start:])
        pos = 8
        for i in range(n):
            events = struct.unpack_from("<i", entries, i * 176 + 48)[0]
            pivots = struct.unpack_from("<i", entries, i * 176 + 60)[0]
            check(events == 0 and pivots == 0, "new event data in shop clip")
        first = struct.unpack_from("<i", entries, 124)[0]
        for i in range(n):
            old = struct.unpack_from("<i", entries, i * 176 + 124)[0]
            check(0 <= old - first < start - pos, "bad animation spacing")
            struct.pack_into("<i", entries, i * 176 + 124, len(output) + old - first)
        output.extend(block[pos:start])
        records.extend(entries)
        count += n
    struct.pack_into("<ii", output, 164, count, len(output))
    output.extend(records)
    struct.pack_into("<i", output, 72, len(output))
    return Studio(output)


def motion(actor):
    # Each supplied upper/lower pair has the same time base. Bake a single
    # skinning palette for the original 33 bones at every authored frame.
    check(len(actor.bones) == 33 and actor.bone_index("Bip01 Spine") == 2
          and actor.bone_index("Bip01 L Thigh") == 24, "unexpected shop skeleton")
    data, clips = bytearray(), bytearray()
    for seq in POSES:
        at = actor.i(168) + 176 * seq
        n = actor.i(at + 56)
        check(1 < n <= 256 and actor.i(at + 232) == n, "gait frame mismatch")
        check(actor.f(at + 32, 1) == actor.f(at + 208, 1) == (30.0,), "shop rate")
        check(actor.i(at + 36) & 1 and actor.i(at + 212) & 1, "non-looping shop clip")
        clips.extend(struct.pack("<II", len(data) // (33 * 24), n))
        for frame in range(n):
            upper = actor.sample(seq, frame, 0)
            lower = actor.sample(seq + 1, frame, 0)
            for bone in range(33):
                pose = upper[bone] if 2 <= bone < 24 else lower[bone]
                for row in pose:
                    data.extend(struct.pack("<4h", *(round(x * 32760) for x in row[:3]), round(row[3] * 512)))
    return clips, data


class Archive:
    def __init__(self, common, cstrike):
        self.common = common
        self.cstrike = cstrike
        self.files = {}
        self.tiles = []
        self.textures = {}
        self.meshes = {}
        self.vertices = bytearray()
        self.indices = bytearray()

    def read(self, key, *, local=False):
        root = self.cstrike if local else self.common
        path = root / key
        check(path.resolve(strict=True) == path and path.is_relative_to(root), "redirected input " + key)
        payload = path.read_bytes()
        self.files[("cstrike/" if local else "") + key] = sha256(payload).hexdigest()
        return payload

    def table(self, name):
        rows = csv.reader(self.read("resource/" + name + ".csv").decode("cp949").splitlines())
        return {int(row[0]): row for row in rows if row and row[0].isdigit()}

    def texture(self, tex, prefix, guest):
        w, h = tex["width"], tex["height"]
        if tex["name"].startswith("#"):
            raw = self.read("models/texture/" + prefix + tex["name"])
            im = Image.open(BytesIO(raw))
            check(im.size == tuple(map(int, (tex["name"][1:4], tex["name"][4:7]))),
                  "external UV size " + tex["name"])
            im.load()
        else:
            im = Image.frombytes("P", (w, h), tex["pixels"][:w*h])
            im.putpalette(tex["pixels"][w*h:])
        mask = None
        if tex["flags"] & 64:
            check(im.mode == "P", "masked material needs its original palette index")
            mask = im.point([255] * 255 + [0], "L")
        rgba = im.convert("RGBA")
        if mask is not None:
            rgba.putalpha(mask)
        # Host player textures can span several 512px sheets for a
        # 100px prop. Keep the original UV units and all shop tile sizes.
        if guest:
            rgba.thumbnail((192, 192), Image.Resampling.LANCZOS)
        key = (rgba.size, sha256(rgba.tobytes()).digest())
        if key not in self.textures:
            self.textures[key] = len(self.tiles)
            self.tiles.append(rgba)
        return self.textures[key], im.width, im.height

    def add(self, idx, model, pose, slot, prefix="", *, guest=False, mount=None):
        actor = self.actor
        skeleton = {b["name"].lower(): i for i, b in enumerate(actor.bones)}
        rest = model.sample(0, 0, 0)
        binding = []
        for i, bone in enumerate(model.bones):
            anchor = i
            while anchor >= 0 and model.bones[anchor]["name"].lower() not in skeleton:
                anchor = model.bones[anchor]["parent"]
            check(anchor >= 0, "weapon bone has no character parent")
            parent = skeleton[model.bones[anchor]["name"].lower()]
            binding.append((parent, multiply(inverse(rest[anchor]), rest[i])))
        base = len(self.vertices) // VERTEX.size
        start = len(self.indices) // 2
        for group in model.bodyparts:
            part = group["models"][0]
            for mesh in part["meshes"]:
                if not mesh["triangles"]:
                    continue
                tex = model.textures[model.skins[0][mesh["skinref"]]]
                tile, w, h = self.texture(tex, prefix, guest)
                unique = {}
                for triangle in mesh["triangles"]:
                    for vertex, _, u, v in triangle:
                        key = (vertex, u, v)
                        if key not in unique:
                            bone, matrix = binding[part["verticesBones"][vertex]]
                            if mount is not None:
                                check(actor.bones[bone]["name"] == "Bip01 R Hand", "guest firearm parent")
                                bone, adjustment = mount
                                matrix = multiply(adjustment, matrix)
                            pos = transform(matrix, part["vertices"][vertex])
                            unique[key] = len(self.vertices) // VERTEX.size - base
                            self.vertices.extend(VERTEX.pack(*(round(x * 256) for x in pos), u/w, v/h, bone, tile))
                        self.indices.extend(struct.pack("<H", unique[key]))
        count = len(self.indices) // 2 - start
        check(idx not in self.meshes and count and count % 3 == 0, "invalid model geometry")
        vertices = len(self.vertices) // VERTEX.size - base
        check(0 < vertices <= 65536 and base + vertices <= 98304, "model vertex budget")
        self.meshes[idx] = (start, count, POSES.index(pose), slot, base, vertices)

    def registration(self, name, joint, count, tolerance=.01):
        # Fit the same triangle corners in a supplied pair of player and
        # shop models, in their respective local bone spaces. The SMG pose
        # uses the left hand. Pistols are holstered on the right thigh.
        def points(asset, anchor):
            model = Studio(self.read("models/" + asset + ".mdl"))
            pose = model.sample(0, 0, 0)
            origin = inverse(pose[model.bone_index(anchor)])
            part = model.bodyparts[0]["models"][0]
            corners = [p for tri in part["meshes"][-1]["triangles"] for p in tri]
            cloud = [transform(multiply(origin, pose[part["verticesBones"][i]]), part["vertices"][i])
                     for i, _, _, _ in corners]
            return np.array(cloud), [(u, v) for _, _, u, v in corners]

        hand, uv = points("p_" + name, "Bip01 R Hand")
        shop, st = points("shop/s_weapon/s_" + name, joint)
        check(uv == st and len(uv) == count, "shop reference correspondence")
        a, b = hand.mean(axis=0), shop.mean(axis=0)
        u, _, vh = np.linalg.svd((hand-a).T @ (shop-b))
        rotation = u @ vh
        translation = b - a @ rotation
        check(np.linalg.det(rotation) > .9999 and
              np.abs(hand @ rotation + translation - shop).max() < tolerance, "shop registration")
        return self.actor.bone_index(joint), np.column_stack((rotation.T, translation)).tolist()

    def guests(self):
        # Host-only guest catalog. Reuse the shop clip of the corresponding
        # weapon type and the actual third-person mesh installed on the host.
        catalog = "\n".join((ROOT / "native/guest/cof" / n).read_text(encoding="utf8")
                            for n in ("catalog.hpp", "arsenal.hpp"))
        mounts = {
            0: self.registration("glock18", "Bip01 R Thigh", 867),
            2: self.registration("m4a1", "Bip01 R Hand", 1686),
            4: self.registration("balrog3", "Bip01 L Hand", 1512, .052),
            6: self.registration("sg550", "Bip01 R Hand", 2160),
            8: self.registration("k3", "Bip01 R Hand", 1473),
        }
        bullpup = self.registration("balrog5", "Bip01 L Hand", 2493)
        groups = (("glock", None), ("p345", None), ("revolver", None), ("vp70", None),
                  ("tmp", 23), ("mp5", 19), ("m16", 22), ("g43", 13), ("shotgun", 21),
                  ("famas", 15), ("browning", None), ("rifle", 3))
        for idx, (name, reference) in enumerate(groups, 896):
            path = f"models/guest/cof/{name}/p_{name}.mdl"
            check(path in catalog, "guest model path")
            model = Studio(self.read(path, local=True))
            pose = POSES[self.meshes[reference][2]] if reference else 0
            mount = bullpup if name == "famas" else mounts[pose]
            self.add(idx, model, pose, 1 if reference else 2, guest=True, mount=mount)

    def atlas(self):
        shelves, rects = [], {}
        height = 0
        for key in sorted(range(len(self.tiles)), key=lambda k: -self.tiles[k].height):
            w, h = self.tiles[key].size
            shelf = next((s for s in shelves if s[0] + w + 8 <= ATLAS), None)
            if shelf is None:
                shelf = [0, height]
                shelves.append(shelf)
                height += h + 8
            rects[key] = (shelf[0] + 4, shelf[1] + 4, w, h)
            shelf[0] += w + 8
        check(len(rects) <= 128 and height <= 4096, "model atlas overflow")
        atlas = Image.new("RGBA", (ATLAS, (height + 7) // 8 * 8), (0, 0, 0, 255))
        rows = bytearray()
        for key, im in enumerate(self.tiles):
            x, y, w, h = rects[key]
            rows.extend(struct.pack("<4H", x, y, w, h))
            for dx in (-w, 0, w):
                for dy in (-h, 0, h):
                    x0, y0 = max(x - 4, x + dx), max(y - 4, y + dy)
                    x1, y1 = min(x + w + 4, x + dx + w), min(y + h + 4, y + dy + h)
                    atlas.paste(im.crop((x0-x-dx, y0-y-dy, x1-x-dx, y1-y-dy)), (x0, y0))
            check(atlas.crop((x, y, x + w, y + h)).tobytes() == im.tobytes(), "atlas crop")
        mask = atlas.getchannel("A").convert("1", dither=Image.Dither.NONE).tobytes()
        return atlas.convert("RGB"), rows, mask

    def build(self):
        items = self.table("item")
        check(self.files["resource/item.csv"] == "35545cb7048218b4c6b01427f64f87a04f607fe98b39cf4b616099086f2a3cf1",
              "item revision")
        check(self.table("DefaultItems")[49][:5] == ["49", "36", "6", "161", "31"], "default set")
        check(self.table("shop_class_animation")[49][1] == "resource/shop_weapon_animation.csv",
              "Urban shop animation")
        animations = self.table("shop_weapon_animation")
        stem = "models/shop/s_player/urban-shop"
        self.actor = extended(self.read(stem + ".mdl"), [self.read(stem + str(i) + ".seq") for i in (1, 2)])
        clips, poses = motion(self.actor)
        self.add(0, self.actor, 0, 0)
        redirects = (ROOT / "native/csol/model_redirects.inc").read_text(encoding="utf8")
        replacements = {k.lower(): (v, p) for k, v, p in re.findall(
            r'\{"([^"]+)", "([^"]+)", "([^"]*)"\}', redirects)}
        for idx, (item_id, name, in_game, cat) in identities().items():
            row = items[item_id]
            check((row[2].lower(), int(row[5]), int(row[4])) == (name.lower(), in_game, cat), name)
            if 1001 <= idx <= 1005 or cat == 11:
                continue
            path = "models/shop/s_weapon/s_" + name.lower() + ".mdl"
            path, prefix = replacements.get(path, (path, ""))
            # These three supplied third-person models use standard v10.
            local = idx in (59, 76, 96)
            if local:
                path = "models/p_" + name.lower() + ".mdl"
            gun = Studio(self.read(path, local=local))
            secondary = cat == 1
            if secondary:
                check(any(b["name"] == "Bip01 R Thigh" for b in gun.bones), "holster binding")
                pose = 0
            else:
                pair = animations[item_id]
                pose = int(pair[1])
                check(int(pair[2]) == pose + 1 and not any(pair[3:5]), "unsupported shop transition")
            self.add(idx, gun, pose, 2 if secondary else 1, prefix)
        check(len(self.meshes) == 54 and self.meshes[68][2] == POSES.index(2), "model closure")
        self.guests()
        check(len(self.meshes) == 66 and len(self.tiles) == 122, "shop and guest closure")
        atlas, rects, mask = self.atlas()
        entries = b"".join(MESH.pack(k, *v) for k, v in self.meshes.items())
        # Store component streams contiguously for LZMS. Differences wrap at
        # 16 bits. Reconstruct each pose channel and triangle index exactly.
        frames = np.frombuffer(poses, dtype="<u2").reshape(-1, 396)
        diffs = np.diff(frames, axis=0, prepend=np.zeros_like(frames[:1]))
        verts = np.frombuffer(self.vertices, dtype="u1").reshape(-1, VERTEX.size)
        indices = np.frombuffer(self.indices, dtype="<u2")
        steps = np.diff(indices, prepend=np.zeros_like(indices[:1])).view("u1").reshape(-1, 2)
        raw = (entries + clips + rects + diffs.T.tobytes() + verts.T.tobytes()
               + steps.T.tobytes() + mask)
        packed = compress(raw)
        print("Mesh stream", len(raw), len(packed), "texture", atlas.size, len(self.tiles), flush=True)
        for quality in range(98, 69, -2):
            buf = BytesIO()
            atlas.save(buf, "JPEG", quality=quality, subsampling=2, optimize=True)
            jpeg = buf.getvalue()
            if HEADER.size + len(packed) + len(jpeg) <= LIMIT:
                break
        else:
            raise ValueError("shop payload exceeds signed component budget")
        header = HEADER.pack(b"CSOWMD02", len(self.meshes), len(POSES), len(self.tiles),
                             len(self.vertices) // VERTEX.size, len(self.indices) // 2, len(poses) // (33 * 24),
                             *atlas.size, len(raw), len(packed), len(jpeg), len(mask))
        blob = header + packed + jpeg
        check(Image.open(BytesIO(jpeg)).size == atlas.size, "JPEG round trip")
        report = dict(sha256=sha256(blob).hexdigest(), bytes=len(blob), quality=quality, atlas=atlas.size,
                      frames=len(poses)//(33*24), vertices=len(self.vertices)//VERTEX.size,
                      triangles=len(self.indices)//6, textures=len(self.tiles), poses=POSES,
                      models=self.meshes, files=self.files)
        return blob, report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--common", type=Path, required=True)
    parser.add_argument("--cstrike", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    target = args.output.absolute()
    check(target.resolve() == target and target.parent.is_dir() and target.suffix == ".bin"
          and target.is_relative_to(ROOT / "build"), "invalid output")
    result, info = Archive(args.common.resolve(strict=True), args.cstrike.resolve(strict=True)).build()
    for path, data in ((target, result), (target.with_suffix(".json"),
                       (json.dumps(info, sort_keys=True, indent=1) + "\n").encode())):
        if path.exists():
            check(path.stat().st_nlink == 1 and path.read_bytes() == data, "preserve previously issued output")
        else:
            with path.open("xb") as out:
                out.write(data)
    print({k: v for k, v in info.items() if k not in ("files", "models")})
