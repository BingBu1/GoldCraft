# SPDX-License-Identifier: GPL-3.0-or-later
"""Lossless render data. Keep the Studio animation and collision prefix independent."""
import struct

import numpy as np


def compress_vtf(data):
    """Windows XPRESS_HUFF, decoded by the client's existing Cabinet dependency."""
    import ctypes as ct
    cabinet = ct.WinDLL("cabinet", use_last_error=True)
    xpress_huff = 4
    compressor = ct.c_void_p()
    size = ct.c_size_t()
    if not cabinet.CreateCompressor(xpress_huff, None, ct.byref(compressor)):
        raise ct.WinError(ct.get_last_error())
    try:
        buffer = ct.create_string_buffer(len(data) + len(data)//8 + 4096)
        if not cabinet.Compress(compressor, data, ct.c_size_t(len(data)), buffer,
                                ct.c_size_t(len(buffer)), ct.byref(size)):
            raise ct.WinError(ct.get_last_error())
        return buffer[:size.value]
    finally:
        cabinet.CloseCompressor(compressor)


def material_data(image):
    flags, fps, color = image.info.get("source", (0, 0., (1., 1., 1.)))
    vtf = image.info.get("vtf", b"")
    normal = image.info.get("bump", b"")
    pixels = vtf or image.convert("RGB").tobytes()
    if len(pixels) > 128 << 20 or len(normal) > 128 << 20:
        raise ValueError("Source texture too large")
    if vtf and struct.unpack_from("<H", vtf, 24)[0] > 1 and not fps:
        raise ValueError("Animated VTF needs animatedTextureFrameRate")
    if vtf:
        flags |= 64
    lighting = image.info.get("lighting")
    if lighting:
        flags |= 128
    data = bytearray(struct.pack("<3I4f", *image.size, flags, fps, *color))
    for raw in (pixels, normal):
        packed = compress_vtf(raw) if len(raw) >= 65536 else raw
        if len(packed) >= len(raw):
            packed = raw
        data.extend(struct.pack("<2I", len(raw), len(packed)))
        data.extend(packed)
    if lighting:
        params, exponent, warp = lighting
        layout = "<23f" if int(params[11]) & 128 else "<20f"
        data.extend(struct.pack(layout, *params))
        for texture in (exponent, warp):
            if texture:
                data.extend(struct.pack("<2I", *texture.size))
                data.extend(texture.tobytes())
            else:
                data.extend(struct.pack("<2I", 0, 0))
    return data


def rigid_source(raw, transform, bones, poses):
    if raw is None or transform is None or not np.all(bones == bones[0]):
        return None
    mdl, vvd, vtx = raw

    def word(blob, at):
        return struct.unpack_from("<I", blob, at)[0]

    # Direct path for a single rigid mesh with one indexed triangle list.
    if (word(mdl, 232) != 1 or word(vvd, 48) or word(vtx, 0) != 7
            or word(vtx, 28) != 1 or word(vvd, 4) != 4):
        return None
    part = word(mdl, 236)
    model = part + word(mdl, part + 12)
    if word(mdl, part + 4) != 1 or word(mdl, model + 72) != 1 or word(mdl, model + 84):
        return None
    cursor = word(vtx, 32)
    for _ in range(4):
        if word(vtx, cursor) != 1:
            return None
        cursor += word(vtx, cursor + 4)
    bone = int(bones[0])
    local = np.linalg.inv(poses[bone])[:3] @ np.vstack([transform, [0, 0, 0, 1]])
    normal = np.linalg.inv(local[:, :3]).T
    return (struct.pack("<4I", bone, len(mdl), len(vvd), len(vtx)) +
            local.astype("<f4").tobytes() + normal.astype("<f4").tobytes() + mdl + vvd + vtx)


def surface_data(source, fitted, poses, faces, flip):
    mesh, positions, normals, bones, joints, weights, transform = fitted
    direct = rigid_source(source.raw, transform, bones, poses) if len(source.surfaces) == 1 else None
    width, height = mesh.image.size
    if not 0 < max(width, height) <= 8192 or width * height > 16 * 1024 * 1024:
        raise ValueError("Invalid Source color texture size")
    if not all(np.isfinite(x).all() for x in (positions, normals, mesh.uv, weights)):
        raise ValueError("Invalid Source vertex")
    if direct is not None:
        payload = direct
        kind = 1 + int(flip)
    else:
        # Each joint has a different local origin. Store its own inverse-bind
        # position and normal so blending uses the same live Studio palette.
        count = weights.shape[1]
        if not 1 <= count <= 4 or np.any(weights < 0) or np.any(weights.sum(axis=1) <= 0):
            raise ValueError("Invalid Source influences")
        order = np.argsort(-weights, axis=1)
        rows = np.arange(len(weights))[:, None]
        weights, joints = weights[rows, order], joints[rows, order]
        matrices = poses[joints]
        rotation = matrices[:, :, :3, :3]
        delta = positions[:, None] - matrices[:, :, :3, 3]
        local = np.einsum("nvji,nvj->nvi", rotation, delta)
        directions = np.einsum("nvji,nj->nvi", rotation, normals)
        attributes = np.concatenate((local, directions, joints[:, :, None], weights[:, :, None]), axis=2)
        payload = (mesh.uv.astype("<f4").tobytes() + attributes.astype("<f4").tobytes()
                   + faces.astype("<u4").tobytes())
        kind = 10 + count
    header = struct.pack("<6I", width, height, len(positions), faces.size, kind, len(payload))
    return header + payload + material_data(mesh.image)


def render_data(body, original_groups, skinref, surfaces):
    data = b"".join(surfaces)
    return struct.pack("<8s4I", b"GCSMESH3", body, original_groups, skinref, len(surfaces)) + data
