# SPDX-License-Identifier: GPL-3.0-or-later
"""Optional first-person Source skeleton, independent of the server's event model."""
import struct

import numpy as np

from cryoffear_studio import Studio
from draw import material_data
from source1 import relative, source1


def model_data(model, joints):
    mdl, vvd, vtx = model.raw

    def word(data, at):
        return struct.unpack_from("<I", data, at)[0]

    part = word(mdl, 236)
    body = part + word(mdl, part + 12)
    meshes = len(model.surfaces)
    count = word(vvd, 16)
    if (not 1 <= meshes <= 100 or word(mdl, 232) != 1 or word(mdl, part+4) != 1
            or word(mdl, body+72) != meshes or word(mdl, body+84) or word(vvd, 48)
            or word(vvd, 4) != 4 or word(vtx, 0) != 7 or word(vtx, 28) != 1
            or word(mdl, body+80) != count or not 1 <= count <= 65536):
        raise ValueError("Expected matching view meshes in one body without fixups")
    cursor = word(vtx, 32)
    for _ in range(2):
        if not word(vtx, cursor):
            raise ValueError("Missing VTX model or LOD")
        cursor += word(vtx, cursor+4)
    if word(vtx, cursor) != meshes:
        raise ValueError("Mismatched VTX mesh count")
    mapping = [joints.get(name.lower(), 255) for name in model.names]
    if not 0 < len(mapping) <= 255:
        raise ValueError("Invalid view skeleton")
    out = bytearray(struct.pack("<6I", len(mdl), len(vvd), len(vtx), len(mapping), count, meshes))
    out.extend(bytes(mapping))
    out.extend(mdl)
    out.extend(vvd)
    out.extend(vtx)
    for index, surface in enumerate(model.surfaces):
        if any(mapping[i] == 255 for i in np.unique(surface.joints[surface.weights > 0])):
            raise ValueError("View arms and weapon skeletons do not match")
        mesh = cursor + word(vtx, cursor+4) + 9*index
        start = mesh + word(vtx, mesh+4)
        groups = word(vtx, mesh)
        if not 1 <= groups <= 256:
            raise ValueError("Invalid strip group count")
        if sum(word(vtx, start+25*j+8) for j in range(groups)) != surface.triangles.size:
            raise ValueError("Mismatched VTX triangle list")
        out.extend(struct.pack("<I", surface.triangles.size))
        out.extend(material_data(surface.image))
    return out


def clip_data(skeleton, animation, target):
    tracks = skeleton.animations[animation]
    desc = skeleton.anim_descs[animation]
    if (not tracks or not 0 < desc.frame_count <= 4096 or not 0 < desc.fps <= 480
            or desc.animblock_id or int(desc.flags) & 4):
        raise ValueError(f"Expected an embedded absolute animation for {desc.name}")
    samples = np.empty((desc.frame_count, len(skeleton.bones), 7), dtype="<f4")
    for index, bone in enumerate(skeleton.bones):
        track = tracks.get(bone.name)
        if track is None:
            samples[:, index, :3] = bone.position
            samples[:, index, 3:] = bone.quat
        else:
            samples[:, index, :3] = track["pos"]
            samples[:, index, 3:] = track["rot"]
    rotations = samples[:, :, 3:]
    lengths = np.linalg.norm(rotations, axis=2, keepdims=True)
    if np.any(lengths < .9) or not np.isfinite(samples).all():
        raise ValueError(f"Invalid animation track for {desc.name}")
    rotations /= lengths
    return struct.pack("<IIf", target, desc.frame_count, desc.fps) + samples.tobytes()


def native_view(template, model, folder, options):
    from SourceIO.library.models.mdl.v49.mdl_file import MdlV49
    from SourceIO.library.utils import MemoryBuffer

    host = Studio(template, opaque_controllers=True)
    if host.i(72) != len(template) or host.i(172) != 1 or host.i(188) < 244:
        raise ValueError("Native view requires a self-contained Studio template")
    if not model.raw or struct.unpack_from("<I", model.raw[0], 4)[0] != 49:
        raise ValueError("Native view requires Source MDL v49")
    skeleton = MdlV49.from_buffer(MemoryBuffer(model.raw[0]))
    models = [model]
    if options.get("arms"):
        models.append(source1(folder, relative(options["arms"])))
    joints = {name.lower(): i for i, name in enumerate(model.names)}
    if not 0 < len(joints) == len(model.names) <= 128:
        raise ValueError("Expected at most 128 distinct view bones")
    sequences = {host.string(host.i(168) + i * 176, 32): i for i in range(host.i(164))}
    clips = {desc.name: i for i, desc in enumerate(skeleton.anim_descs)}
    mapping = options["sequences"]
    fov = float(options["fov"])
    if not 1 <= len(mapping) <= 256 or "idle" not in mapping or not 10 <= fov <= 150:
        raise ValueError("Provide view fov, idle and action bindings")
    header = struct.pack("<8sf4I", b"GCSVMDL3", fov, len(models), len(joints), len(mapping), sequences["idle"])
    parents = np.array(model.parents, dtype="<i4")
    if np.any(parents < -1) or np.any(parents >= np.arange(len(joints))):
        raise ValueError("Invalid view bone order")
    out = bytearray(template + header + parents.tobytes())
    for target, name in mapping.items():
        if target not in sequences or name not in clips:
            raise ValueError(f"Unknown view binding {target} -> {name}")
        out.extend(clip_data(skeleton, clips[name], sequences[target]))
    for part in models:
        out.extend(model_data(part, joints))
    if len(out) > 64 * 1024 * 1024:
        raise ValueError("View exceeds the HTTP file limit")
    return bytes(out)
