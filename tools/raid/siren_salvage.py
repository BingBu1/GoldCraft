# SPDX-License-Identifier: GPL-3.0-or-later
"""Make a damaged pickup from the project's supplied monster in head-bone space."""
import math

import bmesh
import bpy
from mathutils import Matrix, Vector
import numpy as np
from PIL import Image

from cryoffear_studio import Studio


def read_siren(path):
    source = Studio.read(path)
    # The impact, teeth and neck cuts use this rig's measured local coordinates.
    if source.sha256 != '1ba158645e05c4bcd7cf0afe4da3900ec38bef8a98fe0174174ccd8733b6d1cd':
        raise ValueError('Expected the project siren_head.mdl with the matching head mesh and UVs')
    return source


def weathered_skin(texture):
    width, height = texture['width'], texture['height']
    raw = texture['pixels']
    page = Image.frombytes('P', (width, height), raw[:-768])
    page.putpalette(raw[-768:])
    # Black enamel initially has almost no diffuse response under the map light.
    rgb = np.array(page.convert('RGB'), float)
    rng = np.random.default_rng(682)
    level = rgb.mean(axis=2)
    grains = rng.normal(0, 3.0, level.shape)
    rgb = 255*(rgb/255)**.86
    rgb *= [1.04, 1, .91]
    if texture['name'] == 'gxp_head.bmp':
        enamel = level < 25
        rgb[enamel] += [24, 24, 23]
        rgb[(level > 12) & enamel] += [22, 20, 16]
        grains[enamel] *= 1.35
    else:
        rgb *= [1.15, 1.01, .98]
    result = Image.fromarray(np.uint8(np.clip(rgb+grains[..., None], 0, 255)))
    if texture['name'] == 'gxp_body.bmp':
        result = result.resize((256, 256), Image.Resampling.LANCZOS)
    return result.quantize(colors=256, method=Image.Quantize.MEDIANCUT)


def head_mesh(source, slot):
    head = source.bone_index('Bip01 Head')
    page = source.textures[slot]
    vertices, faces, uv = [], [], []
    for body in source.bodyparts:
        model = body['models'][0]
        bones = model['verticesBones']
        indices = {}
        for mesh in model['meshes']:
            if source.skins[0][mesh['skinref']] != slot:
                continue
            for tri in mesh['triangles']:
                if any(bones[v] != head for v, *_ in tri):
                    continue
                face = []
                for v, _, s, t in tri:
                    if v not in indices:
                        indices[v] = len(vertices)
                        x, y, z = model['vertices'][v]
                        # The reflection also changes Studio's clockwise winding to Blender's.
                        vertices.append((z, y, x))
                    face.append(indices[v])
                    uv.extend((s/page['width'], 1-t/page['height']))
                faces.append(face)
    mesh = bpy.data.meshes.new(page['name'])
    mesh.from_pydata(vertices, [], faces)
    mesh.uv_layers.new(name='Siren').data.foreach_set('uv', np.array(uv, np.float32))
    mesh.update()
    return mesh


def cut_and_dent(mesh):
    body = bmesh.new()
    body.from_mesh(mesh)
    # Weld the seams between the original Studio body parts before reduction.
    bmesh.ops.remove_doubles(body, verts=list(body.verts), dist=.015)
    cut = bmesh.ops.bisect_plane(body, geom=[*body.verts, *body.edges, *body.faces],
                                 plane_co=(0, 0, -1), plane_no=(0, 0, 1), clear_inner=True)
    edges = [e for e in cut['geom_cut'] if isinstance(e, bmesh.types.BMEdge) and e.is_boundary]
    bmesh.ops.holes_fill(body, edges=edges)
    for vertex in body.verts:
        x, y, z = vertex.co
        if z < 0:
            vertex.co.z += .85*math.sin(2*x-y)
        # Fold the upper horn's outer lip inward over the impact. Keep the jaw intact.
        radius = math.hypot(y-4, z-56)
        if x > 25 and radius > 13 and z > 56:
            angle = math.atan2(z-56, y-4)
            dent = max(0, 1-abs(angle-.96)/.47)*min(1, (radius-13)/4)
            vertex.co += Vector((-6.4, -3.1, -4.2))*dent
    bmesh.ops.triangulate(body, faces=list(body.faces))
    body.to_mesh(mesh)
    body.free()
    mesh.update()


def head_parts(source, collection, materials):
    pieces = []
    for index, mat in enumerate(materials):
        mesh = head_mesh(source, index)
        cut_and_dent(mesh)
        mesh.materials.append(mat)
        obj = bpy.data.objects.new(('Twin horns, jaws and loom', 'Neck and tendons')[index], mesh)
        collection.objects.link(obj)
        # Collapse on the welded surface, preserving separate UVs at island borders.
        reduction = obj.modifiers.new('Pickup detail', 'DECIMATE')
        reduction.ratio = .215 if index == 0 else .16
        reduction.use_collapse_triangulate = True
        evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
        reduced = bpy.data.meshes.new_from_object(evaluated)
        obj.modifiers.clear()
        obj.data = reduced
        bpy.data.meshes.remove(mesh)
        reduced.polygons.foreach_set('use_smooth', [True]*len(reduced.polygons))
        reduced.update()
        pieces.append(obj)

    return pieces


def broken_head(source, collection, materials):
    pieces = head_parts(source, collection, materials)
    # Rest the broken stalk and low bell against the ground. The high jaw faces out.
    pose = Matrix.Rotation(-.78, 4, 'Z') @ Matrix.Rotation(-.47, 4, 'Y')
    points = np.array([pose @ v.co for obj in pieces for v in obj.data.vertices])
    low, high = points.min(0), points.max(0)
    center = (low+high)*.5
    center[2] = low[2]
    scale = 31/(high[2]-low[2])
    for obj in pieces:
        obj.data.transform(Matrix.Scale(scale, 4) @ Matrix.Translation(-Vector(center)) @ pose)
    return (pose @ Vector((0, 0, 3)) - Vector(center))*scale
