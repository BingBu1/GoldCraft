# SPDX-License-Identifier: GPL-3.0-or-later
"""Read the default skin and body groups. Source coordinates stay in bind space."""
from dataclasses import dataclass
import re
import struct

import numpy as np
from PIL import Image


@dataclass
class Surface:
    position: np.ndarray
    normal: np.ndarray
    uv: np.ndarray
    joints: np.ndarray
    weights: np.ndarray
    triangles: np.ndarray
    image: Image.Image


@dataclass
class Model:
    names: list[str]
    parents: list[int]
    origins: np.ndarray
    surfaces: list[Surface]


def relative(value):
    name = value.replace("\\", "/").strip("/")
    if not name or ":" in name or any(part in ("", ".", "..") for part in name.split("/")):
        raise ValueError(f"Invalid resource name {value!r}")
    return name.lower()


class Files:
    def __init__(self, folder):
        from SourceIO.library.utils.pylib import VPKFile
        self.folder = folder
        self.packages = [VPKFile(str(p)) for p in sorted(folder.glob("*.vpk"))
                         if not re.search(r"_\d{3}\.vpk$", p.name, re.I)]

    def get(self, name):
        name = relative(name)
        path = self.folder / name
        if path.is_file():
            if path.stat().st_size > 128 << 20:
                raise ValueError(f"Resource too large {name}")
            return path.read_bytes()
        for package in self.packages:
            if package.check(name):
                return bytes(package.find_file(name))
        raise FileNotFoundError(name)

    def first(self, names):
        for name in names:
            try:
                return self.get(name)
            except FileNotFoundError:
                pass
        raise FileNotFoundError(", ".join(names))

    def material(self, name, paths):
        from SourceIO.library.utils.pylib.vtf import load_vtf_texture
        vmts = ["materials/" + relative(p + name) + ".vmt" for p in [*paths, ""]]
        material = self.first(vmts)
        for _ in range(8):
            text = re.sub(r"//[^\r\n]*", "", material.decode("latin1"))
            values = {k.lower(): a or b for k, a, b in re.findall(
                r'(?im)^\s*"?(\$basetexture|\$iris|include)"?\s+(?:"([^"]+)"|([^\s}]+))', text)}
            base = values.get("$basetexture") or values.get("$iris")
            if base:
                texture = relative(base).removesuffix(".vtf")
                data = self.get(f"materials/{texture}.vtf")
                if data[:4] != b"VTF\0" or not all(0 < x <= 8192 for x in struct.unpack_from("<HH", data, 16)):
                    raise ValueError(f"Invalid texture {texture}")
                pixels, width, height, floating = load_vtf_texture(data)
                if floating:
                    raise ValueError(f"HDR material requires an LDR diffuse map {texture}")
                return Image.frombytes("RGBA", (width, height), bytes(pixels)).convert("RGB")
            if "include" not in values:
                break
            material = self.get(values["include"])
        raise ValueError(f"No base texture in {name}")


def source1(folder, path, diffuse=None):
    from SourceIO.library.models.mdl.v49.mdl_file import MdlV49
    from SourceIO.library.models.mdl.v44.mdl_file import MdlV44
    from SourceIO.library.models.vtx import open_vtx
    from SourceIO.library.models.vvd import Vvd
    from SourceIO.library.utils import MemoryBuffer

    files = Files(folder)
    stem = path[:-4]
    mdl = files.get(path)
    vvd = files.get(stem + ".vvd")
    vtx = files.first([stem + suffix for suffix in (".dx90.vtx", ".vtx")])
    magic, version, checksum = struct.unpack_from("<4sI4s", mdl)
    if magic != b"IDST" or version not in range(44, 50):
        raise ValueError(f"Unsupported Source MDL {path} version {version}")
    if vvd[:4] != b"IDSV" or vvd[8:12] != checksum or vtx[16:20] != checksum:
        raise ValueError(f"MDL, VVD and VTX do not match for {path}")
    if not 0 < struct.unpack_from("<I", vvd, 12)[0] <= 8 or max(struct.unpack_from("<8I", vvd, 16)) > 1000000:
        raise ValueError(f"Invalid VVD LOD table for {path}")
    model = (MdlV49 if version == 49 else MdlV44).from_buffer(MemoryBuffer(mdl))
    topo = open_vtx(MemoryBuffer(vtx))
    vertices = Vvd.from_buffer(MemoryBuffer(vvd)).lod_data[0]
    override = Image.open(folder / relative(diffuse)).convert('RGB') if diffuse else None
    images = {}
    surfaces = []
    for part, strips in zip(model.body_parts, topo.body_parts, strict=True):
        body = part.models[0]
        if not body.vertex_count:
            continue
        lod = strips.models[0].model_lods[0]
        for mesh, group in zip(body.meshes, lod.meshes, strict=True):
            if not group.strip_groups:
                continue
            triangles = np.concatenate([strip.vertexes["original_mesh_vertex_index"].ravel()[strip.indices]
                                        for strip in group.strip_groups]).reshape(-1, 3)
            if not len(triangles):
                continue
            used, local = np.unique(triangles.ravel(), return_inverse=True)
            indices = used.astype(np.int64) + mesh.vertex_index_start
            if indices.max() >= body.vertex_count:
                raise ValueError("Mesh index exceeds the Source body")
            data = vertices[body.vertex_offset + indices]
            mat = model.materials[mesh.material_index].name
            if mat not in images:
                images[mat] = override or files.material(mat, model.materials_paths)
            surfaces.append(Surface(data["vertex"], data["normal"], data["uv"], data["bone_id"],
                                    data["weight"], local.reshape(-1, 3), images[mat]))
    origins = [-bone.pose_to_bone[:3] @ bone.pose_to_bone[3] for bone in model.bones]
    return Model([bone.name for bone in model.bones], [bone.parent_id for bone in model.bones],
                 np.array(origins), surfaces)
