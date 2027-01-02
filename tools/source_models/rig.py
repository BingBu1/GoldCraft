# SPDX-License-Identifier: GPL-3.0-or-later
"""Fit Source bind-space meshes to an existing GoldSrc animation contract."""
import re

import numpy as np

from cryoffear_studio import pose_matrix


def skeleton(template):
    world = []
    for bone in template.bones:
        local = np.array(pose_matrix(bone["pose"]) + [[0, 0, 0, 1]])
        parent = bone["parent"]
        world.append(world[parent] @ local if parent >= 0 else local)
    return np.array(world)


def joint(name):
    name = name.lower().removeprefix("valvebiped.")
    name = re.sub(r"^bip0[12][ _]?", "", name).replace(" ", "_")
    if name.endswith(("_l", "_r")):
        name = name[-1] + "_" + name[:-2]
    for old, new in (("arm_upper", "upperarm"), ("arm_lower", "forearm"), ("leg_upper", "thigh"),
                     ("leg_lower", "calf"), ("ankle", "foot"), ("ball", "toe0")):
        name = name.replace(old, new)
    if name.startswith("spine"):
        level = name[5:].lstrip("_0")
        return "spine" + ("3" if level == "4" else level)
    return {"head1": "head", "head_0": "head", "neck_0": "neck", "hips": "pelvis"}.get(name, name)


def unit(vector):
    length = np.linalg.norm(vector)
    if not np.isfinite(length) or length < 1e-6:
        raise ValueError("Degenerate skeleton axis")
    return vector / length


def axes(side, up):
    z = unit(up)
    y = unit(np.cross(z, side))
    return np.stack((np.cross(y, z), y, z), axis=1)


def body_frame(points):
    return axes(points["l_upperarm"] - points["r_upperarm"], points["head"] - points["pelvis"])


def assign(model, target, poses):
    source = {joint(name): i for i, name in enumerate(model.names)}
    dest = {joint(b["name"]): i for i, b in enumerate(target.bones)}
    required = {"pelvis", "head"}
    children = {}
    for side in ("l_", "r_"):
        for chain in (("upperarm", "forearm", "hand"), ("thigh", "calf", "foot")):
            required.update(side + key for key in chain)
            for start, end in zip(chain, chain[1:]):
                children[side + start] = side + end
    missing = required - (source.keys() & dest.keys())
    if missing:
        raise ValueError("Missing rig joints " + ", ".join(sorted(missing)))
    start = {k: model.origins[i] for k, i in source.items()}
    end = {k: poses[i, :3, 3] for k, i in dest.items()}
    before, after = body_frame(start), body_frame(end)
    ratio = np.linalg.norm(end["head"] - end["pelvis"]) / np.linalg.norm(start["head"] - start["pelvis"])
    transforms = {}
    for key in source.keys() & dest.keys():
        if key.startswith(("l_finger", "r_finger")):
            continue
        rotation = after @ before.T
        if key in children:
            a, b = start[children[key]] - start[key], end[children[key]] - end[key]
            rotation = axes(after[:, 1], b) @ axes(before[:, 1], a).T
            scale = np.linalg.norm(b) / np.linalg.norm(a)
            rotation = rotation @ (ratio * np.eye(3) + (scale - ratio) * np.outer(unit(a), unit(a)))
        elif key in ("l_hand", "r_hand"):
            arm = key[:2] + "forearm"
            rotation = axes(after[:, 1], end[key] - end[arm]) @ axes(before[:, 1], start[key] - start[arm]).T
            rotation *= ratio
        else:
            rotation *= ratio
        transforms[source[key]] = (dest[key], rotation, end[key] - rotation @ start[key])

    def lookup(i):
        for _ in model.names:
            if i in transforms:
                return transforms[i]
            if i < 0:
                break
            i = model.parents[i]
        return transforms[source["pelvis"]]

    bound, rotation, offset = zip(*(lookup(i) for i in range(len(model.names))))
    return np.array(bound), np.array(rotation), np.array(offset)


def character(model, template, poses):
    bound, matrices, offsets = assign(model, template, poses)
    for surface in model.surfaces:
        weights = surface.weights.astype(float)
        if np.any(weights < 0) or np.any(weights.sum(axis=1) <= 0):
            raise ValueError("Invalid skin weights")
        weights /= weights.sum(axis=1, keepdims=True)
        joints = np.where(weights > 0, surface.joints, 0)
        linear = np.einsum("ij,ijkl->ikl", weights, matrices[joints])
        pos = np.einsum("ijk,ik->ij", linear, surface.position)
        pos += np.einsum("ij,ijk->ik", weights, offsets[joints])
        normals = np.einsum("ijk,ik->ij", linear, surface.normal)
        bones = bound[joints[np.arange(len(joints)), weights.argmax(axis=1)]]
        yield surface, pos, normals, bones, bound[joints], weights, None


def geometry(body, poses):
    mesh = body["models"][0]
    bones = np.asarray(mesh["verticesBones"])
    points = np.array(mesh["vertices"])
    return np.einsum("ijk,ik->ij", poses[bones, :3, :3], points) + poses[bones, :3, 3], bones


def weapon(model, template, poses, body, options):
    old, bones = geometry(template.bodyparts[body], poses)
    new = np.concatenate([surface.position for surface in model.surfaces])
    # Optional signed axes describe barrel direction and top, in bind space.
    def frame(points, pair):
        if pair:
            front, top = pair
        else:
            _, middle, long = np.argsort(np.ptp(points, axis=0))
            along = points[:, long]
            heights = points[:, middle]
            ends = np.percentile(along, [5, 95])
            tail, tip = heights[along <= ends[0]], heights[along >= ends[1]]
            positive = np.ptp(tip) < np.ptp(tail)
            front = (long + 1) * (1 if positive else -1)
            muzzle = tip if positive else tail
            top = (middle + 1) * (1 if np.median(muzzle) > (heights.max()+heights.min())*.5 else -1)
        if not 1 <= abs(front) <= 3 or not 1 <= abs(top) <= 3:
            raise ValueError("Expected signed weapon axes 1..3")
        x = np.eye(3)[abs(front)-1] * np.sign(front)
        z = np.eye(3)[abs(top)-1] * np.sign(top)
        return axes(x, z)
    rotation = frame(old, options.get("targetAxes")) @ frame(new, options.get("sourceAxes")).T
    scale = np.ptp(old, axis=0).max() / np.ptp(new, axis=0).max()
    center = (old.max(axis=0) + old.min(axis=0)) * .5
    offset = center - rotation @ ((new.max(axis=0) + new.min(axis=0)) * (.5 * scale))
    if "mount" in options:
        mount = np.asarray(options["mount"], dtype=float)
        if mount.shape != (3, 4) or not np.isfinite(mount).all() or np.linalg.det(mount[:, :3]) <= 0:
            raise ValueError("Expected a positive 3x4 mount in the target bone's local space")
        if np.unique(bones).size != 1:
            raise ValueError("A local mount requires a rigid target body")
        world = poses[bones[0], :3]
        rotation = world[:, :3] @ mount[:, :3]
        offset = world[:, :3] @ mount[:, 3] + world[:, 3]
        scale = 1.0
    transform = np.column_stack((rotation * scale, offset))
    for surface in model.surfaces:
        pos = surface.position @ rotation.T * scale + offset
        # Preserve rigid parts (e.g. magazine) using nearest target vertices.
        ids = np.empty(len(pos), dtype=int)
        for i in range(0, len(pos), 256):
            delta = pos[i:i+256, None] - old
            ids[i:i+256] = np.einsum("ijk,ijk->ij", delta, delta).argmin(axis=1)
        mapping = bones[ids]
        if model.names:
            # Keep a rigid magazine together through the entire reload.
            dominant = surface.joints[np.arange(len(pos)), surface.weights.argmax(axis=1)]
            for source in np.unique(dominant):
                mask = dominant == source
                mapping[mask] = np.bincount(mapping[mask]).argmax()
        normals = surface.normal @ np.linalg.inv(rotation)
        yield surface, pos, normals, mapping, mapping[:, None], np.ones((len(pos), 1)), transform
