# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the four original raid props in Blender, export game meshes and a packed scene.

Run in the Blender 4.3 Python module with Pillow, NumPy, --output and --studiomdl.
All dimensions are GoldSrc units. Assets and previews stay in the private build folder.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess

import bpy
from mathutils import Matrix, Vector
import numpy as np
from PIL import Image, ImageDraw

parser = argparse.ArgumentParser()
parser.add_argument('--output', type=Path, required=True)
parser.add_argument('--studiomdl', type=Path, required=True)
parser.add_argument('--render', action='store_true')
args = parser.parse_args()
out = args.output.resolve()
compiler = args.studiomdl.resolve(strict=True)
assert out.is_relative_to((Path.cwd() / 'build').resolve()) and not out.exists()
out.mkdir()
models = out / 'models/goldcraft/raid'
models.mkdir(parents=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
tau = math.tau
steel, carbon, brass, ivory, copper, vent, warning, grip = range(8)
violet, ice, gold, ember, quartz, plasma, honey, coil = range(8, 16)
pigments = ['55647b','212937','cb9146','dcd9cc','a45331','333947','e7a93b','292634',
            'a546ee','31ecef','ffac29','ff5328','ffdafa','ceffff','fff7ac','63a8bd']
# Each panel has its own bevel, recessed seam and directional brush marks.
size = 128
sheet = Image.new('RGB', (size*4, size*4))
rng = np.random.default_rng(163)
y, x = np.mgrid[:size, :size]
edge = np.minimum.reduce([x,y,size-x-1,size-y-1])
for i, pigment in enumerate(pigments):
    base = np.array(list(bytes.fromhex(pigment)), dtype=float)
    if i < 8:
        light = .88 + .16*np.cos(x*.04-1) + .09*np.sin(y*.11) + .11*(x-y)/size
        light += .04*rng.normal(size=(size, 1)) + rng.normal(0, .035, x.shape)
        light[edge < 4] *= .5
        light[(edge == 4) | (edge == 5)] += .48
        light[edge == 7] *= .56
        if i == vent:
            light[(y%16 < 8) & (edge > 12)] *= .24
            light[(y%16 == 8) & (edge > 12)] += .55
        if i == warning:
            light[((x+y*2)%54 < 24) & (edge>6)] *= .16
        if i == grip:
            light[(x+y)%11 < 3] *= .56
            light[(x-y)%11 < 3] += .12
        image = Image.fromarray(np.clip(light[..., None]*base, 0, 255).astype('uint8'))
        brush = ImageDraw.Draw(image)
        for _ in range(32):
            u,v = rng.integers(6, 122, 2)
            tint = tuple(int(c) for c in np.minimum(255, base*rng.uniform(.48,1.38)))
            brush.line((u,v,u+int(rng.integers(2,14)),v-1), tint)
        if i in (steel, ivory, copper):
            for u in (14, 113):
                for v in (14, 113):
                    brush.ellipse((u-3,v-3,u+3,v+3), fill='#232734',outline='#a69889')
            brush.line((28,17,86,17,96,27,113,27), '#3b3c42', 2)
            brush.line((28,18,86,18,96,28,113,28), '#bbc3cb')
            for u in (23,29,35):
                brush.line((u,109,u+4,100), '#323948', 3)
    else:
        light = .63 + .42*np.sin(x*math.pi/size) + .09*np.cos(y*.2+x*.11)
        light += .22*np.exp(-((x-51)/6)**2)
        light[edge < 5] *= .48
        rgb = base*light[...,None] + 86*np.exp(-((x-54)/17)**2)[...,None]
        image = Image.fromarray(np.clip(rgb,0,255).astype('uint8'))
    sheet.paste(image, ((i%4)*size, (i//4)*size))
atlas = sheet.quantize(colors=256, method=Image.Quantize.MEDIANCUT)
atlas.save(out/'forge.bmp')
texture = bpy.data.images.load(str(out/'forge.bmp'))
texture.pack()
materials = []
for label, strength, metallic, rough in [('Anodized alloy',0,.58,.34),('Arc glass',2.3,.15,.21)]:
    mat = bpy.data.materials.new(label)
    mat.use_nodes = True
    tree = mat.node_tree
    surface = tree.nodes.get('Principled BSDF')
    tex = tree.nodes.new('ShaderNodeTexImage')
    tex.image = texture
    tree.links.new(tex.outputs['Color'],surface.inputs['Base Color'])
    tree.links.new(tex.outputs['Color'],surface.inputs['Emission Color'])
    surface.inputs['Emission Strength'].default_value = strength
    surface.inputs['Metallic'].default_value = metallic
    surface.inputs['Roughness'].default_value = rough
    materials.append(mat)

def zturn(angle):
    return Matrix.Rotation(angle, 4, 'Z')

def shift(x, y, z):
    return Matrix.Translation((x,y,z))

def part(label, verts, polygons, tiles, transform):
    mesh = bpy.data.meshes.new(label)
    mesh.from_pydata(verts, [], polygons)
    mesh.update()
    obj = bpy.data.objects.new(label, mesh)
    collection.objects.link(obj)
    obj.matrix_world = transform
    for mat in materials:
        mesh.materials.append(mat)
    uv = mesh.uv_layers.new(name='Atlas')
    for face, tile in zip(mesh.polygons, tiles, strict=True):
        face.material_index = int(tile>=8)
        if len(face.loop_indices) <= 4:
            local = [(0,1),(1,1),(1,0),(0,0)]
        else:
            local = [(.5+.5*math.cos(j*tau/len(face.vertices)),.5+.5*math.sin(j*tau/len(face.vertices)))
                     for j in range(len(face.vertices))]
        for idx, (u,v) in zip(face.loop_indices, local):
            uv.data[idx].uv = ((tile%4+.018+.964*u)/4, 1-(tile//4+.018+.964*v)/4)
    return obj

def lathe(label, profile, n, transform=Matrix.Identity(4), closed=False, start=0):
    # Profile triples are radius, height, and the finish on the next band.
    vertices = [(r*math.cos(tau*j/n+start), r*math.sin(tau*j/n+start), h)
                for r,h,_ in profile for j in range(n)]
    faces, tiles = [], []
    for i, (_,_,tile) in enumerate(profile):
        if not closed and i==len(profile)-1:
            break
        a, b = i*n, (i+1)%len(profile)*n
        for j in range(n):
            k = (j+1)%n
            faces.append((a+j,a+k,b+k,b+j))
            tiles.append(tile)
    if not closed:
        faces.extend([tuple(reversed(range(n))),tuple(range(len(vertices)-n,len(vertices)))])
        tiles.extend([profile[0][-1],profile[-1][-1]])
    part(label,vertices,faces,tiles,transform)

def rim(label, z, r, depth, band, finish, transform=Matrix.Identity(4), segments=20):
    lathe(label, [(r,z,finish),(r,z+depth,finish),(r-band,z+depth,finish),(r-band,z,finish)],
          segments,transform,True)

def blade(label, rows, finish, transform, edge=brass):
    # Radial cross sections, ordered bottom to top. The exposed side faces +X.
    verts, faces, tiles = [], [], []
    for i,(z,inner,outer,half) in enumerate(rows):
        verts.extend([(inner,-half,z),(outer,-half,z),(outer,half,z),(inner,half,z)])
        if not i:
            continue
        for j in range(4):
            a, b = (i-1)*4+j,(i-1)*4+(j+1)%4
            faces.append((a,b,b+4,a+4))
            tiles.append(finish if j==1 else edge)
    end = len(verts)-4
    faces.extend([(3,2,1,0),tuple(range(end,end+4))])
    part(label,verts,faces,tiles+[carbon,edge],transform)

def crystal(label, z, r, half, color, shine, transform=Matrix.Identity(4)):
    lathe(label,[(.22,z-half,color),(r,z-.15*half,shine),(r*.9,z+.2*half,color),
                 (.2,z+half,shine)],6,transform)

def obelisk():
    lathe('Impact anchor',[(18,0,carbon),(20,2,steel),(18,5,brass),(17,6,carbon),
          (13,9,violet),(13,11,steel),(8,16,brass),(6,18,violet)],8,start=tau/16)
    crystal('Resonant shard',44,7.2,22,violet,quartz)
    rim('Pulse seal',28,10,1.4,1.6,quartz)
    rim('Upper pulse',59,9,1,1,violet)
    for i in range(4):
        axis = zturn(i*tau/4)
        blade('Foot',[(0,13,23,4),(3,13,23,4),(10,10,17,3),(13,10,13,2)],steel,axis,carbon)
        blade('Foot inlay',[(2,22.8,23.3,2),(3,22.8,23.3,2),(8,18,19,1.7)],violet,axis,violet)
        blade('Split spire',[(8,9,14,5),(24,10,18,5.4),(49,11,15,4),
              (61,9,14,3.6),(82,4,5,.42)],carbon,axis,steel)
        blade('Gilded rail',[(16,16,16.6,3),(24,17.8,18.6,3.6),(48,15,15.8,2.6),
              (60,14,14.6,2.1),(75,7.2,8,.36)],brass,axis,copper)
        blade('Induction path',[(20,17.4,18,1.1),(24,18.5,19,1.5),(49,15.6,16.1,1),
              (60,14.4,14.9,.76),(70,10,10.6,.3)],violet,axis,quartz)
        for z in (28,32,36):
            blade('Capacitor',[(z,15,18.7,3.8),(z+1.6,15,18.2,3.8)],carbon,axis,brass)
        blade('Crown tooth',[(58,11,15,2),(64,12,17,1.8),(71,14,15,.3)],ivory,axis,brass)
        crystal('Suspended seal',45,2.5,5,violet,quartz,axis@zturn(tau/8)@shift(14,0,0))

def purifier():
    crystal('Plasma heart',0,8,11,ice,plasma)
    for sign in (-1,1):
        tr = Matrix.Rotation(math.pi if sign<0 else 0,4,'X')
        lathe('Focusing coil',[(5,9,ice),(7,10,brass),(9,12,ivory),(7,14,carbon),
              (5,15,ice),(4,15.6,plasma)],12,tr)
        rim('Coil tracer',11,9.25,.85,1,ice,tr,12)
    for i in range(3):
        axis = zturn(i*tau/3)@Matrix.Rotation(math.radians(36),4,'Y')
        r = 14+i*2.7
        rim('Gyroscope',-1,r,2,1.55,ivory if i!=1 else brass,axis,24)
        rim('Polarized edge',-.46,r+.24,.92,.65,ice,axis,24)
        for j in (0,1):
            side = axis@zturn(j*math.pi)
            blade('Bearing', [(-3,r-1,r+.4,1.5),(-1,r-2,r+2,3),(1,r-2,r+2,3),
                  (3,r-1,r+.4,1.5)],steel,side,brass)
            blade('Indicator',[(-1,r+1.9,r+2.3,1.7),(1,r+1.9,r+2.3,1.7)],plasma,side,ice)
    rim('Energy equator',-.4,10,.8,1.2,plasma)

def altar():
    lathe('Contract dais',[(24,0,carbon),(25,2,brass),(24,4,steel),(21,6,carbon),
          (19,7,ember),(19,8,brass),(14,11,vent),(12,20,copper),(17,24,steel),
          (19,25,brass),(19,28,carbon),(17,30,brass),(12,30,gold)],12)
    rim('Engraved circle',30,14,1,1,gold)
    rim('Inner ward',30,9,.75,1,honey)
    for i in range(6):
        axis = zturn(i*tau/6)
        blade('Inset panel',[(6,16,21,4),(8,15,20,4),(17,11,16,3),
              (24,12,19,4),(28,16,20,4)],copper,axis,carbon)
        blade('Gilt lock',[(10,17,19.5,2),(17,15,16.6,2.3),(22,17,19,2)],brass,axis,brass)
        crystal('Ruby latch',17,1.9,4,ember,gold,axis@shift(17.2,0,0))
        if i%2:
            continue
        blade('Offering claw',[(24,16,21,3.8),(30,17,23,3),(40,17,20,1.8),
              (45,15,16,.5)],brass,axis,steel)
        blade('Beacon',[(28,21,23,1.5),(30,22,23.7,1.7),(40,19,20.6,.4)],gold,axis,ember)
    # A hovering octahedral die with contrasting facets.
    lathe('Fate die',[(.3,34,gold),(10.2,45,honey),(.3,56,brass)],4,start=tau/8)
    rim('Die orbit',44,13,.8,1,gold,Matrix.Translation((0,0,45))@
        Matrix.Rotation(.49,4,'X')@Matrix.Translation((0,0,-45)))

def emitter():
    axis = shift(0,0,12)@Matrix.Rotation(math.pi/2,4,'Y')
    lathe('Driver',[(4,-14,steel),(6,-13,vent),(6,-8,copper),(7,-6,warning),
          (7,-3,carbon),(5,-2,steel),(5,2,ivory),(10,12,brass),(11,13,carbon),
          (11,15,steel),(9.8,15,copper),(9.8,13,carbon),(4,3,grip),(3.2,5,ember),
          (2.4,7,gold)],16,axis)
    rim('Horn rim',14,11.2,1.4,1.2,warning,axis,16)
    rim('Choke',-.7,5.4,1,1,ember,axis,16)
    rim('Field coil',-10,6.5,1,1,brass,axis,16)
    for i in range(8):
        tr = axis@zturn(tau*i/8)
        blade('Radiator fin',[(-13,5,6.5,.6),(-10,5,7,.65),(-7,5,7,.65)],steel,tr,carbon)
        if i not in (1,2):
            blade('Bell rib',[(2,4,5.5,.46),(12,9.5,10.4,.5)],brass,tr,carbon)
    for i in (-1,1):
        tr = shift(-6,i*6,0)
        blade('Yoke',[(0,-4,3,1),(3,-5,4,1),(12,-3,3,1),(15,-2,2,1)],copper,tr,steel)
        pivot = shift(-6,i*7,12)@Matrix.Rotation(-i*math.pi/2,4,'X')
        lathe('Pivot',[(3,0,brass),(3,1,carbon),(2,1.5,ember)],8,pivot)
    blade('Rubber grip',[(0,-10,0,5.7),(2,-10,0,5.7)],grip,Matrix.Identity(4),carbon)
    for i in range(3):
        blade('Fractured edge',[(13,10,11,.7),(16.5+i*.65,10,11,.3)],
              copper,axis@zturn(1.12+.2*i),steel)


skeleton = 'version 1\nnodes\n0 "root" -1\nend\nskeleton\ntime 0\n0 0 0 0 0 0 0\n'
(out/'idle.smd').write_text(skeleton+'time 1\n0 0 0 0 0 0 0\nend\n', encoding='ascii')
assets = []
def export(name):
    bpy.context.view_layer.update()
    rows = [skeleton+'end\ntriangles']
    xyz = []
    for obj in collection.objects:
        mesh = obj.data
        mesh.calc_loop_triangles()
        for tri in mesh.loop_triangles:
            rows.append('forge.bmp')
            normal = obj.matrix_world.to_3x3() @ tri.normal
            for loop in tri.loops:
                pt = obj.matrix_world @ mesh.vertices[mesh.loops[loop].vertex_index].co
                xyz.append(tuple(pt))
                uv = mesh.uv_layers.active.data[loop].uv
                rows.append('0 '+' '.join(f'{x:.6f}' for x in (*pt,*normal,*uv)))
    low, high = np.min(xyz,axis=0),np.max(xyz,axis=0)
    bounds = ' '.join(f'{x:.3f}' for x in (*low,*high))
    (out/'mesh.smd').write_text('\n'.join(rows+['end\n']),encoding='ascii')
    qc = (f'$modelname "{name}.mdl"\n$cd "."\n$origin 0 0 0 -90\n'
          f'$bbox {bounds}\n$cbox {bounds}\n$body "artifact" "mesh"\n'
          '$sequence "idle" "idle" fps 15 loop\n')
    (out/'asset.qc').write_text(qc,encoding='ascii')
    result = subprocess.run([str(compiler),'-a','0.25','asset.qc'], cwd=out, timeout=45,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            creationflags=0x08004000 if os.name=='nt' else 0)
    binary = out/(name+'.mdl')
    if result.returncode or not binary.exists():
        raise RuntimeError(result.stdout.decode('latin1')[-1200:])
    raw = binary.read_bytes()
    assert raw[:8]==b'IDST\x0a\0\0\0' and struct.unpack_from('<I',raw,72)[0]==len(raw)
    count, table = struct.unpack_from('<ii',raw,180)
    # StudioMDL crops unused atlas borders per model.
    width,height = struct.unpack_from('<ii',raw,table+68)
    assert count==1 and 256 <= width <= 512 and 256 <= height <= 512
    body = struct.unpack_from('<i',raw,208)[0]
    model = struct.unpack_from('<i',raw,body+72)[0]
    meshes,offset,verts,_,positions = struct.unpack_from('<5i',raw,model+72)
    assert 0 < verts <= 2048 and meshes == 1
    points = np.frombuffer(raw,dtype='<f4',count=verts*3,offset=positions).reshape(-1,3)
    assert np.isfinite(points).all() and np.allclose(points.min(0),low,atol=.12)
    assert np.allclose(points.max(0),high,atol=.12)
    triangles = struct.unpack_from('<i',raw,offset)[0]
    assert triangles==len(xyz)//3
    target = models/binary.name
    binary.replace(target)
    assets.append(dict(file=target.relative_to(out).as_posix(),source=target.relative_to(Path.cwd()).as_posix(),
                       sha256=hashlib.sha256(raw).hexdigest(),bytes=len(raw),triangles=triangles,
                       vertices=verts,bounds=bounds))
    print(name,verts,triangles,bounds,flush=True)

def aim(obj, at):
    obj.rotation_euler = (Vector(at)-obj.location).to_track_quat('-Z','Y').to_euler()

for name,make,xpos,zpos in [('obelisk',obelisk,-87,0),('purifier',purifier,-29,27),
                            ('altar',altar,32,0),('emitter',emitter,90,1)]:
    collection = bpy.data.collections.new(name)
    scene.collection.children.link(collection)
    make()
    export(name)
    for obj in collection.objects:
        obj.location += Vector((xpos,0,zpos))
        bevel = obj.modifiers.new('Presentation edge bevel','BEVEL')
        bevel.width = .16
        bevel.segments = 2
        bevel.limit_method = 'ANGLE'
        bevel.harden_normals = True
        obj.modifiers.new('Face weights','WEIGHTED_NORMAL')
for tmp in ['asset.qc','mesh.smd','idle.smd']:
    (out/tmp).unlink()
(out/'media.json').write_text(json.dumps(dict(verified=True,blender=bpy.app.version_string,
                                         items=assets),indent=2),encoding='utf8')
bpy.ops.object.camera_add(location=(72,-330,158))
camera = bpy.context.object
camera.data.type = 'ORTHO'
camera.data.ortho_scale = 241
aim(camera, (0,0,30))
scene.camera = camera
scene.world = bpy.data.worlds.new('Foundry')
scene.world.color = (.09,.12,.16)
for location,color,energy,span in [((-55,-100,148),(1,.83,.7),395000,95),
                                    ((70,-44,60),(.53,.72,1),120000,82),
                                    ((-36,65,83),(.58,.78,1),465000,64)]:
    bpy.ops.object.light_add(type='AREA',location=location)
    light = bpy.context.object
    light.data.energy = energy
    light.data.size = span
    light.data.color = color
    aim(light,(0,0,25))
bpy.ops.mesh.primitive_plane_add(size=1700,location=(0,0,-.1))
ground = bpy.data.materials.new('Gunmetal')
ground.diffuse_color = (.031,.046,.064,1)
bpy.context.object.data.materials.append(ground)
scene.render.engine = 'CYCLES'
scene.cycles.samples = 12
scene.cycles.max_bounces = 3
scene.cycles.use_denoising = True
scene.render.threads_mode = 'FIXED'
scene.render.threads = 4
scene.render.resolution_x = 1920
scene.render.resolution_y = 980
scene.render.resolution_percentage = 100
scene.render.filepath = str(out/'lineup.png')
bpy.ops.wm.save_as_mainfile(filepath=str(out/'raid.blend'),compress=True)
if args.render:
    bpy.ops.render.render(write_still=True)
