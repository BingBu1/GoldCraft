# SPDX-License-Identifier: GPL-3.0-or-later
"""Shared block codec for original CSOL configuration tables."""
import struct

TEA_DELTA = 0x9e3779b9
TEA_KEY = 0xb38520fd, 0x5f30e75f, 0xe2eb67e0, 0xfc67a521
WORD = 0xffffffff


def class_table_codec(data, *, encrypt):
    if len(data) % 8:
        raise ValueError('Configuration table has an incomplete TEA block')
    def mix(value, total, first, second):
        return ((value << 4) + first) ^ (value + total) ^ ((value >> 5) + second)

    result = bytearray(len(data))
    k0, k1, k2, k3 = TEA_KEY
    for offset, (left, right) in enumerate(struct.iter_unpack('<2I', data)):
        if encrypt:
            total = 0
            for _ in range(32):
                total = (total + TEA_DELTA) & WORD
                left = (left + mix(right, total, k0, k1)) & WORD
                right = (right + mix(left, total, k2, k3)) & WORD
        else:
            total = TEA_DELTA * 32 & WORD
            for _ in range(32):
                right = (right - mix(left, total, k2, k3)) & WORD
                left = (left - mix(right, total, k0, k1)) & WORD
                total = (total - TEA_DELTA) & WORD
        struct.pack_into('<2I', result, offset * 8, left, right)
    return bytes(result)
