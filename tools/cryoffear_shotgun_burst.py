# SPDX-License-Identifier: GPL-3.0-or-later
"""Author the scenario 870 paired discharge on the original hip and sighted rigs."""
import struct

from cryoffear_studio import Studio
from csol_sequence_rebind import encode_channel


# Additional model-space displacement (back, sideways, up). All three roots
# share the impulse so the hands, receiver, shell and muzzle stay together.
# The return includes a small forward overshoot as the fore-end comes back.
KEYS = ((0, 0, 0, 0), (2, -3.8, .28, 1.8), (4, -4.4, .45, 2.9),
        (7, -2.4, .26, 1.9), (12, -.45, -.05, .35),
        (16, .48, -.12, -.38), (21, 0, 0, 0), (29, 0, 0, 0))


def burst_animation(studio, sequence, gain):
    frames = [studio.channels(sequence, frame, 0) for frame in range(30)]
    roots = [i for i, bone in enumerate(studio.bones) if bone['parent'] < 0]
    for left, right in zip(KEYS, KEYS[1:]):
        for f in range(left[0], right[0]):
            t = (f - left[0]) / (right[0] - left[0])
            weight = t * t * (3 - 2 * t)
            for i in roots:
                for axis, (start, end) in enumerate(zip(left[1:], right[1:])):
                    shift = gain * (start + (end - start) * weight)
                    frames[f][i][axis] += round(shift / studio.bones[i]['scale'][axis])

    data = bytearray(len(studio.bones) * 12)
    for bone in range(len(studio.bones)):
        for axis in range(6):
            values = [frame[bone][axis] for frame in frames]
            if any(values):
                table = bone * 12
                struct.pack_into('<H', data, table + axis * 2, len(data) - table)
                data.extend(encode_channel([*values, values[-1]]))
    data.extend(bytes(-len(data) % 4))
    return data


def author(source):
    studio = Studio(source)
    if studio.sha256 != '08ad6ab4a5fe3156b2577a795aa00a9b1e3afe5c6c96ae3558f41b5f5e6f15f6':
        raise ValueError('Unexpected 870 skeleton or firing sequences')
    count, table, pixels = studio.i(164), studio.i(168), studio.i(188)
    rows = bytearray(source[table:table + 176 * count])
    added = bytearray()
    for sequence, label, gain in ((1, b'burst_hip', 1.0), (16, b'burst_iron', .68)):
        at = sequence * 176
        row = rows[at:at + 176]
        row[:32] = label.ljust(32, bytes(1))
        struct.pack_into('<2i', row, 40, 0, 0)  # Explicitly selected, never an activity variant.
        struct.pack_into('<i', row, 124, pixels + len(added))
        # Half-Life uses each sequence's bounds for culling.
        for axis in range(3):
            shifts = [key[1 + axis] * gain for key in KEYS]
            for base, delta in ((96, min(shifts)), (108, max(shifts))):
                offset = base + 4 * axis
                value, = struct.unpack_from('<f', row, offset)
                struct.pack_into('<f', row, offset, value + delta)
        rows.extend(row)
        added.extend(burst_animation(studio, sequence, gain))

    table = pixels + len(added)
    added.extend(rows)
    # ReHLDS keeps the prefix before texturedataindex in its studio cache.
    model = bytearray(source[:pixels] + added + source[pixels:])
    struct.pack_into('<i', model, 72, len(model))
    struct.pack_into('<2i', model, 164, count + 2, table)
    struct.pack_into('<i', model, 188, pixels + len(added))
    for i in range(studio.i(180)):
        pointer = studio.i(184) + 80 * i + 76
        struct.pack_into('<i', model, pointer, studio.i(pointer) + len(added))
    return bytes(model)
