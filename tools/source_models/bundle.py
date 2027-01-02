# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the offline x64 importer for the Windows room host from pinned archives."""
import argparse
import hashlib
from pathlib import Path
import shutil
from zipfile import ZipFile

# Windows x64 Python 3.11.9 embeddable, NumPy 2.2.6/Pillow 12.3.0 cp311 wheels,
# REDxEYE/SourceIO 6.1.0 and ValveResourceFormat CLI 21.2.
PACKAGES = {
    "python.zip": "009d6bf7e3b2ddca3d784fa09f90fe54336d5b60f0e0f305c37f400bf83cfd3b",
    "np.zip": "e8213002e427c69c45a52bbd94163084025f533a55a59d6f9c5b820774ef3303",
    "pil.zip": "8e95e1385e4998ae9694eeaa4730ba5457ff61185b3a55e2e7bea0880aef452a",
    "sio.zip": "dbfb12ec8904e5ccb5b109fe424317a76a4d8530075d9b5bcea3fab51d932da2",
    "vrf.zip": "baf2c34a5d6a7b8424a9f67444823871bdf585f3a3be8d1bd1c2e92974da41ba",
}


def build(packages, output):
    for name, expected in PACKAGES.items():
        if hashlib.sha256((packages / name).read_bytes()).hexdigest() != expected:
            raise ValueError(f"Incorrect archive {name}")
    output.mkdir()
    for name in PACKAGES:
        with ZipFile(packages / name) as archive:
            for entry in archive.namelist():
                if "/tests/" in entry or "/blender_bindings/" in entry or "/pylib/linux/" in entry or "/pylib/macos/" in entry:
                    continue
                archive.extract(entry, output / "vrf" if name == "vrf.zip" else output)
    src = Path(__file__).resolve().parent
    for path in [src.parent / "cryoffear_studio.py", *src.glob("*.py")]:
        if path.name != "bundle.py":
            shutil.copyfile(path, output / path.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("packages", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build(args.packages, args.output)
