"""Compare the nine images inside a single-file Windows launcher to an approved ICO.

Run on Windows with Pillow and NumPy. The mapped EXE is only read as a resource.
"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import hashlib
import json
from pathlib import Path
import struct

import numpy as np
from PIL import Image

SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)
PTR = c.c_void_p


class IconInfo(c.Structure):
    _fields_ = [('isIcon', w.BOOL), ('x', w.DWORD), ('y', w.DWORD), ('mask', PTR), ('color', PTR)]


class Bitmap(c.Structure):
    _fields_ = [('type', w.LONG), ('width', w.LONG), ('height', w.LONG), ('pitch', w.LONG),
                ('planes', w.WORD), ('bits', w.WORD), ('data', PTR)]


def api(dll, name, result, *args):
    f = getattr(dll, name)
    f.argtypes, f.restype = args, result
    return f


def check(value):
    if not value:
        raise c.WinError(c.get_last_error())
    return value


def require(ok, message):
    if not ok:
        raise ValueError(message)


def image_data(icon):
    """Decode a native HICON without a display surface or a desktop screenshot."""
    user = c.WinDLL('user32', use_last_error=True)
    gdi = c.WinDLL('gdi32', use_last_error=True)
    info = IconInfo()
    check(api(user, 'GetIconInfo', w.BOOL, PTR, c.POINTER(IconInfo))(icon, c.byref(info)))
    try:
        bitmap = Bitmap()
        get = api(gdi, 'GetObjectW', c.c_int, PTR, c.c_int, PTR)
        check(get(info.color, c.sizeof(bitmap), c.byref(bitmap)))
        n = bitmap.width
        require(n == bitmap.height and n in SIZES and bitmap.bits == 32, 'Unexpected HICON format')
        dc = check(api(gdi, 'CreateCompatibleDC', PTR, PTR)(None))
        try:
            header = c.create_string_buffer(
                struct.pack('<IiiHHIIiiII', 40, n, -n, 1, 32, 0, n*n*4, 0, 0, 0, 0))
            pixels = c.create_string_buffer(n*n*4)
            read = api(gdi, 'GetDIBits', c.c_int, PTR, PTR, w.UINT, w.UINT, PTR, PTR, w.UINT)
            require(read(dc, info.color, 0, n, pixels, header, 0) == n, 'Incomplete HICON')
            return np.frombuffer(pixels.raw, np.uint8).reshape(n, n, 4)[:, :, [2, 1, 0, 3]]
        finally:
            api(gdi, 'DeleteDC', w.BOOL, PTR)(dc)
    finally:
        for obj in (info.mask, info.color):
            if obj:
                api(gdi, 'DeleteObject', w.BOOL, PTR)(obj)


def shell_image(exe, n):
    user = c.WinDLL('user32', use_last_error=True)
    icon = PTR()
    index = w.UINT()
    extract = api(user, 'PrivateExtractIconsW', w.UINT, w.LPCWSTR, c.c_int, c.c_int,
                  c.c_int, c.POINTER(PTR), c.POINTER(w.UINT), w.UINT, w.UINT)
    require(extract(str(exe), 0, n, n, c.byref(icon), c.byref(index), 1, 0) == 1 and icon,
            f'Windows did not extract the {n}px application icon')
    try:
        pixels = image_data(icon)
        require(len(pixels) == n, f'Wrong shell dimensions at {n}px')
        return pixels
    finally:
        api(user, 'DestroyIcon', w.BOOL, PTR)(icon)


def read_group(exe):
    kernel = c.WinDLL('kernel32', use_last_error=True)
    load = api(kernel, 'LoadLibraryExW', PTR, w.LPCWSTR, PTR, w.DWORD)
    library = check(load(str(exe), None, 0x22))  # data file and image resource
    try:
        def resource(kind, key):
            item = check(api(kernel, 'FindResourceW', PTR, PTR, PTR, PTR)(library, key, kind))
            size = check(api(kernel, 'SizeofResource', w.DWORD, PTR, PTR)(library, item))
            mem = check(api(kernel, 'LoadResource', PTR, PTR, PTR)(library, item))
            return c.string_at(check(api(kernel, 'LockResource', PTR, PTR)(mem)), size)

        names = []

        @c.WINFUNCTYPE(w.BOOL, PTR, PTR, PTR, PTR)
        def record(handle, kind, name, parameter):
            names.append(name)
            return True

        enum = api(kernel, 'EnumResourceNamesW', w.BOOL, PTR, PTR, type(record), PTR)
        check(enum(library, 14, record, None))
        require(len(names) == 1 and 0 < names[0] < 65536, 'Expected one numbered icon group')
        group = resource(14, names[0])
        require(group[:6] == struct.pack('<HHH', 0, 1, len(SIZES)), 'Wrong icon count')
        images = {}
        for width, height, _, _, _, depth, size, key in struct.iter_unpack('<BBBBHHIH', group[6:]):
            n = width or 256
            require(width == height and depth == 32 and n not in images, f'Invalid group entry at {n}px')
            images[n] = resource(3, key)
            require(len(images[n]) == size, f'Incomplete resource at {n}px')
        require(sorted(images) == list(SIZES), 'Wrong set of resource sizes')
        return images
    finally:
        api(kernel, 'FreeLibrary', w.BOOL, PTR)(library)


def verify(exe, source):
    images = read_group(exe)
    ico = source.read_bytes()
    require(ico[:6] == struct.pack('<HHH', 0, 1, len(SIZES)), 'Wrong ICO header')
    results = {}
    with Image.open(source) as master:
        for i in range(len(SIZES)):
            width, height, _, _, _, _, size, start = struct.unpack_from('<BBBBHHII', ico, 6+i*16)
            n = width or 256
            require(n in SIZES and n not in results and width == height and
                    ico[start:start+size] == images[n], f'{n}px image bytes differ')
            native = shell_image(exe, n).astype(np.int16)
            expected = np.asarray(master.ico.getimage((n, n)).convert('RGBA')).astype(np.int16)
            opaque = expected[:, :, 3] == 255
            # Windows premultiplies translucent edge colors. Compare their alpha
            # and require straight RGB to match on the entire opaque drawing.
            diff = np.abs(native - expected)
            alpha = int(diff[:, :, 3].max())
            rgb = int(diff[opaque, :3].max())
            require(alpha <= 1 and rgb <= 1, f'Different Windows rendering at {n}px')
            results[n] = dict(maxRGB=rgb, maxAlpha=alpha, bytes=size)
    with exe.open('rb') as f:
        return dict(exe=hashlib.file_digest(f, 'sha256').hexdigest(),
                    ico=hashlib.sha256(ico).hexdigest(), shell=results)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', type=Path)
    parser.add_argument('source', type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(args.exe.resolve(strict=True), args.source), indent=2))
