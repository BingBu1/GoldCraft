# SPDX-License-Identifier: GPL-3.0-or-later
"""Read the binary glTF produced by the pinned Source 2 Viewer CLI."""
from io import BytesIO
import json
from pathlib import Path
import struct
import subprocess
import tempfile

import numpy as np
from PIL import Image

from source1 import Model, Surface, relative


def decode(data, folder, options, output_dir=None):
    magic, version, length, size, kind = struct.unpack_from("<4s4I", data)
    if magic != b"glTF" or version != 2 or length != len(data) or kind != 0x4e4f534a:
        raise ValueError("Invalid binary glTF")
    doc = json.loads(data[20:20+size])
    payload = memoryview(data)[28+size:]

    def view(index):
        header = doc["bufferViews"][index]
        start = header.get("byteOffset", 0)
        return payload[start:start+header["byteLength"]], header.get("byteStride")

    def array(index):
        item = doc["accessors"][index]
        dtype = np.dtype({5121: "u1", 5123: "<u2", 5125: "<u4", 5126: "<f4"}[item["componentType"]])
        cols = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[item["type"]]
        raw, stride = view(item["bufferView"])
        values = np.ndarray((item["count"], cols), dtype, raw, item.get("byteOffset", 0),
                            (stride or cols*dtype.itemsize, dtype.itemsize))
        if item.get("normalized"):
            return values.astype(float) / np.iinfo(dtype).max
        return values

    def texture(primitive):
        if "diffuse" in options:
            return Image.open(folder / relative(options["diffuse"])).convert("RGB")
        if "material" not in primitive:
            raise ValueError("Missing CS2 material. Supply compiled VMAT and VTEX dependencies or diffuse.")
        material = doc["materials"][primitive["material"]]
        slot = material.get("pbrMetallicRoughness", {}).get("baseColorTexture")
        if not slot:
            raise ValueError(f"Missing CS2 base color in {material.get('name')}")
        image = doc["images"][doc["textures"][slot["index"]]["source"]]
        pixels = (output_dir / relative(image["uri"]) if "uri" in image
                  else BytesIO(view(image["bufferView"])[0]))
        return Image.open(pixels).convert("RGB")

    names, parents, origins = [], [], []
    nodes = doc["nodes"]
    if doc.get("skins"):
        skin = doc["skins"][0]
        joints = skin["joints"]
        names = [nodes[index]["name"] for index in joints]
        by_node = {node: i for i, node in enumerate(joints)}
        parent = {child: index for index, node in enumerate(nodes) for child in node.get("children", [])}
        parents = [by_node.get(parent.get(index), -1) for index in joints]
        inverse = array(skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
        origins = np.linalg.inv(inverse)[:, :3, 3]
    surfaces = []
    for node in nodes:
        if "mesh" not in node:
            continue
        mesh = doc["meshes"][node["mesh"]]
        name = mesh.get("name", "")
        if "meshes" in options:
            if name not in options["meshes"]:
                continue
        elif "firstperson" in name.lower() or name.endswith(".defusekit"):
            continue
        if node.get("skin", 0) != 0:
            raise ValueError("Multiple CS2 rigs require an explicit mesh selection")
        for primitive in mesh["primitives"]:
            attr = primitive["attributes"]
            positions = array(attr["POSITION"])
            indices = array(primitive["indices"]).reshape(-1, 3)
            if "JOINTS_0" in attr:
                bones, weights = array(attr["JOINTS_0"]), array(attr["WEIGHTS_0"])
            else:
                bones = np.zeros((len(positions), 1), dtype=int)
                weights = np.ones_like(bones)
            surfaces.append(Surface(positions, array(attr["NORMAL"]), array(attr["TEXCOORD_0"]),
                                    bones, weights, indices, texture(primitive)))
    return Model(names, parents, origins, surfaces)


def source2(folder, path, options, tool, scratch):
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        output = Path(tmp) / "model.glb"
        game = Path(tmp) / "gameinfo.gi"
        game.write_text('GameInfo { FileSystem { SearchPaths { Game "' + folder.as_posix() + '" } } }', encoding="utf8")
        args = [tool, "--game", game, "-i", folder / path, "-o", output, "--gltf_export_format", "glb",
                "--gltf_export_materials"]
        run = subprocess.run(args, cwd=tmp, capture_output=True, timeout=180,
                             creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            run.check_returncode()
            return decode(output.read_bytes(), folder, options, output.parent)
        except Exception as error:
            log = (run.stdout + run.stderr).decode("utf8", "replace")
            raise ValueError(f"{path}: {error}\n{log[-2000:]}") from error
