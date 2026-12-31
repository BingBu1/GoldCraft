# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the raid field equipment and a broken siren head in Blender 4.3.

Run with bpy, Pillow and NumPy from the project root. All dimensions use GoldSrc
units. The packed scene, local source artwork and Studio models stay under build.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys

import bpy
from mathutils import Matrix, Vector
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from cryoffear_studio import Studio
from raid.field_atlas import field_sheet, uv_patch
from raid.siren_salvage import broken_head, head_parts, read_siren, weathered_skin
from raid import siren_weapon as weapon


parser = argparse.ArgumentParser()
parser.add_argument('--output', type=Path, required=True)
parser.add_argument('--studiomdl', type=Path, required=True)
parser.add_argument('--siren', type=Path,
                    default=Path('sandbox/cs-server/Half-Life/cstrike/models/siren_head/siren_head.mdl'))
parser.add_argument('--hands', type=Path, default=Path('sandbox/cs-server/Half-Life/cstrike/models'))
parser.add_argument('--hud', type=Path, help='Current target server models/csol/hud_v8.json')
parser.add_argument('--render', action='store_true')
args = parser.parse_args()
out = args.output.resolve()
compiler = args.studiomdl.resolve(strict=True)
siren = read_siren(args.siren)
if not out.is_relative_to((Path.cwd() / 'build').resolve()) or out.exists():
    parser.error('Choose a new output directory below build')
out.mkdir()
models = out / 'models/goldcraft/raid'
models.mkdir(parents=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
identity = Matrix.Identity(4)


def diffuse(name, bitmap):
    path = out / name
    bitmap.save(path)
    texture = bpy.data.images.load(str(path))
    texture.pack()
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    tree = mat.node_tree
    surface = tree.nodes.get('Principled BSDF')
    node = tree.nodes.new('ShaderNodeTexImage')
    node.image = texture
    tree.links.new(node.outputs['Color'], surface.inputs['Base Color'])
    surface.inputs['Specular IOR Level'].default_value = .1
    surface.inputs['Roughness'].default_value = .87
    return mat


field = diffuse('field.bmp', field_sheet())


def shift(x, y, z):
    return Matrix.Translation((x, y, z))


def turn(degrees, axis='Z'):
    return Matrix.Rotation(math.radians(degrees), 4, axis)


def part(label, points, sides, transform):
    mesh = bpy.data.meshes.new(label)
    mesh.from_pydata(points, [], [face for face, _, _ in sides])
    mesh.materials.append(field)
    uv = mesh.uv_layers.new(name='Diffuse')
    for face, (_, finish, mapping) in zip(mesh.polygons, sides, strict=True):
        for index, (u, v) in zip(face.loop_indices, mapping, strict=True):
            uv.data[index].uv = uv_patch(finish, u, v)
    mesh.update()
    obj = bpy.data.objects.new(label, mesh)
    collection.objects.link(obj)
    obj.matrix_world = transform
    return obj


quad = [(0, 0), (1, 0), (1, 1), (0, 1)]


def housing(label, rows, finish, transform=identity, *, top=None):
    """Tapered rectangular cross sections ordered by height. Dimensions are full widths."""
    points, faces = [], []
    for i, (z, width, depth, bevel) in enumerate(rows):
        x, y = width/2, depth/2
        outline = [(-x+bevel,-y), (x-bevel,-y), (x,-y+bevel), (x,y-bevel),
                   (x-bevel,y), (-x+bevel,y), (-x,y-bevel), (-x,-y+bevel)]
        points.extend((a, b, z) for a, b in outline)
        if i:
            for j in range(8):
                a, b = (i-1)*8+j, (i-1)*8+(j+1)%8
                tile = 'steel' if j % 2 else finish
                faces.append(((a,b,b+8,a+8), tile, quad))
        if i == 0 or i == len(rows)-1:
            indices = tuple(range(i*8, i*8+8))
            uv = [(.5+a/width, .5+b/depth) for a,b in outline]
            if i == 0:
                faces.append((indices[::-1], finish, uv[::-1]))
            else:
                faces.append((indices, top or finish, uv))
    return part(label, points, faces, transform)


def box(label, center, dimensions, finish, transform=identity, *, front=None, top=None):
    x, y, z = (value/2 for value in dimensions)
    points = [(i*x, j*y, k*z) for k in (-1,1) for i,j in [(-1,-1),(1,-1),(1,1),(-1,1)]]
    sides = [((3,2,1,0), finish, quad), ((4,5,6,7), top or finish, quad)]
    for a in range(4):
        b = (a+1)%4
        sides.append(((a,b,b+4,a+4), (front or finish) if a == 0 else finish, quad))
    return part(label, points, sides, transform @ shift(*center))


def sweep(label, rings, finish, transform, cap, repeats=1):
    n = len(rings[0])
    sides = []
    for i in range(len(rings)-1):
        for j in range(n):
            a, b = i*n+j, i*n+(j+1)%n
            u = ((j*repeats) % n)/n
            end = u+repeats/n
            uv = [(u,0), (end,0), (end,1), (u,1)]
            sides.append(((a,b,b+n,a+n), finish, uv))
    base = (len(rings)-1)*n
    polar = [(.5+.5*math.cos(math.tau*j/n), .5+.5*math.sin(math.tau*j/n)) for j in range(n)]
    sides.append((tuple(reversed(range(n))), finish, polar[::-1]))
    sides.append((tuple(range(base,base+n)), cap or finish, polar))
    return part(label, [p for ring in rings for p in ring], sides, transform)


def drum(label, bottom, top, radius, finish, transform=identity, *, n=12, cap=None, repeats=1):
    rings = [[(radius*math.cos(math.tau*j/n), radius*math.sin(math.tau*j/n), z)
              for j in range(n)] for z in (bottom, top)]
    return sweep(label, rings, finish, transform, cap, repeats)


def cable(label, path, radius, finish, transform=identity, *, n=6):
    points = [Vector(p) for p in path]
    rings = []
    normal = None
    for i, center in enumerate(points):
        direction = (points[min(i+1, len(points)-1)]-points[max(0,i-1)]).normalized()
        if normal is None:
            normal = direction.orthogonal().normalized()
        side = direction.cross(normal).normalized()
        normal = side.cross(direction).normalized()
        rings.append([center + radius*(normal*math.cos(math.tau*j/n)+side*math.sin(math.tau*j/n))
                      for j in range(n)])
    return sweep(label, rings, finish, transform, None)


def obelisk():
    # Armoured mast inside the existing 30 x 30 x 81 breakable hull.
    housing('Impact shoe', [(0,29.2,29.2,4), (3,29.2,29.2,4), (5,27,27,3)], 'steel', top='band')
    housing('Power unit', [(4.8,26,26,3), (21,26,26,3)], 'olive')
    housing('Shock collar', [(20.5,28,28,4), (23,28,28,4)], 'band')
    housing('Mast', [(22,20,20,3), (57,15,15,2), (67,14,14,2)], 'steel')
    housing('Top box', [(64,17,17,2), (72,15,15,2)], 'olive')
    housing('Head armour', [(72,16,16,2), (76,10,10,1)], 'steel', top='band')
    drum('Ceramic neck', 75.8, 78.5, 3.8, 'rubber')
    drum('Signal cap', 78.4, 80.6, 3, 'coil', repeats=4)
    drum('Cap protector', 80.5, 81, 3.2, 'band')

    for angle in range(0, 360, 90):
        side = turn(angle)
        box('Skid', (0,-13.6,2.1), (19,2.8,3.6), 'steel', side, front='tape')
        box('Cooling fins', (0,-13.12,10), (16,.65,7), 'steel', side, front='grille')
        box('High voltage', (0,-13.25,17), (6.4,.72,6.4), 'steel', side, front='voltage')
        box('Riser guard', (0,-13.1,21.8), (18,1.9,1.95), 'steel', side, front='band')
        # A recessed vertical field tube is visible from every approach.
        slope = side @ shift(0,-8.92,44.2) @ turn(-3.85,'X')
        box('Ballast', (0,0,0), (10,2.1,40.5), 'rubber', slope)
        box('Emitter strip', (0,-1.09,0), (4.9,1,36), 'steel', slope, front='coil')
        for x in (-3.99, 3.99):
            box('Receiver rail', (x,-1,0), (2.14,1.85,39.5), 'steel', slope, front='rail')
        for z in (-15, -12.5, 12.5, 15):
            box('Insulator', (0,-1.83,z), (6.3,.75,.9), 'band', slope)
        box('Shield plate', (0,-1.8,0), (10,.94,8.2), 'steel', slope, front='shield')
        box('Upper warning', (0,-8.8,65.1), (11,1.4,2.1), 'steel', side, front='tape')
        box('Cap vents', (0,-8,69.3), (9,1.3,4.5), 'band', side, front='grille')
        corner = side @ turn(45)
        box('Reinforced corner', (0,-15.7,13), (4.4,2.9,17), 'steel', corner, front='rail')
        cable('Supply hose', [(0,-14,14), (0,-18,16), (0,-18.8,23), (0,-17,31), (0,-11,36)],
              1.18, 'rubber', corner, n=8)
        box('Upper brace', (0,0,0), (3.8,2.3,37), 'steel',
            corner @ shift(0,-11.4,47) @ turn(-5,'X'), front='rail')
        for z in (18.2, 21.7, 25.2):
            drum('Cable ferrule', z, z+1, 1.5, 'band', corner @ shift(0,-18.45,0), n=8)


def purifier():
    # Portable work light. The floor is 21 units below the drop trace's safe centre.
    housing('Rubber battery foot', [(-21,23,18,2.5), (-19,23,18,2.5)], 'rubber')
    housing('Battery', [(-19,22,17,2), (-11,22,17,2)], 'paint')
    housing('Shock gasket', [(-11.3,22.6,17.7,2), (-10.2,22.6,17.7,2)], 'steel')
    drum('Lower socket', -10.3, -8.7, 8.45, 'band', n=16)
    drum('Reflector', -8.8, -7.6, 7.6, 'conduit', n=16)
    drum('Frosted UV glass', -7.7, 8, 6.45, 'beacon', n=16, repeats=4)
    for z in (-5.8, 5.9):
        drum('Lamp seal', z, z+.65, 6.73, 'band', n=16)
    drum('Vent cap', 7.7, 10, 8.45, 'band', n=16, repeats=4)
    drum('Reflector hood', 9.9, 11.5, 8.2, 'paint', n=16, cap='grille')
    for angle in range(0, 360, 45):
        drum('Glass guard', -9, 8, .39, 'steel', turn(angle+22.5) @ shift(0,-7.35,0), n=6)
    for angle in (0, 180):
        side = turn(angle)
        box('Medic badge', (0,-8.65,-15.2), (7,.68,7), 'band', side, front='emblem')
        box('Charge gauge', (-6.45,-8.62,-15.1), (4.3,.62,5.7), 'steel', side, front='relays')
        box('Toggle housing', (6.45,-8.55,-15.1), (3.9,.87,5.6), 'steel', side)
        drum('Selector switch', 0, 1, 1.52, 'rubber', side @ shift(6.45,-8.9,-15) @ turn(90,'X'), cap='red')
        bracket = side @ turn(90)
        box('Side vents', (0,-11,-15), (10.5,.48,5.7), 'steel', bracket, front='grille')
        box('Carrying strap', (0,-9.7,-.4), (4.1,1.85,21.8), 'steel', bracket, front='rail')
        for z in (-7.8, 8.9):
            drum('Bolted trunnion', 0, 4.2, 2.1, 'paint', bracket @ shift(0,-7.2,z) @ turn(90,'X'),
                 n=8, cap='band')
            drum('Retaining bolt', 0, .72, .93, 'steel', bracket @ shift(0,-11.3,z) @ turn(90,'X'), n=6)
    cable('Carry handle', [(-9.8,0,8.8), (-9.8,0,13), (-7.4,0,15.6),
                            (7.4,0,15.6), (9.8,0,13), (9.8,0,8.8)], .91, 'band', n=8)
    drum('Grip', -6.2, 6.2, 1.39, 'rubber', shift(0,0,15.6) @ turn(90,'Y'))


def altar():
    # An opened, field-wired betting terminal on a reinforced ammunition case.
    box('Shipping case', (0,0,11), (42,28,19), 'timber')
    for z in (2.1, 20):
        box('Reinforcing batten', (0,0,z), (44,30,3.1), 'olive')
    for angle in (0, 180):
        side = turn(angle)
        box('Ammo stencil', (0,-14.2,11), (18,.7,10.3), 'olive', side, front='labels')
        box('Steel strap', (15.5,0,11), (3.3,30.45,22), 'steel', side, front='rail')
        for x in (-15.5, 15.5):
            box('Transit latch', (x,-15.5,16.5), (3.8,1.1,5), 'band', side, front='latch')
        end = side @ turn(90)
        box('Lift plate', (0,-21,11), (15,.92,9), 'olive', end)
        cable('Case handle', [(-5,-21,12),(-5,-23.5,11),(-4,-24,9),
                              (4,-24,9),(5,-23.5,11),(5,-21,12)], .63, 'band', end)
    housing('Control case', [(21,43,29,2), (28,43,29,2)], 'olive', top='rubber')
    housing('Lid seal', [(27.5,43.5,29.5,2), (28.8,43.5,29.5,2)], 'steel', top='canvas')
    box('Front warning', (0,-14.64,24.7), (17,.7,2.5), 'steel', front='tape')
    # The lid tilts back. The skull stencil identifies the station from behind.
    lid = shift(0,11.6,28.5) @ turn(-11,'X')
    housing('Rugged lid', [(-.5,43.5,5.7,1), (24,43.5,5.7,1)], 'olive', lid)
    box('Lid insulation', (0,-2.8,12.3), (39,.76,20.8), 'rubber', lid)
    box('Monitor hood', (-5.8,-3.3,12.2), (24.6,2.1,17.9), 'steel', lid)
    box('Amber CRT', (-5.8,-4.35,12.2), (22,.35,15), 'steel', lid, front='terminal')
    box('Meter', (12.5,-3.44,12.2), (9.7,1.9,16), 'steel', lid, front='relays')
    box('Contraband mark', (0,-2.93,12), (18.2,.63,18.2), 'steel', lid @ turn(180), front='stencil')
    for sign in (-1, 1):
        x = sign*14.5
        box('Hinge', (x,9,28.6), (6.7,5.4,2.8), 'steel')
        box('Lid clasp', (x,0,23.2), (4.2,6.3,3.2), 'steel', lid, front='latch')
        box('Clasp catch', (x,-14.6,24.6), (4.5,1.6,5), 'steel', front='latch')
        box('Rear grille', (x,-2.96,12), (8.1,.81,9), 'steel', lid @ turn(180), front='grille')
        box('Power lamp', (sign*17.9,0,24.4), (2,3.7,1.2), 'lamp', lid)
        cable('Lid check', [(19*sign,-3,28),(19*sign,3,33.5),(19*sign,10.7,42)], .56, 'band')
    box('Transaction pad', (10,-3,29.55), (10,14,1.9), 'steel', top='keypad')
    box('Stake tray', (-9,-2.2,29.26), (16.6,15.4,1.3), 'steel', top='rubber')
    for x, y, height in [(-13,-5,3.8), (-8,-4,1.7), (-11,1,5.9), (-5,1.8,3.9), (-5,-7,.68)]:
        drum('Stake', 29.85, 29.85+height, 2.12, 'copper', shift(x,y,0), cap='token')
    for x in (-.6, 2.2):
        drum('Button bezel', 28.7, 29.7, 1.25, 'rubber', shift(x,-9,0))
        drum('Push switch', 29.6, 30.3, .98, 'red' if x < 0 else 'lamp', shift(x,-9,0))
    for i, finish in enumerate(('red', 'conduit')):
        x = -16+2*i
        cable('Harness', [(x,7,28.1), (x-2,5,32), (x-1,4,34), (x+3,5.8,34), (x+4,10,32)],
              .42, finish)



def rifle_frame(head):
    # Coordinates are in v_ak47 idle hand space. The support palm can leave
    # the wrapped fore-end to strike the lower bell while the stock stays braced.
    axis = shift(0, -6.82, 0)
    along = turn(90, 'Y')
    housing('Stock', [(-2, 2.75, 1.22, .21), (2.7, 1.8, 1.1, .13),
                      (6.85, 1.22, .94, .12)], 'olive', axis @ shift(0, 0, -4.99) @ along)
    box('Butt pad', (-2.11, 0, -4.99), (.39, 1.22, 2.83), 'rubber', axis)
    box('Shoulder band', (5.79, 0, -4.95), (.55, 1.08, 1.47), 'rubber', axis, top='steel')
    box('Cheek rest', (2.3, 0, -4.18), (4.3, 1.26, .46), 'canvas', axis)
    housing('Wrapped stock handle', [(-3.5, 1.71, .87, .15), (-3.26, 1.56, .81, .16),
                           (.12, 1.53, .83, .12)], 'rubber', axis @ shift(7.83, 0, -5.24) @ turn(21, 'Y'))
    drum('Grip collar', -5.64, -5.15, .89, 'band', axis @ shift(7.7, 0, 0), n=8)

    housing('Receiver', [(-5.42, 8.55, 1.04, .15), (-5.18, 9.1, 1.31, .18),
                         (-3.63, 9.1, 1.31, .18), (-3.32, 8.46, 1.04, .16)],
            'steel', axis @ shift(10.82, 0, 0), top='rail')
    housing('Power cell', [(-8.36, 2.48, 1.48, .21), (-7.94, 2.7, 1.53, .18),
                           (-5.05, 2.7, 1.53, .18)], 'olive', axis @ shift(12.67, 0, 0))
    box('Battery shoe', (12.67, 0, -8.23), (2.8, 1.61, .4), 'rubber', axis)
    box('Capacitor pack', (10.35, 0, -3.46), (5.38, 1.56, .64), 'olive', axis, top='grille')
    for x in (8.24, 12.42):
        box('Keeper', (x, 0, -3.69), (.28, 1.69, 1.26), 'band', axis)
    for i in (-1, 1):
        side = axis @ shift(0, i*.692, 0)
        box('Access plate', (10.42, 0, -4.47), (4.84, .15, 1.04), 'olive', side)
        box('Vents', (11.42, i*.089, -4.44), (1.63, .06, .7), 'grille', side)
        for x in (8.36, 12.48, 14.56):
            drum('Pin', -.12, .12, .155, 'band', side @ shift(x, 0, -4.49) @ turn(90, 'X'), n=6, cap='rubber')
        box('Cable ferrule', (9.38, i*.16, -3.69), (.68, .38, .64), 'steel', side)
        drum('Socket', -.25, .2, .23, 'copper', side @ shift(9.77, i*.18, -3.65) @ along, n=8)
        lead = [(9.77,i*.91,-3.63), (10.3,i*1.14,-3.62), (12.57,i*1.24,-3.81),
                (14.48,i*1.04,-3.67), (16.2,i*.85,-3.14), (17.8,i*.43,-3.13)]
        cable('Insulated leads', lead, .126, 'red' if i > 0 else 'rubber', axis, n=8)
    for x in (7.16, 13.9):
        box('Locking block', (x, 0, -3.46), (.59, 1.5, .42), 'rubber', axis, top='steel')
        for side in (-1, 1):
            drum('Hex screw', -3.26, -3.19, .145, 'steel', axis @ shift(x, side*.47, 0), n=6, cap='band')
    box('Power indicator', (9.64, 0, -3.1), (1.4, .79, .15), 'rubber', axis, top='relays')
    for x in (10.86, 11.38, 11.9):
        box('Cooling ribs', (x, 0, -3.11), (.16, 1.42, .19), 'steel', axis, top='band')

    fore = axis @ shift(0, 0, -4.63) @ along
    drum('Foregrip', 14.95, 20.52, .777, 'canvas', fore)
    for i in range(9):
        x = 15.23 + i*.62
        drum('Grip ridges', x, x+.19, .81, 'rubber', fore, n=8)
    drum('Emitter barrel', 20.28, 23.5, .62, 'steel', fore, cap='rubber')
    for x in (20.25, 21.35, 22.7, 23.24):
        drum('Shroud', x, x+.29, .73, 'rubber', fore, cap='band')
    drum('Transducer', 23.5, 23.68, .43, 'copper', fore, cap='grille')
    box('Cradle', (18.13, 0, -3.86), (5.88, 1.05, .45), 'steel', axis)
    drum('Clamped neck', -4.35, -3.22, .74, 'steel', axis @ shift(18.4, 0, 0), cap='rubber')
    drum('Brass collar', -3.52, -3.25, .8, 'copper', axis @ shift(18.4, 0, 0))
    cable('Return lead', [head @ Vector((2, 0, 43)), (18.12,-5.92,-.66), (17.71,-5.72,-1.74),
                          (17.55,-5.98,-2.67), (17.8,-6.39,-3.13)], .105, 'rubber', n=8)


def siren_weapon():
    global collection
    rifle, player = weapon.read_grip(args.hands)
    collection = bells = bpy.data.collections.new('bells')
    scene.collection.children.link(bells)
    skins = [bpy.data.materials[t['name']] for t in siren.textures]
    pieces = head_parts(siren, bells, skins)
    head = shift(18.4, -6.82, -3.88) @ turn(-7, 'X') @ turn(8) @ Matrix.Scale(.092, 4)
    for obj in pieces:
        obj.matrix_world = head
    collection = frame = bpy.data.collections.new('receiver')
    scene.collection.children.link(frame)
    rifle_frame(head)

    collection = arms = bpy.data.collections.new('gloves')
    scene.collection.children.link(arms)
    joints = weapon.gloves(rifle, arms, diffuse)
    # A short cuff follows the forearm as the open palm rotates independently.
    arm = joints[1] - joints[0]
    sleeve = Matrix.Translation(joints[1]) @ arm.to_track_quat('Z', 'Y').to_matrix().to_4x4()
    for start, end, radius in [(-.81, -.61, 1.02), (-.61, .22, 1), (.22, .41, .95)]:
        ring = drum('Glove cuff', start, end, radius, 'rubber', sleeve, n=10)
        ring['weights'] = [weapon.BONES.index('cuff')]*len(ring.data.vertices)
    wrist = Vector((7.14, -6.82, -6.56))
    view_pose = shift(1.66, .61, -.83)
    for group in (bells, frame, arms):
        for obj in group.objects:
            obj.matrix_world = view_pose @ obj.matrix_world
    wrist = view_pose @ wrist
    joints = [view_pose @ point for point in joints]
    bpy.context.view_layer.update()
    clips = {label: list(weapon.tracks(label, length, wrist, joints))
             for label, length in [('idle', 90), ('draw', 12), ('slap', 25)]}
    for view in (True, False):
        parts = [bells, frame, arms] if view else [bells, frame]
        matrix = Matrix.Diagonal((1, -1, 1, 1)) if view else weapon.player_mount(player, wrist)
        animations = clips if view else {'idle': [(identity,), (identity,)]}
        binary, triangles = weapon.compile_weapon(out, compiler, parts, matrix, animations, view)
        model, verts, bounds = weapon.verify_weapon(binary, triangles, animations)
        target = models/binary.name
        binary.replace(target)
        assets.append(dict(file=target.relative_to(out).as_posix(), source=target.relative_to(Path.cwd()).as_posix(),
                           sha256=model.sha256, bytes=len(model.data), triangles=triangles,
                           vertices=verts, bounds=bounds))
        print(target.name, verts, triangles, bounds, flush=True)

    # Keep the authored first-person pose separately from the field equipment lineup.
    for group in (bells, frame, arms):
        group.hide_render = True
    hud = weapon.write_cards(out, args.hud or args.hands/'csol/hud_v8.json', (bells, frame))
    return dict(rifle=rifle.sha256, player=player.sha256), hud


def emitter():
    skins = [diffuse(t['name'], weathered_skin(t)) for t in siren.textures]
    stalk = broken_head(siren, collection, skins)
    # Exposed conductors trail from the severed stalk, never from a separate base.
    cable('Severed line', [stalk, (6,-6,1.6), (7.7,-7.7,.49), (6.6,-10.5,.51),
                           (3,-11.8,.5), (-1.5,-11,.48), (-4,-9,.47)], .43, 'rubber')
    cable('Return line', [stalk, (3,-6,1.4), (1,-7,.44), (-2,-7.8,.43),
                          (-5.7,-7,.43), (-8,-4,.44), (-8.4,.1,.42)], .38, 'rubber')
    for i in (-1, 1):
        cable('Sheared braid', [(9.42,-4.44,2.82), (9.8,-4.42+i*.18,1.84),
                                (10.41,-4.16+i*.54,1.24+i*.25)], .13, 'copper', n=5)
        cable('Split contact', [(5.73,-9.5,3.1), (6.05+i*.18,-9.85,2.36),
                                (6.25+i*.5,-10.56,1.5+i*.2)], .11, 'copper', n=5)
        cable('Frayed copper', [(-4,-9,.47), (-4.9,-8.2+.23*i,.4), (-5.7,-8+.69*i,.22)],
              .12, 'copper', n=5)
        cable('Bare end', [(-8.4,.1,.42), (-8.33+.18*i,1.1,.33), (-8+.43*i,1.98,.18)],
              .11, 'copper', n=5)


skeleton = 'version 1\nnodes\n0 "root" -1\nend\nskeleton\ntime 0\n0 0 0 0 0 0 0\n'
(out/'idle.smd').write_text(skeleton+'time 1\n0 0 0 0 0 0 0\nend\n', encoding='ascii')
assets = []


def verify_model(binary, triangles, low, high):
    model = Studio.read(binary)
    body = model.bodyparts[0]['models'][0]
    vertices = np.array(body['vertices'])
    if not 0 < len(vertices) <= 2048 or len(body['normals']) > 2048:
        raise ValueError('Exceeded GoldSrc per-model budget')
    if not (np.allclose(vertices.min(0), low, atol=.02) and
            np.allclose(vertices.max(0), high, atol=.02)):
        raise ValueError('Compiled bounds disagree with Blender')
    count = 0
    for mesh in body['meshes']:
        page = model.textures[model.skins[0][mesh['skinref']]]
        corners = np.array(mesh['triangles'])
        if (corners[:, :, 2:] < 0).any() or (corners[:, :, 2:] > [page['width'], page['height']]).any():
            raise ValueError('Studio texture coordinates out of range')
        a, b, c = vertices[corners[:, :, 0]].transpose(1, 0, 2)
        # Studio stores clockwise triangles. Reject flipped normals after vertex rounding.
        surface = np.cross(c-a, b-a)
        if (np.linalg.norm(surface, axis=1) < .00001).any():
            raise ValueError('Degenerate Studio triangle in ' + binary.name)
        normals = np.array(body['normals'])[corners[:, :, 1]]
        if (np.einsum('ij,ij->i', surface, normals.mean(axis=1)) <= 0).any():
            raise ValueError('Reversed Studio normal in ' + binary.name)
        count += len(corners)
    if count != triangles:
        raise ValueError('StudioMDL changed the triangle count')
    return model, len(vertices)


def export(name):
    bpy.context.view_layer.update()
    rows = [skeleton+'end\ntriangles']
    xyz = []
    for obj in collection.objects:
        mesh = obj.data
        mesh.calc_loop_triangles()
        rotation = obj.matrix_world.to_3x3()
        for tri in mesh.loop_triangles:
            rows.append(mesh.materials[tri.material_index].name)
            for loop in tri.loops:
                pt = obj.matrix_world @ mesh.vertices[mesh.loops[loop].vertex_index].co
                xyz.append(tuple(pt))
                uv = mesh.uv_layers.active.data[loop].uv
                # Split the normal at folded lips and cut edges with a grazing or reversed average.
                normal = mesh.corner_normals[loop].vector
                if normal.dot(tri.normal) < .18:
                    normal = tri.normal
                normal = rotation @ normal
                rows.append('0 '+' '.join(f'{x:.6f}' for x in (*pt, *normal, *uv)))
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
    triangles = len(xyz)//3
    model, verts = verify_model(binary, triangles, low, high)
    target = models/binary.name
    binary.replace(target)
    assets.append(dict(file=target.relative_to(out).as_posix(), source=target.relative_to(Path.cwd()).as_posix(),
                       sha256=model.sha256, bytes=len(model.data), triangles=triangles,
                       vertices=verts, bounds=bounds))
    print(name, verts, triangles, bounds, flush=True)


def aim(obj, at):
    obj.rotation_euler = (Vector(at)-obj.location).to_track_quat('-Z','Y').to_euler()


for name, make, xpos, zpos in [('obelisk', obelisk, -79, 0), ('purifier', purifier, -32, 21),
                               ('altar', altar, 24, 0), ('emitter', emitter, 78, 0)]:
    collection = bpy.data.collections.new(name)
    scene.collection.children.link(collection)
    make()
    export(name)
    for obj in collection.objects:
        obj.location += Vector((xpos, 0, zpos))

for tmp in ['asset.qc', 'mesh.smd', 'idle.smd']:
    (out/tmp).unlink()
hands, hud = siren_weapon()
(out/'media.json').write_text(json.dumps(dict(verified=True, blender=bpy.app.version_string,
                                            siren=siren.sha256, hands=hands, hud=hud, items=assets), indent=2), encoding='utf8')
bpy.ops.object.camera_add(location=(71,-360,156))
camera = bpy.context.object
camera.data.type = 'ORTHO'
camera.data.ortho_scale = 214
aim(camera, (-4,0,31))
scene.camera = camera
scene.world = bpy.data.worlds.new('Overcast')
scene.world.color = (.38,.4,.42)
for location,color,energy,span in [((-65,-120,165),(1,.91,.81),350000,96),
                                    ((98,-50,80),(.84,.89,1),116000,80),
                                    ((-26,96,156),(1,.95,.86),321000,82)]:
    bpy.ops.object.light_add(type='AREA',location=location)
    light = bpy.context.object
    light.data.energy = energy
    light.data.size = span
    light.data.color = color
    aim(light,(0,0,25))
bpy.ops.mesh.primitive_plane_add(size=1700,location=(0,0,-.03))
ground = bpy.data.materials.new('Pavement')
ground.diffuse_color = (.095,.088,.077,1)
bpy.context.object.data.materials.append(ground)
scene.render.engine = 'CYCLES'
scene.view_settings.view_transform = 'Standard'
scene.cycles.samples = 8
scene.cycles.max_bounces = 2
scene.cycles.use_denoising = True
scene.render.threads_mode = 'FIXED'
scene.render.threads = 3
scene.render.resolution_x = 1820
scene.render.resolution_y = 975
scene.render.resolution_percentage = 100
scene.render.filepath = str(out/'lineup.png')
bpy.ops.wm.save_as_mainfile(filepath=str(out/'raid.blend'),compress=True)
if args.render:
    bpy.ops.render.render(write_still=True)
