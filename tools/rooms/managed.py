"""Prepare and verify room components for a managed schema-2 client.

The caller supplies a previously issued publication and an authorized signer.
No signing key, local address, password or development module is packaged.
"""
from pathlib import Path
import base64
import copy
import gzip
import hashlib
import importlib.util
import json
import xml.etree.ElementTree as ET

from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.hazmat.primitives import hashes

ROOT = Path(__file__).resolve().parents[2]
UI = 'cstrike/metahook/plugins/CSOLSupport.dll'
LINK = 'cstrike/metahook/dlls/RoomLink.dll'
RENDERER = 'cstrike/metahook/plugins/Renderer_AVX2.dll'
STUDIO = 'cstrike/renderer/shader/studio_shader.frag.glsl'
R14F_GAME = '18f60df2bda4af2849c1cad36c082a75b1969da12df62388b509aeda30b5b825'
PUBLIC_SHA = '0b2d4fb9163980b5a5c4cf3af61539c76a0bf8c8f1153b87b1328fe20118c8fb'
spec = importlib.util.spec_from_file_location('managed_release', ROOT / 'tools/client-launcher/managed_release.py')
managed = importlib.util.module_from_spec(spec)
spec.loader.exec_module(managed)


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def public_key(xml):
    require(sha(xml) == PUBLIC_SHA, 'Unexpected launcher public key')
    tree = ET.fromstring(xml)

    def number(key):
        return int.from_bytes(base64.b64decode(tree.findtext(key), validate=True), 'big')
    return rsa.RSAPublicNumbers(number('Exponent'), number('Modulus')).public_key()


def verify(envelope, public):
    require(0 < len(envelope) <= 1024**2, 'Manifest size')
    outer = json.loads(envelope)
    payload = base64.b64decode(outer['payload'], validate=True)
    signature = base64.b64decode(outer['signature'], validate=True)
    public.verify(signature, payload, padding.PKCS1v15(), hashes.SHA256())
    release = json.loads(payload)
    require(release['schema'] == 2 and 1 <= len(release['files']) <= 128, 'Unsupported publication')
    return release


def blob(row):
    return 'blobs/' + row['sha256'] + '/' + Path(row['path']).name


def checked(path, row):
    path = Path(path).absolute()
    require(path.resolve() == path and path.is_file() and path.stat().st_size == row['bytes']
            and sha(path.read_bytes()) == row['sha256'], 'Input changed: ' + row['path'])
    return path


def image(path):
    path = Path(path).absolute()
    require(path.resolve() == path and path.is_file() and 0 < path.stat().st_size < 16*1024**2, 'Invalid image')
    data = path.read_bytes()
    offset = int.from_bytes(data[60:64], 'little')
    require(data[:2] == b'MZ' and data[offset:offset+6] == b'PE\0\0L\x01', 'Expected x86 PE')
    return dict(bytes=len(data), sha256=sha(data))


def studio_resources(resources, shader, expected):
    shader = Path(shader).absolute()
    require(shader.resolve() == shader and shader.is_file() and 0 < shader.stat().st_size <= 1024**2,
            'Supply a plain studio fragment shader')
    raw = shader.read_bytes()
    require(sha(raw) == expected and all(token in raw for token in (
        b'GOLDCRAFT_STUDIO_ENCHANT', b'ComputeMinecraftEnchantGlint(', b'BlendStudioEnchant(')),
        'Unexpected studio fragment shader')
    previous = [row for row in resources if row['path'] == STUDIO]
    require(len(previous) == 1 and previous[0]['sha256'] != expected, 'Expected one changed studio fragment shader')
    replacement = dict(path=STUDIO, bytes=len(raw), sha256=expected,
                       gzip=base64.b64encode(gzip.compress(raw, mtime=0)).decode('ascii'))
    return [replacement if row['path'] == STUDIO else row for row in resources]


def check_studio_clients(ui, renderer, pins):
    # The shared fragment preamble is embedded in both Studio backends.
    preambles = set()
    for key, path in [('ui', ui), ('renderer', renderer)]:
        path = Path(path).absolute()
        require(path.resolve() == path and path.is_file() and 0 < path.stat().st_size < 16*1024**2,
                'Invalid studio client input')
        data = path.read_bytes()
        start = data.find(b'#define GOLDCRAFT_STUDIO_ENCHANT 1')
        end = data.find(b'\0', start)
        require(sha(data) == pins[key] and b'MetaRendererStudioEnchant_API_001\0' in data and 0 < start < end
                and b'ComputeMinecraftEnchantGlint(' in data[start:end] and b'BlendStudioEnchant(' in data[start:end],
                'Mismatched studio enchantment client: ' + key)
        preambles.add(data[start:end])
    require(len(preambles) == 1, 'The two Studio backends use different enchantment shaders')


def compose(publication, public, ui, link, version, sequence, *, renderer=None, shader=None, pins=None):
    # The cumulative CAB supplies only four of 21 signed libraries.
    # Recheck the complete installed publication before invoking the signer.
    studio = any(v is not None for v in (renderer, shader, pins))
    manifest = publication / 'manifest.json'
    require(manifest.resolve() == manifest.absolute(), 'Unexpected manifest path')
    envelope = manifest.read_bytes()
    old = verify(envelope, public)
    release = copy.deepcopy(old)
    require(sequence > old['sequence'] and 0 < len(version) <= 80, 'Version must increase')
    release.update(sequence=sequence, version=version)
    paths = {r['path']: r for r in release['files']}
    require(len(paths) == len(release['files']) and UI in paths and 'CSOLSupport.dll' in release['plugins']
            and 'RoomLink.dll' not in release['plugins'], 'Unexpected client or plugin inventory')
    replacements = {UI: ui, LINK: link}
    if studio:
        require(renderer is not None and shader is not None and isinstance(pins, dict)
                and pins.get('verified') is True and {'ui', 'renderer', 'shader'} <= pins.keys()
                and sha(envelope) == R14F_GAME and RENDERER in paths and LINK in paths
                and paths[LINK]['sha256'] == image(link)['sha256'] and 'Renderer_AVX2.dll' in release['plugins'],
                'Expected R14f, its room link and the reviewed studio inputs')
        check_studio_clients(ui, renderer, pins)
        replacements[RENDERER] = renderer
        release['resources'] = studio_resources(old['resources'], shader, pins['shader'])
    for name, path in replacements.items():
        paths[name] = dict(path=name, **image(path))
    release['files'] = [paths[p] for p in sorted(paths)]
    if studio:
        require({row['path']: row['sha256'] for row in release['files'] if row not in old['files']}
                == {UI: pins['ui'], RENDERER: pins['renderer']}, 'Unexpected game library changes')
    sources = []
    for row in release['files']:
        name = row['path']
        require(managed.CORE.fullmatch(name) and '..' not in name and 0 < row['bytes'] < 16*1024**2, 'Invalid core')
        original = publication / blob(row)
        source = checked(replacements.get(name, original), row)
        sources.append(dict(row, source=str(source)))
    require(sum(x['bytes'] for x in sources) <= 256*1024**2, 'Core update too large')
    for row in release['resources']:
        data = gzip.decompress(base64.b64decode(row['gzip'], validate=True))
        require(len(data) == row['bytes'] and sha(data) == row['sha256'], 'Inline resource mismatch')
    managed.verify_renderer_shader(release, sources)
    managed.verify_catalogs(release, sources)
    return old, release, sources


def prepare(publication, public, ui, link, version, sequence, sign, *, renderer=None, shader=None, pins=None):
    old, release, sources = compose(publication, public, ui, link, version, sequence,
                                    renderer=renderer, shader=shader, pins=pins)
    payload = json.dumps(release, ensure_ascii=False, separators=(',', ':')).encode()
    result = json.dumps(dict(payload=base64.b64encode(payload).decode(),
                             signature=base64.b64encode(sign(payload)).decode()), separators=(',', ':')).encode()
    require(verify(result, public) == release, 'Publication round trip')
    for row in sources:
        checked(row['source'], row)
    if shader is not None:
        checked(shader, next(row for row in release['resources'] if row['path'] == STUDIO))
    return result, [r for r in release['files'] if r not in old['files']]
