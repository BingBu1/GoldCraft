"""Build the room gateway, its isolated client DLL and host-side regression tests."""
from pathlib import Path
import argparse
import ctypes
import hashlib
import json
import os
import sys
import subprocess as sp

ROOT = Path(__file__).resolve().parents[2]
ROOMS = ROOT / 'native/rooms'
CORE = ROOT / 'native/csol/scenario/core'
ENGINE = ROOT / 'native/engine'
TESTS = ROOT / 'tests/rooms'
DEFAULT_PREFIX = ROOT / '.tools/csol-persistence/installed/x86-goldcraft-pg'
RAPID = ROOT / 'external/MetaHookSv-20261007/MetaHook/thirdparty/rapidjson/include'


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def lobby_art(args):
    # The signed R14 manifest covers both DLLs, each with a 16 MiB cap.
    # RoomLink can hold the ballot artwork before the first map is mounted.
    if args.lobby_art == 'OFF':
        return None
    default = ROOT / 'sandbox/room-lobby/lobby.res'
    if args.lobby_art == 'AUTO' and not default.exists():
        return None
    path = default if args.lobby_art == 'AUTO' else Path(args.lobby_art).absolute()
    if (path.resolve() != path or path.suffix.lower() != '.res' or
            digest(path) != 'cdf81d633f188ef2df4ab3812e8257feaa94b8ceeba992a7297b4fb417c4ec78'):
        raise ValueError('Unexpected lobby.res. Rebuild with prepare_lobby.py using the verified map-vote v4 resources.')
    return path


def build(args):
    out = args.output.absolute()
    if out.resolve() != out or not out.is_relative_to(ROOT / 'build') or out.exists():
        raise ValueError('Choose a fresh output under build')
    out.mkdir(parents=True)
    cc, ld = [args.compiler_dir / (x + '.exe') for x in ['clang-cl', 'lld-link']]
    prefix = args.ssl_root.resolve()
    libs = [prefix / 'lib' / n for n in ['libssl.lib', 'libcrypto.lib']]
    env = {k.upper(): v for k, v in os.environ.items() if not k.upper().startswith(('PG', 'GOLDCRAFT_'))}
    env.update({k.upper(): v for k, v in json.loads(args.environment.read_text('utf-8-sig')).items()})
    env.update(TEMP=str(out), TMP=str(out), VSLANG='1033')
    kernel = ctypes.WinDLL('kernel32')
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    kernel.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    kernel.SetPriorityClass(kernel.GetCurrentProcess(), 0x4000)
    targets = {'tests': ('room_tests.exe', [TESTS/'main.cpp']),
               'layout': ('room_layout_tests.exe', [TESTS/'layout.cpp']),
               'link': ('RoomLink.dll', [ROOMS/'client.cpp']),
               'host': ('RoomHost.exe', [ROOMS/'host.cpp', ROOMS/'workers.cpp', ROOMS/'downloads.cpp', ROOMS/'publication.cpp',
                                          ROOMS/'settings.cpp', CORE/'config.cpp', CORE/'map_catalog.cpp', CORE/'spawn_points.cpp',
                                          ENGINE/'launcher_http.cpp', ENGINE/'http_download_server.cpp']),
               'probe': ('room_probe.exe', [TESTS/'probe.cpp'])}
    selected = args.target or ['tests', 'link', 'host', 'probe']
    if 'tests' in selected and 'layout' not in selected:
        selected = [*selected, 'layout']
    files = set([cc, ld, Path(__file__), *libs, *ROOMS.glob('*.hpp'), *(prefix/'include/openssl').glob('*.h'),
                 *RAPID.rglob('*.h')])
    files.update(CORE / name for name in ('classic_maps.hpp', 'classic_survival.hpp'))
    if 'layout' in selected:
        files.add(ROOT/'native/csol/client/rooms/layout.hpp')
        files.add(ROOT/'native/csol/client/scenario/core/challenge_text.hpp')
    if 'host' in selected:
        files.update(CORE / name for name in ('classic_upgrades.hpp', 'map_catalog.hpp', 'map_support.hpp'))
    for target in selected:
        files.update(targets[target][1])
    artwork = lobby_art(args) if 'link' in selected else None
    if artwork:
        files.add(artwork)
        print("RoomLink will include the verified lobby artwork.", flush=True)
    elif 'link' in selected:
        print("RoomLink will use the text fallback without lobby artwork.", flush=True)
    if 'host' in selected:
        if not args.release_public_key:
            raise ValueError('Host build requires --release-public-key from an issued server package')
        from managed import public_key
        from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
        key = public_key(args.release_public_key.read_bytes())
        data = key.public_bytes(Encoding.DER, PublicFormat.SubjectPublicKeyInfo)
        header = out / 'room_release_key.h'
        header.write_text('constexpr unsigned char RoomReleaseKey[] = {' +
                          ','.join(str(n) for n in data) + '};\n', 'ascii')
        files.update([header, args.release_public_key, Path(__file__).with_name('managed.py')])
        files.update([CORE/'config.hpp', CORE/'map_catalog.hpp', CORE/'spawn_points.hpp', CORE/'classic_survival.hpp',
                      ENGINE/'launcher_http.h', ENGINE/'http_download_server.h',
                      ROOT/'native/include/goldcraft/cof_resource_paths.hpp'])
    inputs = {str(x): digest(x) for x in sorted(files)}
    products = {}
    for target in selected:
        binary, sources = targets[target]
        dll = binary.endswith('.dll')
        objects = []
        for source in sources:
            obj = out/(source.stem+'.obj')
            cmd = [cc, '/nologo', '/c', '/std:c++20', '/EHsc', '/MT', '/GS', '/Gy', '/Gw', '/fp:precise',
                   '/arch:AVX2', '/clang:-ffp-contract=off', '/clang:-O3', '/clang:-flto=thin',
                   '--target=i686-pc-windows-msvc', '/D_CRT_SECURE_NO_WARNINGS', '/DNOMINMAX',
                   '/DWIN32_LEAN_AND_MEAN', '/DNDEBUG', '/utf-8', '/W3', '/I'+str(prefix/'include'),
                   '/I'+str(out), '/I'+str(RAPID), '/I'+str(ROOMS), '/Fo'+str(obj), source]
            sp.run(cmd, cwd=out, env=env, stdout=sys.stdout, stderr=sys.stderr, check=True, creationflags=sp.CREATE_NO_WINDOW)
            objects.append(obj)
        if target == 'link' and artwork:
            objects.append(artwork)
        flags = ['/dll'] if dll else ['/subsystem:console', '/manifest:embed', "/manifestuac:level='asInvoker' uiAccess='false'"]
        sp.run([ld, *flags, '/machine:x86', '/threads:2', '/opt:lldltojobs=2', '/opt:lldlto=3', '/opt:ref',
                '/opt:icf', '/dynamicbase', '/nxcompat', '/out:'+str(out/binary), *objects, *libs,
                'bcrypt.lib', 'ws2_32.lib', 'secur32.lib', 'shell32.lib', 'crypt32.lib', 'user32.lib',
                'advapi32.lib', 'iphlpapi.lib', 'winhttp.lib', 'ole32.lib'], cwd=out, env=env, stdout=sys.stdout, stderr=sys.stderr, check=True,
               creationflags=sp.CREATE_NO_WINDOW)
        data = (out/binary).read_bytes()
        at = int.from_bytes(data[60:64], 'little')
        if data[at:at+6] != b'PE\0\0L\x01' or len(data) >= 16*1024*1024:
            raise ValueError('Invalid image')
        products[binary] = digest(out/binary)
        print(binary, len(data), products[binary], flush=True)
        if target in ('layout', 'tests'):
            sp.run([out/binary], cwd=out, env=env, stdout=sys.stdout, stderr=sys.stderr, check=True, creationflags=sp.CREATE_NO_WINDOW, timeout=60)
    if any(digest(Path(p)) != h for p, h in inputs.items()):
        raise ValueError('Inputs changed during build')
    (out/'receipt.json').write_text(json.dumps(dict(inputs=inputs, products=products), indent=2), 'utf8')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--environment', type=Path, required=True)
    p.add_argument('--release-public-key', type=Path)
    p.add_argument('--lobby-art', default='AUTO', help='AUTO, OFF, or a private lobby.res path')
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--compiler-dir', type=Path, required=True)
    p.add_argument('--ssl-root', type=Path, default=DEFAULT_PREFIX)
    p.add_argument('--target', choices=['tests', 'host', 'link', 'probe', 'layout'], action='append')
    build(p.parse_args())
