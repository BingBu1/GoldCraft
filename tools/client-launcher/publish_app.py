"""Issue a signed Windows launcher update into a local staging directory."""
import argparse
from base64 import b64encode, b64decode
import ctypes as ct
from hashlib import sha256
import json
import os
from pathlib import Path
import re
from tempfile import NamedTemporaryFile

from cryptography.hazmat.primitives import serialization, hashes
from cryptography.hazmat.primitives.asymmetric import padding, rsa

ROOT = Path(__file__).resolve().parents[2]
PRODUCT = "BingSang.Launcher.win-x64.v1"
BLOCK = 4 << 20
LIMIT = 256 << 20


def file_version(file):
    lib = ct.WinDLL("version")
    size = lib.GetFileVersionInfoSizeW(str(file), None)
    buf = ct.create_string_buffer(size)
    if not size or not lib.GetFileVersionInfoW(str(file), 0, size, buf):
        raise ValueError("Missing file version")

    def value(name):
        ptr = ct.c_void_p()
        n = ct.c_uint()
        if not lib.VerQueryValueW(buf, name, ct.byref(ptr), ct.byref(n)):
            raise ValueError("Missing version property " + name)
        return ptr.value

    prefix = "\\StringFileInfo\\000004b0\\"
    for name, text in [("OriginalFilename", "冰桑启动器.dll"), ("ProductName", "冰桑启动器")]:
        if ct.wstring_at(value(prefix + name)) != text:
            raise ValueError("Wrong launcher identity")
    fixed = (ct.c_uint32 * 4).from_address(value("\\"))
    if fixed[0] != 0xFEEF04BD:
        raise ValueError("Invalid version record")
    return ".".join(str(n) for word in fixed[2:] for n in (word >> 16, word & 65535))


def plain(path):
    path = path.absolute()
    if path.resolve() != path or any(p.is_symlink() or p.is_junction() for p in (path, *path.parents)):
        raise ValueError("Refusing links or redirects")
    return path


def atomic(path, body):
    with NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        temp = Path(stream.name)
        try:
            stream.write(body)
            stream.flush()
            os.fsync(stream.fileno())
            stream.close()
            temp.replace(plain(path))
        finally:
            stream.close()
            temp.unlink(missing_ok=True)


def verify(data, public):
    if len(data) > 32768:
        raise ValueError("Oversized app manifest")
    signed = json.loads(data)
    payload = b64decode(signed["payload"], validate=True)
    signature = b64decode(signed["signature"], validate=True)
    public.verify(signature, payload, padding.PKCS1v15(), hashes.SHA256())
    return json.loads(payload)


def release(exe, bundle, private, output):
    exe, bundle, private, output = map(plain, (exe, bundle, private, output))
    if not any(output.is_relative_to(ROOT / folder) for folder in ("build", "server-packages")):
        raise ValueError("Use a local build or server-packages staging folder")
    if any(p.is_relative_to(output) for p in (exe, bundle, private)):
        raise ValueError("Do not put inputs in the publication")
    size = exe.stat().st_size
    if not 0 < size <= LIMIT:
        raise ValueError("Invalid image size")
    version = file_version(exe)
    config = json.loads(bundle.read_bytes())
    if not re.fullmatch("[0-9a-f]{64}", config["bundleId"]):
        raise ValueError("Invalid distribution channel")
    public = serialization.load_pem_public_key(config["publicKeyPem"].encode())
    signer = serialization.load_pem_private_key(private.read_bytes(), password=None)
    if not isinstance(signer, rsa.RSAPrivateKey) or signer.public_key() != public:
        raise ValueError("The signing key does not match the embedded public key")
    output.mkdir(parents=True, exist_ok=True)
    parts = plain(output / "parts")
    parts.mkdir(exist_ok=True)
    manifest = plain(output / "app.json")
    previous = verify(manifest.read_bytes(), public) if manifest.exists() else None
    if previous and (previous["product"] != PRODUCT or previous["bundleId"] != config["bundleId"] or
                     tuple(map(int, previous["version"].split("."))) > tuple(map(int, version.split(".")))):
        raise ValueError("Wrong channel or version rollback")
    chunks = []
    digest = sha256()
    with exe.open("rb") as stream:
        while block := stream.read(BLOCK):
            digest.update(block)
            name = sha256(block).hexdigest()
            chunks.append(name)
            dest = plain(parts / (name + ".bin"))
            if not dest.exists():
                atomic(dest, block)
            if dest.stat().st_size != len(block) or dest.read_bytes() != block:
                raise ValueError("A published part changed")
        if stream.tell() != size or file_version(exe) != version:
            raise ValueError("Executable changed during issue")
    doc = dict(product=PRODUCT, bundleId=config["bundleId"], version=version,
               bytes=size, sha256=digest.hexdigest(), parts=chunks)
    if previous and previous["version"] == version and previous != doc:
        raise ValueError("Increment the version before issuing different bytes")
    payload = json.dumps(doc, separators=(",", ":")).encode()
    signature = signer.sign(payload, padding.PKCS1v15(), hashes.SHA256())
    envelope = json.dumps(dict(payload=b64encode(payload).decode(),
                               signature=b64encode(signature).decode())).encode()
    if verify(envelope, public) != doc:
        raise ValueError("Signature check failed")
    atomic(manifest, envelope)
    print(version, size, doc["sha256"], len(chunks), "parts")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("exe", "bundle", "private", "output"):
        parser.add_argument("--" + option, type=Path, required=True)
    release(**vars(parser.parse_args()))
