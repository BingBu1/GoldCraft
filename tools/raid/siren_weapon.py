# SPDX-License-Identifier: GPL-3.0-or-later
"""Fit the recovered siren to the paired CSOL character hands and the player's right hand."""
import hashlib
import json
import math
import os
from pathlib import Path
import runpy
import subprocess

import bpy
from mathutils import Matrix, Vector
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

from cryoffear_studio import Studio, transform


def read_grip(directory):
    rifle = Studio.read(directory / 'v_ak47.mdl')
    player = Studio.read(directory / 'p_ak47.mdl')
    if (rifle.sha256 != '6eb08a5e76210712ad787949e244fd57346b1836a7462f3a436976126e270fa3' or
            player.sha256 != '8361462d88f8cc00dfc62b56bb808865dfed8eaec93d063d2af6fec80cfc80ca'):
        raise ValueError('Grip calibration requires the supplied CS 1.6 rifle rig')
    donor = Studio.read(directory / 'csol/hands/v_hegrenade.mdl')
    if donor.sha256 != '7bc4a343f5e165ca1507bb8efa562bf13dd1f8979a0c8c61d0bded31d4ce2f03':
        raise ValueError('Expected the project CSOL male/female hand template')
    return rifle, player, donor


# Bone 0 carries the stock and right hand. The support arm has a separate
# elbow, wrist, thumb and three joints on each finger.
FINGERS = ('index', 'middle', 'ring', 'little')
BONES = ['stock', 'elbow', 'palm', 'thumb', *[f'{name}{i}' for name in FINGERS for i in range(3)], 'cuff']
MOVE = Matrix.Translation


def hand_bone(index, point):
    if index == 0:
        return 1 if point.x < 14 else BONES.index('cuff')
    if index < 3:
        return 2
    return 3 if index < 6 else index-2


def curl_grip(point, bone):
    # Fold the extended rifle index finger around the same handle as the
    # middle finger. There is no trigger, guard or separate finger rest.
    if 30 <= bone <= 32:
        pivot = Vector((7.96, -7.67, -5.98))
        if bone == 32:
            joint = Vector((9.9, -7.2, -5.74))
            point = joint + Matrix.Rotation(.56, 3, 'Z') @ (point-joint)
        return pivot + Matrix.Rotation(.59, 3, 'Z') @ (point-pivot)
    return point


def palm_basis(fingers, across):
    forward = Vector(fingers).normalized()
    normal = forward.cross(Vector(across)).normalized()
    return Matrix((forward, normal.cross(forward), normal)).transposed()


def open_hand(joints, amount):
    # Align each bent phalanx with its metacarpal, preserving bone lengths
    # and slightly spreading the fingertips. Rotations are relative to bind.
    forward = (sum(joints[6:18:3], Vector())/4 - joints[1]).normalized()
    across = (joints[6] - joints[15]).normalized()
    original = palm_basis(forward, across)
    facing = palm_basis((.48, .24, .84), (-.74, -.61, .47))
    rotation = (facing @ original.transposed()).to_quaternion()
    palm = Matrix.Identity(3).to_quaternion().slerp(rotation, amount)
    thumb = MOVE(joints[3]) @ Matrix.Rotation(-.24*amount, 4, forward) @ MOVE(-joints[3])
    fingers = []
    for i in range(4):
        base = 6 + 3*i
        previous = Matrix.Identity(4)
        direction = (forward + across*(1.5-i)*.092).normalized()
        for j in range(base, base+3):
            segment = joints[j+1]-joints[j] if j < base+2 else Vector((-.51, .32, .45))
            rotation = segment.rotation_difference(direction)
            rot = Matrix.Identity(3).to_quaternion().slerp(rotation, amount).to_matrix().to_4x4()
            tip = previous @ joints[j]
            previous = MOVE(tip) @ rot @ MOVE(-joints[j])
            fingers.append(previous)
    return palm.to_matrix().to_4x4(), [thumb, *fingers]


def slap(joints, frame):
    # Time, wrist delta, extension. 9/30 s is the server's one damage event.
    keys = [(0, (0, 0, 0), 0), (2, (-.45, 1.75, -.53), .14),
            (6, (-2.45, 6.89, 1.82), .96), (7, (-1.9, 6.3, 2.02), 1),
            (9, (-.6, .19, 2.23), 1), (10, (-.6, .19, 2.23), 1),
            (13, (-.66, 3.12, 1.19), .77), (16, (-.31, 1.67, -.43), .19),
            (19, (0, 0, 0), 0), (25, (0, 0, 0), 0)]
    for (start, a, left), (end, b, right) in zip(keys, keys[1:]):
        if frame <= end:
            t = (frame-start)/(end-start)
            t = t*t*(3-2*t)
            delta = Vector(a).lerp(Vector(b), t)
            rotation, fingers = open_hand(joints, left+(right-left)*t)
            wrist = MOVE(joints[1]+delta) @ rotation @ MOVE(-joints[1])
            elbow = MOVE((-.38*delta.y, .55*delta.y, -.16*delta.y))
            # Keep the forearm cross section upright as the hand turns at the wrist.
            arm = joints[1]-joints[0]
            target = arm + delta - elbow.translation
            swivel = arm.rotation_difference(target).to_matrix().to_4x4()
            cuff = MOVE(joints[1]+delta) @ swivel @ MOVE(-joints[1])
            return [elbow, wrist, *[wrist @ move for move in fingers], cuff]
    raise ValueError('Slap outside the authored clip')


def gloves(rifle, donor, collection, diffuse):
    # Bake both CSOL meshes in the measured grip. The client selects the
    # hands bodygroup and applies the current character's tattoo textures.
    pose = rifle.sample(0, 0, 0)
    hands = next(body for body in donor.bodyparts if body['name'] == 'hands')
    for group, model in zip(collection, hands['models'], strict=True):
        for piece in model['meshes']:
            texture = donor.textures[donor.skins[0][piece['skinref']]]
            width, height = texture['width'], texture['height']
            raw = texture['pixels']
            image = Image.frombytes('P', (width, height), raw[:-768])
            image.putpalette(raw[-768:])
            material = diffuse(texture['name'], image)
            points, faces, coords, indices = [], [], [], {}
            weights = []
            for triangle in piece['triangles']:
                face = []
                for v, _, s, t in triangle:
                    if v not in indices:
                        indices[v] = len(points)
                        original = donor.bones[model['verticesBones'][v]]
                        bone = rifle.bone_index(original['name'])
                        x, y, z = transform(pose[bone], model['vertices'][v])
                        point = Vector((x, -y, z))
                        weights.append(hand_bone(bone, point) if bone < 18 else 0)
                        points.append(curl_grip(point, bone))
                    face.append(indices[v])
                    coords.extend((s/width, 1-t/height))
                faces.append(face)
            mesh = bpy.data.meshes.new(group.name)
            mesh.from_pydata(points, [], faces)
            mesh.uv_layers.new().data.foreach_set('uv', np.asarray(coords, np.float32))
            mesh.materials.append(material)
            mesh.polygons.foreach_set('use_smooth', [True]*len(faces))
            mesh.update()
            obj = bpy.data.objects.new(group.name, mesh)
            group.objects.link(obj)
            obj['weights'] = weights
    return [Vector((m[0][3], -m[1][3], m[2][3])) for m in pose[:18]]


def motion(name, frame):
    if name == 'idle':
        t = math.tau * frame / 90
        return ((0, .035*math.sin(t), .054*math.sin(t)), (.003*math.sin(t), .003*math.sin(2*t), 0))
    if name == 'draw':
        t = frame / 12
        raise_stock = (1-t)**2 * (1-1.72*t)
        return ((-3*raise_stock, -1.5*raise_stock, -6.2*raise_stock),
                (.32*raise_stock, .55*raise_stock, -.12*raise_stock))
    t = max(0, frame-9) / 16
    recoil = math.sin(min(t*2.5, 1)*math.pi) * (1-t)**2
    return ((-2.1*recoil, -.24*recoil, .55*recoil),
            (-.065*recoil, -.135*recoil, .02*recoil))


def tracks(name, length, wrist, joints):
    for frame in range(length+1):
        offset, angles = motion(name, frame)
        roll, pitch, yaw = angles
        pivot = (Matrix.Translation(wrist + Vector(offset)) @ Matrix.Rotation(yaw, 4, 'Z') @
                 Matrix.Rotation(pitch, 4, 'Y') @ Matrix.Rotation(roll, 4, 'X') @ Matrix.Translation(-wrist))
        if name == 'slap':
            yield (pivot, *[pivot @ arm for arm in slap(joints, frame)])
        else:
            yield (pivot,)*len(BONES)


def player_mount(template, wrist):
    pose = template.sample(0, 0, 0)
    hand = Matrix(pose[template.bone_index('Bip01 R Hand')]).to_4x4()
    muzzle = Matrix(pose[template.bone_index('flash')]).to_4x4().translation
    forward = (muzzle - hand.translation).normalized()
    left = Vector((0, 0, 1)).cross(forward).normalized()
    basis = Matrix((forward, left, forward.cross(left))).transposed().to_4x4()
    return hand.inverted() @ Matrix.Translation(hand.translation) @ basis @ Matrix.Scale(1.48, 4) @ Matrix.Translation(-wrist)


def card_art(parts):
    # Orthographic profile from the actual receiver and bells. Leave room at
    # lower left for the primary-slot legend. Work at 4x for the thin wires.
    profile = Image.new('RGBA', (680, 180))
    faces = []
    light = Vector((-.23, .57, .79)).normalized()
    for part in parts:
        for obj in part.objects:
            mesh = obj.data
            points = [obj.matrix_world @ v.co for v in mesh.vertices]
            for tri in mesh.loop_triangles:
                corners = [points[i] for i in tri.vertices]
                normal = (obj.matrix_world.to_3x3() @ tri.normal).normalized()
                if normal.y <= 0:
                    continue
                shade = int(130 + 110*normal.dot(light))
                xy = [(648-14*v.x, 43-13.4*v.z) for v in corners]
                faces.append((sum(p.y for p in corners), xy, shade))
    draw = ImageDraw.Draw(profile)
    for _, xy, shade in sorted(faces, key=lambda face: face[0]):
        draw.polygon(xy, fill=(shade, shade, shade, 255))
    silhouette = profile.getchannel('A')
    border = Image.new('RGBA', profile.size, (16, 16, 16))
    border.putalpha(silhouette.filter(ImageFilter.MaxFilter(7)))
    for selected in (False, True):
        card = Image.new('RGBA', profile.size)
        draw = ImageDraw.Draw(card)
        draw.rounded_rectangle((0, 0, 679, 179), 17, (255, 255, 255, 25))
        if selected:
            glow = Image.new('RGBA', profile.size, 'white')
            glow.putalpha(silhouette.filter(ImageFilter.GaussianBlur(13)))
            card.alpha_composite(glow)
        card.alpha_composite(border)
        card.alpha_composite(profile)
        draw.text((40, 142), 'P R I M A R Y', font=ImageFont.load_default(size=36),
                  fill=(255, 255, 255, 255 if selected else 164), stroke_width=2, anchor='lm')
        for y in range(4, 176, 8):
            draw.line((4, y, 675, y), (0, 0, 0, 22), width=1)
        yield card.resize((170, 45), Image.Resampling.LANCZOS)


def write_cards(out, baseline, parts):
    # Merge only our row, using the intended server's current HUD catalogue.
    catalog = json.loads(baseline.read_text('utf-8-sig'))
    if catalog['version'] != 1:
        raise ValueError('Expected the CSOL v1 weapon catalogue')
    codecs = runpy.run_path(str(Path(__file__).resolve().parents[1]/'Prepare-CryOfFearPresentation.py'))
    hud = codecs['hud']
    normal, selected = card_art(parts)
    card = 'resource/csol/hud/v1/siren.tga'
    highlight = 'resource/csol/hud/v1/siren_selected.tga'
    weapons = catalog['weapons']
    percent = next(w['ammo2'] for w in weapons if w['name'] == 'weapon_beamgun')
    if not percent:
        raise ValueError('Missing legendary energy icon')
    row = dict(name='weapon_siren', title='残损警笛发生器', weapon=card, selected=highlight, ammo=percent, ammo2='')
    if len({entry['name'] for entry in weapons}) != len(weapons):
        raise ValueError('Duplicate weapon in the HUD catalogue')
    index = next((i for i, entry in enumerate(weapons) if entry['name'] == row['name']), len(weapons))
    weapons[index:index+1] = [row]
    lines = ['4']
    for size in (320, 640):
        lines.extend([f'weapon {size} csol/siren 0 0 170 45', f'weapon_s {size} csol/siren 0 45 170 45'])
    payloads = {
        card: hud.tga(170, 45, normal.tobytes()),
        highlight: hud.tga(170, 45, selected.tobytes()),
        'sprites/weapon_siren.txt': ('\n'.join(lines)+'\n').encode('ascii'),
        'sprites/csol/siren.spr': codecs['native_sprite'](170, 90, normal.tobytes()+selected.tobytes()),
        'models/csol/hud_v8.json': json.dumps(catalog, ensure_ascii=False, separators=(',', ':')).encode('utf8')
    }
    files = []
    for name, data in payloads.items():
        target = out / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        files.append(dict(file=name, sha256=hashlib.sha256(data).hexdigest(), bytes=len(data)))
    return dict(baseline=hashlib.sha256(baseline.read_bytes()).hexdigest(), files=files)


def numbers(values):
    return ' '.join(f'{x:.6f}' for x in values)


def mesh_rows(objects, matrix, reflected):
    rows = ['triangles']
    for obj in objects:
        mesh = obj.data
        mesh.calc_loop_triangles()
        local = matrix @ obj.matrix_world
        normal_matrix = local.to_3x3().inverted().transposed()
        weights = obj.get('weights')
        uv = mesh.uv_layers.active.data
        # StudioMDL truncates vertex positions to hundredths. Snap before computing
        # face directions and bias into each bin so float conversion is stable.
        vertices = [np.round(local @ v.co, 2) for v in mesh.vertices]
        for tri in mesh.loop_triangles:
            loops = list(tri.loops)
            if reflected:
                loops.reverse()
            points = np.array([vertices[mesh.loops[i].vertex_index] for i in loops])
            normal = np.cross(points[1]-points[0], points[2]-points[0])
            length = np.linalg.norm(normal)
            if length < 1.e-6:
                continue
            normal /= length
            rows.append(mesh.materials[tri.material_index].name)
            for i, point in zip(loops, points):
                direction = (normal_matrix @ mesh.corner_normals[i].vector).normalized()
                if np.dot(normal, direction) < .18:
                    direction = normal
                point = point + np.sign(point)*.004
                bone = weights[mesh.loops[i].vertex_index] if weights else 0
                rows.append(f'{bone} ' + numbers((*point, *direction, *uv[i].uv)))
    rows.append('end')
    return rows


def compile_weapon(out, compiler, parts, matrix, tracks_by_name, view):
    stem = 'v_emitter' if view else 'p_emitter'
    bones = BONES if view else ['Bip01 R Hand']
    nodes = ['version 1', 'nodes', *[f'{i} "{b}" -1' for i, b in enumerate(bones)], 'end', 'skeleton']
    bind = nodes + ['time 0', *[f'{i} 0 0 0 0 0 0' for i in range(len(bones))], 'end']
    qc = [f'$modelname "{stem}.mdl"', '$cd "."', '$origin 0 0 0 -90']
    triangles = 0
    sources = []
    for part in parts:
        rows = mesh_rows(part.objects, matrix, view)
        triangles += (len(rows)-2)//4
        sources.append(out/(part.name+'.smd'))
        sources[-1].write_text('\n'.join(bind+rows)+'\n', encoding='ascii')
        if not part.name.startswith('cso_hand_'):
            qc.append(f'$body "{part.name}" "{part.name}"')
    if view:
        qc.extend(['$bodygroup "hands"', '{', 'studio "cso_hand_male"', 'studio "cso_hand_female"', '}'])
    for label, frames in tracks_by_name.items():
        rows = nodes.copy()
        angles = [Matrix.Identity(3).to_euler('XYZ') for _ in bones]
        for frame, bones_at_frame in enumerate(frames):
            rows.append(f'time {frame}')
            for bone, pose in enumerate(bones_at_frame):
                if view:
                    pose = matrix @ pose @ matrix
                angles[bone] = pose.to_euler('XYZ', angles[bone])
                rows.append(f'{bone} ' + numbers((*pose.translation, *angles[bone])))
        sources.append(out/(label+'.smd'))
        sources[-1].write_text('\n'.join(rows+['end'])+'\n', encoding='ascii')
        qc.append(f'$sequence "{label}" "{label}" fps 30' + (' loop' if label == 'idle' else ''))
    sources.append(out/'weapon.qc')
    sources[-1].write_text('\n'.join(qc)+'\n', encoding='ascii')
    result = subprocess.run([str(compiler), '-a', '0.25', 'weapon.qc'], cwd=out, timeout=45,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            creationflags=0x08004000 if os.name == 'nt' else 0)
    binary = out/(stem+'.mdl')
    if result.returncode or not binary.exists():
        raise RuntimeError(result.stdout.decode('latin1')[-1200:])
    for source in sources:
        source.unlink()
    return binary, triangles


def verify_weapon(binary, triangles, sequences):
    model = Studio.read(binary)
    count = 0
    vertices = []
    for body in model.bodyparts:
        if body['name'] == 'hands':
            names = [m['name'] for m in body['models']]
            if names != ['cso_hand_male', 'cso_hand_female']:
                raise ValueError('CSOL hands bodygroup mismatch: ' + str(names))
        for part in body['models']:
            points = np.asarray(part['vertices'])
            vertices.extend(points)
            if not 0 < len(points) <= 2048 or len(part['normals']) > 2048:
                raise ValueError('Exceeded GoldSrc per-model budget')
            for mesh in part['meshes']:
                page = model.textures[model.skins[0][mesh['skinref']]]
                corners = np.asarray(mesh['triangles'])
                uv = corners[:, :, 2:]
                if (uv < 0).any() or (uv > [page['width'], page['height']]).any():
                    raise ValueError('Texture outside ' + page['name'])
                a, b, c = points[corners[:, :, 0]].transpose(1, 0, 2)
                surface = np.cross(c-a, b-a)
                normals = np.array(part['normals'])[corners[:, :, 1]].mean(axis=1)
                if (np.einsum('ij,ij->i', surface, normals) <= 0).any():
                    raise ValueError('Collapsed or flipped face in ' + binary.name)
                count += len(corners)
    if count != triangles or model.i(164) != len(sequences):
        raise ValueError('Studio geometry or animation lost')
    for i, (label, frames) in enumerate(sequences.items()):
        entry = model.i(168) + 176*i
        if (model.string(entry, 32) != label or model.i(entry+56) != len(frames)
                or model.f(entry+32, 1)[0] != 30):
            raise ValueError('Wrong animation ' + label)
        for frame, transforms in enumerate(frames):
            sample = model.sample(i, frame, 0)
            for j, transform in enumerate(transforms):
                if len(sequences) > 1:
                    mirror = Matrix.Diagonal((1, -1, 1, 1))
                    transform = mirror @ transform @ mirror
                if not np.allclose(sample[j], np.asarray(transform)[:3], atol=.015):
                    raise ValueError(f'Grip motion disagrees in {label} {frame}, bone {j}')
    bounds = numbers((*np.min(vertices, axis=0), *np.max(vertices, axis=0)))
    return model, len(vertices), bounds
