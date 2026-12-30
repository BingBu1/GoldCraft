#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Preflight the authoritative server's complete current CSOL HUD resources.

Read-only deployment check. Client root files may intentionally be overridden by
verified VFS/cache objects, so this check targets the server download source.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import stat
import struct

ROOT = Path(__file__).resolve().parent.parent


def contract(source=ROOT):
    header = (Path(source) / 'native/csol/hud_style.hpp').read_text('utf-8-sig')
    constants = dict(re.findall(r'inline constexpr char (CatalogPath|FontPath|SchemePath)\[\] = "([^"]+)";', header))
    body = re.search(r'\bResources\{\{(.*?)\}\};', header, re.S)
    if set(constants) != {'CatalogPath', 'FontPath', 'SchemePath'} or not body:
        raise ValueError('HUD resource contract must be reviewed after a source format change')
    images = re.findall(r'\{"([^"]+)",(\d+),(\d+)\}', body[1])
    if not images or len(images) != body[1].count('{'):
        raise ValueError('Incomplete HUD image contract')
    return constants, {path: (int(w), int(h)) for path, w, h in images}


def dependencies(data, constants, images):
    # Match hud_style.cpp ParseCatalog/ResourcePaths, including optional
    # selected art and all explicit ammunition frames; never accept a subset.
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError('Duplicate HUD catalog member: ' + key)
            result[key] = value
        return result

    value = json.loads(data, object_pairs_hook=unique)
    if not isinstance(value, dict) or type(value.get('version')) is not int or value['version'] != 1:
        raise ValueError('Invalid HUD catalog version')
    paths, names, portraits = set(constants.values()) | set(images), set(), set()

    def image(value, optional=False):
        if not isinstance(value, str) or len(value.encode('utf8')) > 63:
            raise ValueError('Invalid HUD image path')
        if optional and not value:
            return
        if (not value.startswith('resource/csol/hud/v1/') or not value.endswith('.tga') or
                '..' in value or any(char in value for char in '\0:\\"\r\n\t ')):
            raise ValueError('Unsafe HUD image path')
        paths.add(value)

    for key in ('weapons', 'portraits'):
        if not isinstance(value.get(key), list) or len(value[key]) > 1024:
            raise ValueError('Invalid HUD catalog array')
    required = set()
    if constants['CatalogPath'] == 'models/csol/hud_v8.json':
        required.update(('weapon_mg3', 'weapon_mg3xmas', 'weapon_m134', 'weapon_m134xmas'))
    for row in value['weapons']:
        name, title = row['name'], row['title']
        if (not isinstance(name, str) or len(name) > 63 or not re.fullmatch(r'weapon_[a-z0-9_]+', name) or name in names or
                not isinstance(title, str) or not title or len(title.encode('utf8')) > 192 or any(c in title for c in '\0\r\n\t')):
            raise ValueError('Invalid HUD weapon row')
        if name in required:
            if not row.get('ammo') or not row.get('selected') or row['selected'] == row['weapon']:
                raise ValueError('Incomplete machinegun HUD ' + name)
            required.remove(name)
        names.add(name)
        image(row['weapon'])
        for key in ('ammo', 'ammo2'):
            image(row[key], True)
        if 'selected' in row:
            image(row['selected'], True)
        if 'ammoFrames' in row:
            frames = row['ammoFrames']
            if not isinstance(frames, list) or not 2 <= len(frames) <= 6 or not row['ammo'] or frames[0] != row['ammo']:
                raise ValueError('Invalid HUD ammunition frames')
            for frame in frames:
                image(frame)
    if required:
        raise ValueError('Missing machinegun HUD ' + ', '.join(sorted(required)))
    if not names:
        raise ValueError('Empty HUD weapon catalog')
    for row in value['portraits']:
        if type(row['id']) is not int or not 0 < row['id'] <= 65535 or row['id'] in portraits:
            raise ValueError('Invalid HUD portrait')
        portraits.add(row['id'])
        image(row['path'])
    return sorted(paths)


def scenario_arms_contract(source=ROOT):
    # These cards are registered separately from the cached base catalog.
    # Use exactly the file lists checked by ResourcesPresent and the client.
    root = Path(source) / 'native/csol'
    cards = (root / 'weapons/scenario_arms_hud.hpp').read_text('utf-8-sig')
    weapons = (root / 'weapons/scenario_arms.hpp').read_text('utf-8-sig')
    server = (root / 'server/weapons/wpn_scenario_arms.cpp').read_text('utf-8-sig')
    images = re.findall(r'"(resource/csol/hud/arms1/[a-z0-9_]+\.tga)"', cards)
    panels = set(re.findall(r'\{\w+,\s*"[^"]+",\s*"([^"]+)",\s*"([^"]+)"', cards))
    panels = {path for pair in panels for path in pair}
    lists = set(re.findall(r'"(sprites/csol/weapon_[a-z0-9_]+\.txt)"', weapons))
    panels = {name for name in panels if "/arms1/" in name}
    lists.discard("sprites/csol/weapon_watergun_v1.txt")
    shared = re.findall(r'\bAmmoAtlas\[\]\s*=\s*"([^"]+)"', weapons)
    group = re.search(r'\bHudAtlases\[\]\s*\{([^}]+)\}', server)
    if (not group or group[1].count('arm::AmmoAtlas') != 1 or len(shared) != 1 or
            len(set(images)) != len(images) or len(images) != 9 or len(lists) != 3 or
            len(panels) != 6 or not panels.issubset(images)):
        raise ValueError('Review scenario weapon HUD card and sprite contracts')
    sprites = set(re.findall(r'"(sprites/[a-z0-9_/]+\.spr)"', group[1])) | set(shared)
    if len(sprites) != 6:
        raise ValueError('Incomplete scenario weapon HUD sprite contract')
    dimensions = {path: (170, 45) if path in panels else (24, 24) for path in images}
    return dimensions, lists, sprites


def verify(directory, source=ROOT):
    directory = Path(directory).resolve(strict=True)
    constants, images = contract(source)
    parents = {directory}

    def file_info(name):
        relative = PurePosixPath(name)
        if not relative.parts or relative.is_absolute() or '..' in relative.parts or any(c in name for c in ':\\'):
            raise ValueError('HUD dependency escapes server resource root')
        path, pending = directory / relative, []
        parent = path.parent
        while parent not in parents:
            pending.append(parent)
            parent = parent.parent
        # CPU sampling found repeated GetFinalPathName calls dominated this
        # cold check. Validate shared parents once and each leaf once; reject
        # reparse points rather than resolving every resource through them.
        for parent in reversed(pending):
            info = parent.lstat()
            if not stat.S_ISDIR(info.st_mode) or getattr(info, 'st_file_attributes', 0) & 0x400:
                raise ValueError('Reparse or non-directory HUD parent: ' + str(parent))
            parents.add(parent)
        info = path.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, 'st_file_attributes', 0) & 0x400:
            raise ValueError('Reparse HUD resource: ' + str(path))
        return path, info

    catalog = directory / constants['CatalogPath']
    catalog, info = file_info(constants['CatalogPath'])
    if not stat.S_ISREG(info.st_mode) or not 0 < info.st_size <= 1024 * 1024:
        raise ValueError('Missing or oversized current HUD catalog: ' + str(catalog))
    data = catalog.read_bytes()
    paths = dependencies(data.decode('utf-8-sig'), constants, images)
    arm_images, arm_lists, arm_sprites = scenario_arms_contract(source)
    # Older packages can already contain a shared ammo sheet. Only the
    # dedicated cards and weapon lists identify this optional extension.
    arms = False
    for marker in sorted(arm_lists | arm_images.keys()):
        try:
            file_info(marker)
        except FileNotFoundError:
            continue
        arms = True
        break
    if arms:
        images.update(arm_images)
        paths = sorted(set(paths) | arm_images.keys() | arm_lists | arm_sprites)
    # Pre-WaterGun releases may already have the shared crosshair and ammo.
    water_images = {"resource/csol/hud/watergun/" + name + ".tga": size for name, size in
                    (("weapon", (170, 45)), ("selected", (170, 45)), ("ammo", (24, 24)))}
    water_list = "sprites/csol/weapon_watergun_v1.txt"
    water_sprites = {"sprites/csol/640hud40.spr": (256, 256, 1), "sprites/csol/640hud16.spr": (256, 256, 1),
                     "sprites/csol/640hud7_v2.spr": (256, 256, 1), "sprites/csol/crosshairs.spr": (128, 128, 1),
                     "sprites/csol/muzzleflash11.spr": (128, 128, 4)}
    water_markers = water_images.keys() | {
        water_list, "models/v_watergun.mdl", "sprites/csol/muzzleflash11.spr",
        "sprites/csol/640hud40.spr", "sprites/csol/640hud16.spr",
    }
    water = False
    for marker in sorted(water_markers):
        try:
            file_info(marker)
        except FileNotFoundError:
            continue
        water = True
        break
    if water:
        images.update(water_images)
        paths = sorted(set(paths) | water_markers | water_sprites.keys())
    # A shared atlas alone is common to other releases. A dedicated model,
    # card, list, gauge or animation opts the whole group into validation.
    soul_images = {"resource/csol/hud/soul1/" + name + ".tga": size for name, size in
                   (("weapon", (170, 45)), ("weapon_s", (170, 45)), ("ammo", (24, 24)), ("ammo2", (24, 24)))}
    for i in range(4):
        soul_images["sprites/soulreaperex_gauge_" + (f"{i:02}" if i else "bg") + ".tga"] = (36, 4) if i else (124, 8)
    soul_pages = {f"sprites/csol/soul_{name}_v1.spr": frames for name, frames in
                  (("bmode", 15), ("avoid_a", 12), ("avoid_b", 12), ("loop", 20))}
    soul_list = "sprites/csol/weapon_soulreaperex_v1.txt"
    soul_sheets = {"sprites/csol/640hud260.spr", "sprites/csol/640hud224.spr"}
    soul_markers = {soul_list, "models/v_soulreaperex.mdl"} | soul_images.keys() | soul_pages.keys()
    soul = False
    for marker in sorted(soul_markers):
        try:
            file_info(marker)
        except FileNotFoundError:
            continue
        soul = True
        break
    if soul:
        images.update(soul_images)
        paths = sorted(set(paths) | soul_markers | soul_sheets)
    config = directory / 'addons/goldcraft/config/gameplay.json'
    if config.is_file():
        config, _ = file_info('addons/goldcraft/config/gameplay.json')
        enabled = json.loads(config.read_text('utf-8-sig')).get('features', {}).get('time_cycle', {}).get('enabled')
        if enabled is True:
            header = (Path(source) / 'native/csol/scenario/custom/phase_art.hpp').read_text('utf-8-sig')
            for symbol in ('NightAnimationAtlas',):
                matches = re.findall(r'\b' + symbol + r'\[\]="([^"]+)";', header)
                if len(matches) != 1:
                    raise ValueError('Ambiguous challenge animation resource contract')
                paths.append(matches[0])
            get = lambda symbol: int(re.search(r'\b' + symbol + r'=(\d+);', header)[1])
            images[paths[-1]] = (get('PhaseIconSize') * get('NightAnimationColumns'),
                                get('PhaseIconSize') * get('NightAnimationRows'))
            paths = sorted(set(paths))
    missing, invalid, malformed = [], [], []
    for name in paths:
        try:
            path, info = file_info(name)
        except (FileNotFoundError, NotADirectoryError):
            missing.append(name)
            continue
        if not stat.S_ISREG(info.st_mode) or info.st_size <= 0:
            missing.append(name)
        elif name in images:
            with path.open('rb') as stream:
                header = stream.read(18)
            if len(header) != 18 or struct.unpack_from('<HH', header, 12) != images[name]:
                invalid.append(name)
            elif name in arm_images or name in soul_images or name in water_images:
                width, height = images[name]
                if (header[:3] != bytes((0, 0, 2)) or header[16] != 32 or
                        info.st_size < 18 + width * height * 4):
                    malformed.append(name)
        elif soul and name in soul_pages:
            count = soul_pages[name]
            stride = 128 + 1024 * 768
            if info.st_size != 40 + count * stride:
                malformed.append(name)
                continue
            with path.open('rb') as stream:
                if struct.unpack('<4sI12xIII', stream.read(32)) != (b'IDSP', 3, 1024, 768, count):
                    malformed.append(name)
                    continue
                for index in range(count):
                    stream.seek(40 + stride * index)
                    header = stream.read(128)
                    if (header[:8] != b'DDS |\x00\x00\x00' or header[84:88] != b'DXT5'
                            or struct.unpack_from('<II', header, 12) != (768, 1024)
                            or struct.unpack_from('<I', header, 28)[0] > 1):
                        malformed.append(name)
                        break
        elif water and name == water_list:
            expected = [b'5', b'weapon 640 csol/640hud40 0 90 170 45',
                        b'weapon_s 640 csol/640hud40 0 135 170 45', b'ammo 640 csol/640hud7_v2 144 124 24 24',
                        b'crosshair 640 csol/crosshairs 24 0 24 24', b'autoaim 640 csol/crosshairs 0 72 24 24']
            if info.st_size > 1024 or path.read_bytes().splitlines() != expected:
                malformed.append(name)
        elif water and name in water_sprites:
            width, height, frames = water_sprites[name]
            with path.open('rb') as stream:
                header = stream.read(32)
            if (len(header) != 32 or struct.unpack('<4sI12xIII', header) != (b'IDSP', 2, width, height, frames)
                    or info.st_size < 40 + width * height * frames):
                malformed.append(name)
        elif soul and name == soul_list:
            expected = [b'5', b'weapon 640 csol/640hud260 0 90 170 45',
                        b'weapon_s 640 csol/640hud260 0 135 170 45',
                        b'ammo 640 csol/640hud260 1 231 24 24', b'ammo2 640 csol/640hud224 49 231 24 24',
                        b'kill 640 csol/640hud260 172 16 48 16']
            if info.st_size > 1024 or path.read_bytes().splitlines() != expected:
                malformed.append(name)
        elif (arms and name in arm_sprites) or (soul and name in soul_sheets):
            with path.open('rb') as stream:
                header = stream.read(32)
            if (len(header) != 32 or struct.unpack('<4sI12xIII', header) != (b'IDSP', 2, 256, 256, 1)
                    or info.st_size < 256 * 256 + 40):
                malformed.append(name)
    result = dict(success=not missing and not invalid and not malformed, root=str(directory), catalog=constants['CatalogPath'],
                  catalogSha256=hashlib.sha256(data).hexdigest(), resources=len(paths), missing=missing, invalidDimensions=invalid,
                  scenarioArms=arms, waterGun=water, soulReaperEX=soul, invalidFormat=malformed,
                  boundary='Server download closure and fixed image dimensions; client VFS mounting/rendering require live verification')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True, help='Authoritative server cstrike download source')
    parser.add_argument('--source-root', type=Path, default=ROOT)
    args = parser.parse_args()
    try:
        result = verify(args.root, args.source_root)
    except (OSError, ValueError, KeyError, TypeError) as error:
        result = dict(success=False, error=str(error))
    print(json.dumps(result, ensure_ascii=True))
    raise SystemExit(0 if result['success'] else 1)
