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
    raw: tuple[bytes, bytes, bytes] | None = None


def relative(value):
    name = value.replace("\\", "/").strip("/")
    if not name or ":" in name or any(part in ("", ".", "..") for part in name.split("/")):
        raise ValueError(f"Invalid resource name {value!r}")
    return name.lower()


def vtf_layout(data):
    """Verify the 2D DXT mip chain before publishing it to the renderer."""
    if len(data) < 80 or data[:4] != b"VTF\0":
        raise ValueError("Truncated VTF header")
    major, minor, header, width, height, flags, frames = struct.unpack_from("<IIIHHIH", data, 4)
    fmt, levels, low_format, low_w, low_h, depth = struct.unpack_from("<IBIBBH", data, 52)
    if major != 7 or minor < 2 or flags & 0x4000 or depth != 1 or fmt not in (13, 14, 15):
        return None
    if (not 80 <= header <= len(data) or not 1 <= frames <= 512 or
            not 1 <= levels <= max(width, height).bit_length() or
            not 0 < width <= 8192 or not 0 < height <= 8192 or width*height > 16777216):
        raise ValueError("Invalid VTF dimensions or frames")
    offset = header
    if minor == 2:
        if low_w and low_h:
            if low_format != 13:
                raise ValueError("Unsupported VTF thumbnail")
            offset += ((low_w+3)//4)*((low_h+3)//4)*8
    else:
        count = struct.unpack_from("<I", data, 68)[0]
        if count > 32 or header < 80 + 8*count:
            raise ValueError("Invalid VTF resource directory")
        resources = dict(struct.iter_unpack("<II", data[80:80 + 8*count]))
        offset = resources.get(0x30, 0)
    size = 0
    for level in range(levels):
        w, h = max(1, width >> level), max(1, height >> level)
        size += ((w+3)//4)*((h+3)//4)*(8 if fmt == 13 else 16)
    if offset < header or offset + frames*size > len(data) or len(data) > 128 << 20:
        raise ValueError("Invalid VTF pixel span")
    return frames


def material_settings(text, values):
    flags = int(text.lstrip().lstrip('"').lower().startswith("unlitgeneric"))
    for bit, key in enumerate(("$translucent", "$additive", "$nocull", "$alphatest", "$selfillum"), 1):
        if values.get(key) == "1":
            flags |= 1 << bit
    rate = float(values.get("animatedtextureframerate", 0))
    color = tuple(map(float, values.get("$color2", "1 1 1").strip("[] ").split()))
    if len(color) != 3 or not all(0 <= x <= 16 for x in color) or not 0 <= rate <= 480:
        raise ValueError("Invalid material tint or animation rate")
    return flags, rate, color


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

    def lighting(self, values):
        def scalar(key, default):
            value = float(values.get(key, default))
            if not 0 <= value <= 1024:
                raise ValueError(f"Invalid lighting value {key}")
            return value

        def vector(key, default):
            raw = values.get(key, default)
            channels = tuple(map(float, raw.strip("[]{} ").split()))
            if len(channels) != 3 or not all(0 <= channel <= 1024 for channel in channels):
                raise ValueError(f"Invalid lighting color {key}")
            if raw.startswith("{"):
                return tuple(channel / 255 for channel in channels)
            return channels

        def rgb_map(key):
            from SourceIO.library.utils.pylib.vtf import load_vtf_texture
            if key not in values:
                return b""
            name = relative(values[key]).removesuffix(".vtf")
            try:
                blob = self.get(f"materials/{name}.vtf")
            except FileNotFoundError:
                return b""
            w, h = struct.unpack_from("<HH", blob, 16)
            if not w or not h or w*h > 4096**2 or struct.unpack_from("<H", blob, 24)[0] != 1:
                raise ValueError(f"Invalid lighting map {name}")
            pixels, width, height, floating = load_vtf_texture(blob)
            if floating or (width, height) != (w, h):
                raise ValueError(f"Expected LDR lighting map {name}")
            return Image.frombytes("RGBA", (w, h), bytes(pixels)).convert("RGB")

        phong = values.get("$phong") == "1"
        cube = values.get("$envmap", "").lower() == "env_cubemap"
        rim = values.get("$rimlight") == "1"
        exponent = rgb_map("$phongexponenttexture") if phong else None
        warp = rgb_map("$lightwarptexture")
        if not (phong or cube or rim or warp or "$diffuseexp" in values or "$selfillumtint" in values):
            return None
        flags = 0
        for bit, key in enumerate(("$basemapalphaphongmask", "$basemapluminancephongmask",
                                   "$phongalbedotint", "$normalmapalphaenvmapmask",
                                   "$envmapfresnel", "$halflambert", "$invertphongmask")):
            if values.get(key) == "1":
                flags |= 1 << bit
        tint = vector("$envmaptint", "1 1 1") if cube else (0, 0, 0)
        params = (scalar("$phongexponent", 5), scalar("$phongboost", 1) if phong else 0,
                  scalar("$diffuseexp", 1), scalar("$rimlightexponent", 4),
                  *vector("$phongfresnelranges", "0 0.5 1"), scalar("$rimlightboost", 1) if rim else 0,
                  *vector("$phongtint", "1 1 1"), flags, *tint, scalar("$envmapfresnel", 0),
                  *vector("$selfillumtint", "1 1 1"), scalar("$phongexponentfactor", 149))
        if cube and "$envmapfresnelminmaxexp" in values and params[15] > 0:
            params = (*params[:11], flags | 128, *params[12:], *vector("$envmapfresnelminmaxexp", ""))
        return params, exponent, warp

    def material(self, name, paths):
        from SourceIO.library.utils.pylib.vtf import load_vtf_texture
        vmts = ["materials/" + relative(p + name) + ".vmt" for p in [*paths, ""]]
        material = self.first(vmts)
        for _ in range(8):
            text = re.sub(r"//[^\r\n]*", "", material.decode("latin1"))
            values = {k.lower(): a or b for k, a, b in re.findall(
                r'(?im)^\s*"?(\$\w+|animatedtextureframerate|include)"?\s+(?:"([^"]+)"|([^\s}]+))', text)}
            base = values.get("$basetexture") or values.get("$iris")
            if base:
                texture = relative(base).removesuffix(".vtf")
                data = self.get(f"materials/{texture}.vtf")
                if data[:4] != b"VTF\0" or not all(0 < x <= 8192 for x in struct.unpack_from("<HH", data, 16)):
                    raise ValueError(f"Invalid texture {texture}")
                pixels, width, height, floating = load_vtf_texture(data)
                if floating:
                    raise ValueError(f"HDR material requires an LDR diffuse map {texture}")
                image = Image.frombytes("RGBA", (width, height), bytes(pixels)).convert("RGB")
                image.info["source"] = material_settings(text, values)
                image.info["lighting"] = self.lighting(values)
                frames = vtf_layout(data)
                if frames:
                    image.info["vtf"] = data
                elif struct.unpack_from("<H", data, 24)[0] > 1:
                    raise ValueError(f"Unsupported animated texture {texture}")
                if values.get("$bumpmap"):
                    normal = relative(values["$bumpmap"]).removesuffix(".vtf")
                    try:
                        bump = self.get(f"materials/{normal}.vtf")
                    except FileNotFoundError:
                        return image
                    if vtf_layout(bump) == 1:
                        image.info["bump"] = bump
                return image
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
                 np.array(origins), surfaces, (mdl, vvd, vtx))
