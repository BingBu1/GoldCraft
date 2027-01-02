# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline brush repair and GoldSrc NAV v5 for the supplied Trapgate build."""

from collections import defaultdict, deque
from functools import lru_cache
import hashlib
import re
import struct

SOURCE = 'badfb170057819406cf28168c1de53f6ade1cab956d0b6efd69a08490661d974'
RAMPS = (28, 29, 32, 41, 72, 74, 76, 82, 106)
# Speed and translation are from the entity baseline. Directions are inferred
# from ground tracks, except *123 which already has an intact definition.
BELTS = {114: (270, 150), 115: (270, 150), 116: (180, 150), 117: (180, 150),
         118: (270, 150), 119: (0, 128), 120: (0, 128), 121: (270, 128),
         122: (180, 128), 124: (270, 128), 125: (0, 128), 126: (90, 200)}
STEP = 16
DIRECTIONS = ((0, -STEP), (STEP, 0), (0, STEP), (-STEP, 0))


def lump(data, index):
    offset, size = struct.unpack_from('<II', data, 4 + 8 * index)
    if offset < 124 or offset + size > len(data):
        raise ValueError('Invalid BSP lump')
    return data[offset:offset + size]


def restore(data):
    if hashlib.sha256(data).hexdigest() != SOURCE:
        raise ValueError('Expected unmodified Trapgate input')
    old = lump(data, 0)
    extra = bytearray()
    for number in (*RAMPS, *BELTS):
        if number in BELTS:
            angle, speed = BELTS[number]
            attrs = f'"angles" "0 {angle} 0"\n"speed" "{speed}"\n"classname" "func_conveyor"'
            if number == 126:
                attrs += '\n"origin" "0 129 3"'
        else:
            attrs = '"rendercolor" "0 0 255"\n"rendermode" "4"\n"renderamt" "255"\n"classname" "func_wall"'
        extra.extend(f'\n{{\n"model" "*{number}"\n{attrs}\n}}'.encode('ascii'))
    extra.extend(b'\n' * (-len(extra) % 4))
    # Preserve the original 512px sky without overwriting the 256px sky
    # of the same name used on other maps.
    if old.count(b'"skyname" "de_storm"') != 1:
        raise ValueError('Unexpected sky definition')
    sky = old.replace(b'"skyname" "de_storm"', b'"skyname" "tg_storm"')
    new = sky[:-1] + extra + b'\0'
    used = sorted(int(n) for n in re.findall(rb'"model" "\*(\d+)"', new))
    if used != list(range(1, 130)) or data[124:124 + len(old)] != old or old[-1] != 0:
        raise ValueError('Unexpected or duplicate brush')
    out = bytearray(data[:124]) + new + data[124 + len(old):]
    struct.pack_into('<I', out, 8, len(new))
    for index in range(1, 15):
        field = 4 + 8 * index
        struct.pack_into('<I', out, field, struct.unpack_from('<I', data, field)[0] + len(extra))
        if lump(data, index) != lump(out, index):
            raise ValueError('Non-entity lump changed')
    return bytes(out)


class Terrain:
    def __init__(self, data):
        self.planes = list(struct.iter_unpack('<4fi', lump(data, 1)))
        self.clip = list(struct.iter_unpack('<ihh', lump(data, 9)))
        self.models = list(struct.iter_unpack('<9f7i', lump(data, 14)))
        self.brushes = []
        for number in (6, 7, 101, *RAMPS, *BELTS, 123):
            x, y, _, xmax, ymax = self.models[number][:5]
            dy, dz = (129, 3) if number == 126 else (0, 0)
            self.brushes.append((x-17, y-17+dy, xmax+17, ymax+17+dy, number, dy, dz))
        self.spans = lru_cache(maxsize=200000)(self._spans)

    def column(self, x, y, number=0):
        # Intersect a vertical line with the standing hull, retaining floor normals.
        pending = [(self.models[number][10], -1700., 620., 0.)]
        spans = []
        while pending:
            node, lo, hi, normal = pending.pop()
            if node < 0:
                if node != -2:
                    if spans and spans[-1][1] == lo:
                        spans[-1][1] = hi
                    else:
                        spans.append([lo, hi, normal])
                continue
            plane, front, back = self.clip[node]
            nx, ny, nz, dist, _ = self.planes[plane]
            if not nz:
                child = front if x*nx + y*ny >= dist else back
                pending.append((child, lo, hi, normal))
                continue
            cut = (dist - nx*x - ny*y) / nz
            if nz < 0:
                front, back = back, front
            if cut < hi:
                pending.append((front, max(lo, cut), hi, abs(nz) if cut > lo else normal))
            if cut > lo:
                pending.append((back, lo, min(hi, cut), normal))
        return spans

    def _spans(self, x, y):
        spans = self.column(x, y)
        for a, b, c, d, model, dy, dz in self.brushes:
            if a <= x <= c and b <= y <= d:
                layer = self.column(x, y-dy, model)
                spans = [(max(lo, z+dz), min(hi, top+dz), n if lo >= z+dz else slope)
                         for lo, hi, n in spans for z, top, slope in layer
                         if min(hi, top+dz) > max(lo, z+dz)]
        return spans

    def cells(self):
        result = {}
        for y in range(-1392, 2020, STEP):
            for x in range(-1552, 2256, STEP):
                layers = [(round(lo, 3), round(hi, 3)) for lo, hi, n in self.spans(x, y)
                          if -1280 < lo < 320 and hi-lo >= 1 and n >= .65]
                if layers:
                    result[x, y] = layers
        return result

    def graph(self, cells):
        links = {}
        for (x, y), layers in cells.items():
            for lo, hi in layers:
                row = links[x, y, lo] = {}
                for direction, (dx, dy) in enumerate(DIRECTIONS):
                    a, b = x+dx, y+dy
                    for floor, ceiling in cells.get((a, b), ()):
                        top = max(lo, floor)
                        if top >= min(hi, ceiling)-.15 or floor-lo > 18.01:
                            continue
                        if not all(any(z <= top+.3 < limit for z, limit, _ in
                                       self.spans(x+dx*j//4, y+dy*j//4)) for j in (1, 2, 3)):
                            continue
                        if lo-floor > 18.01 and not any(abs(z-floor) <= 18.01 for z, _ in
                                                       cells.get((a+dx, b+dy), ())):
                            continue
                        row[direction] = (a, b, floor)
                        break
        self.spans.cache_clear()
        return links


def flood(graph, seeds):
    result = set(seeds)
    todo = deque(result)
    while todo:
        for nxt in graph.get(todo.popleft(), ()):
            if nxt not in result:
                result.add(nxt)
                todo.append(nxt)
    return result


def routes(terrain, spawns):
    cells = terrain.cells()
    links = terrain.graph(cells)
    back = defaultdict(list)
    for src, row in links.items():
        for dst in row.values():
            back[dst].append(src)
    main = (-112, 240, -476.0)
    reachable = flood(back, [main])
    seeds = set()
    for x, y, z in spawns:
        if not any(lo <= z < hi for lo, hi, _ in terrain.spans(x, y)):
            raise ValueError(f'Blocked spawn {(x, y, z)}')
        choices = [((u-x)**2 + (v-y)**2 + .03*(z-h)**2, (u, v, h))
                   for u in range(round(x/STEP)*STEP-STEP, round(x/STEP)*STEP+STEP+1, STEP)
                   for v in range(round(y/STEP)*STEP-STEP, round(y/STEP)*STEP+STEP+1, STEP)
                   for h, top in cells.get((u, v), ()) if h <= z+18 and z <= top+1]
        if not choices or min(choices)[1] not in reachable:
            raise ValueError(f'No return to the arena from {(x, y, z)}')
        seeds.add(min(choices)[1])
    # Retain only the surfaces reached by a player or an admitted point.
    forward = flood({p: row.values() for p, row in links.items()}, seeds | {main})
    return links, forward & reachable, seeds


def compact(links, retained):
    """Grow bounded planar rectangles with a two-way edge at every seam."""
    owner, areas = {}, []

    def extend(p, direction):
        q = links[p].get(direction)
        if q not in retained or q in owner or links[q].get(direction ^ 2) != p:
            return None
        return q

    for cell in sorted(retained, key=lambda p: (p[1], p[0], p[2])):
        if cell in owner:
            continue
        x, y, z = cell
        row = [cell]
        sx = sy = 0.
        while len(row) < 12:
            nxt = extend(row[-1], 1)
            if nxt is None:
                break
            if len(row) == 1:
                if abs(nxt[2]-z) > 9:
                    break
                sx = nxt[2]-z
            if abs(nxt[2]-z-sx*len(row)) > .12:
                break
            row.append(nxt)
        block = [row]
        while len(block) < 12:
            line = [extend(v, 2) for v in block[-1]]
            if None in line:
                break
            if len(block) == 1:
                sy = line[0][2]-z
                if abs(sy) > 9:
                    sy = 0.
                    break
            if any(abs(p[2]-z-sy*len(block)-sx*i) > .12 or
                   (i and extend(line[i-1], 1) != p) for i, p in enumerate(line)):
                if len(block) == 1:
                    sy = 0.
                break
            block.append(line)
        # Nodes represent the standing hull center. NAV heights are feet.
        west, north = x-STEP/2, y-STEP/2
        east, south = west+STEP*len(row), north+STEP*len(block)
        nw = z-36-(sx+sy)/2
        ne, sw = nw+len(row)*sx, nw+len(block)*sy
        areas.append(((west, north, nw, east, south, ne+sw-nw, ne, sw),
                      [set() for _ in DIRECTIONS]))
        for line in block:
            for p in line:
                owner[p] = len(areas)
    for p, source in owner.items():
        for direction, dst in links[p].items():
            target = owner.get(dst)
            if target and target != source:
                areas[source-1][1][direction].add(target)
    return areas, owner


def navigation(data, spawns):
    terrain = Terrain(data)
    links, retained, seeds = routes(terrain, spawns)
    areas, owner = compact(links, retained)
    reverse = defaultdict(set)
    out = bytearray(struct.pack('<IIIHI', 0xFEEDFACE, 5, len(data), 0, len(areas)))
    for index, (corners, edges) in enumerate(areas, 1):
        out.extend(struct.pack('<IB8f', index, 0, *corners))
        for side in edges:
            out.extend(struct.pack(f'<I{len(side)}I', len(side), *sorted(side)))
            for dst in side:
                reverse[dst].add(index)
        out.extend(struct.pack('<BBIH', 0, 0, 0, 0))
    seen = flood(reverse, [owner[-112, 240, -476.]])
    if len(seen) != len(areas) or any(owner[s] not in seen for s in seeds):
        raise ValueError('Disconnected mesh after merging')
    return bytes(out), dict(cells=len(retained), areas=len(areas), seeds=len(seeds),
                            links=sum(len(s) for s in reverse.values()))
