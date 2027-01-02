# SPDX-License-Identifier: GPL-3.0-or-later
"""Write embedded GoldSrc v10 models. Animation offsets are absolute in the original prefix."""
import struct

import numpy as np
from PIL import Image

from cryoffear_studio import Studio
from rig import character, skeleton, weapon
from draw import render_data, surface_data


def chunks(triangles):
    start = 0
    while start < len(triangles):
        end = min(start + 4096, len(triangles))
        while True:
            vertices, ids = np.unique(triangles[start:end].ravel(), return_inverse=True)
            if len(vertices) <= 2048:
                break
            end = start + max(1, (end-start)*2048 // len(vertices))
        yield vertices, ids.reshape(-1, 3)
        start = end


def indexed(image):
    image = image.convert("RGB")
    image.thumbnail((512, 512), Image.Resampling.LANCZOS)
    width, height = [(size+7)//8*8 for size in image.size]
    colors = image.resize((width, height)).quantize(256)
    return width, height, colors.tobytes() + bytes(colors.getpalette()).ljust(768, b"\0")


def convert(template, source, slot, options):
    s = Studio(template, opaque_controllers=True)
    if s.i(172) != 1 or s.i(188) < 244 or s.i(188) > len(template):
        raise ValueError("Target requires a self-contained Studio v10 template")
    actor = not slot.startswith(("v_", "p_", "w_"))
    body = options.get("body", 0)
    if slot.startswith("v_") and "body" not in options:
        choices = [i for i, b in enumerate(s.bodyparts) if "hand" not in b["name"].lower()]
        if len(choices) != 1:
            raise ValueError("Specify the weapon body index to keep the view hands")
        body = choices[0]
    if not 0 <= body < len(s.bodyparts) or len(s.bodyparts[body]["models"]) != 1:
        raise ValueError("Expected one model in the replacement body")
    poses = skeleton(s)
    fitted = character(source, s, poses) if actor else weapon(source, s, poses, body, options)
    out = bytearray(template[:s.i(188)])

    def add(data):
        out.extend(bytes(-len(out) % 4))
        at = len(out)
        out.extend(data)
        return at

    def put(at, fmt, *values):
        struct.pack_into("<" + fmt, out, at, *values)

    regions = [template[s.i(208)+i*76:s.i(208)+(i+1)*76] for i in range(s.i(204))]
    textures = [(t["name"], t["flags"], t["width"], t["height"], t["pixels"]) for t in s.textures]
    if len(regions) == 1:
        textures.clear()
    keep = len(textures)
    refs = s.i(192) if keep else 0
    parts = []
    local_points = []
    surfaces = []
    for i, binding in enumerate(fitted):
        mesh, positions, normals, bones = binding[:4]
        width, height, pixels = indexed(mesh.image)
        textures.append((f"source_{i}.bmp", 0, width, height, pixels))
        matrices = poses[bones, :3, :3]
        local = np.einsum("ikj,ik->ij", matrices, positions - poses[bones, :3, 3])
        local_points.append((local, bones))
        normals /= np.maximum(1e-8, np.linalg.norm(normals, axis=1, keepdims=True))
        directions = np.einsum("ikj,ik->ij", matrices, normals)
        uv = np.rint(mesh.uv * [width, height])
        if not all(np.isfinite(v).all() for v in (local, directions, uv)) or np.abs(uv).max() > 32767:
            raise ValueError("Invalid geometry or UV coordinates")
        faces = mesh.triangles
        a, b, c = positions[faces].transpose(1, 0, 2)
        flip = np.sum(np.cross(b-a, c-a) * normals[faces[:, 0]]) > 0
        if flip:
            faces = faces[:, ::-1]
        surfaces.append(surface_data(source, binding, poses, faces, flip))
        for used, ids in chunks(faces):
            record = add(bytes(112))
            parts.append(struct.pack("<64siii", f"import{len(parts)}".encode(), 1, 1, record))
            if len(regions) + len(parts) - 1 > 32:
                raise ValueError("Mesh needs more than 32 body parts, reduce the Source mesh")
            labels = add(bones[used].astype("u1").tobytes())
            points = add(local[used].astype("<f4").tobytes())
            vectors = add(directions[used].astype("<f4").tobytes())
            commands = np.empty((len(ids), 13), dtype="<i2")
            commands[:, 0] = 3
            corners = commands[:, 1:].reshape(len(ids), 3, 4)
            corners[:, :, :2] = ids[:, :, None]
            corners[:, :, 2:] = uv[used[ids]]
            stream = add(commands.tobytes() + bytes(2))
            desc = add(struct.pack("<5i", len(ids), stream, refs+i, len(used), 0))
            put(record, "64sif8i", b"source", 0, np.linalg.norm(positions[used], axis=1).max(),
                1, desc, len(used), labels, points, len(used), labels, vectors)
    if not parts or len(textures) > 100:
        raise ValueError("Empty mesh or too many textures")
    regions[body] = parts[0]
    regions.extend(parts[1:])
    put(204, "ii", len(regions), add(b"".join(regions)))
    if actor:
        fit_hitboxes(s, local_points, put)
    table = add(bytes(len(textures)*80))
    put(180, "ii", len(textures), table)
    rows = [(row if keep else []) + list(range(keep, len(textures))) for row in s.skins]
    put(192, "iii", len(rows[0]), len(rows), add(np.array(rows, dtype="<u2").tobytes()))
    put(188, "i", add(b""))
    for i, (name, flags, width, height, pixels) in enumerate(textures):
        put(table + i*80, "64s4i", name.encode("latin1"), flags, width, height, add(pixels))
    put(72, "i", len(out))
    result = Studio(out, opaque_controllers=True)
    extra = render_data(body, len(s.bodyparts), refs, surfaces)
    if len(result.data) + len(extra) > 64 * 1024 * 1024:
        raise ValueError("Source model exceeds the HTTP file limit")
    return result.data + extra


def fit_hitboxes(template, local_points, put):
    """Bound each rigid vertex cloud in its own bone space. Keep group and shield ordering."""
    points = np.concatenate([p for p, _ in local_points])
    bones = np.concatenate([b for _, b in local_points])
    count, base = template.i(156), template.i(160)
    template.span(base, count, 32, 128)
    if not count:
        raise ValueError("No hitbox layout on target")
    for i in range(count):
        at = base + 32*i
        bone, group = struct.unpack_from("<ii", template.data, at)
        cloud = points[bones == bone]
        if group not in range(1, 8) or len(cloud) < 4:
            continue
        low, high = cloud.min(axis=0), cloud.max(axis=0)
        if np.all(high > low):
            put(at+8, "6f", *low, *high)
