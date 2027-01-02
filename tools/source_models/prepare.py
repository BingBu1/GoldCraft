# SPDX-License-Identifier: GPL-3.0-or-later
"""RoomHost runs this once under its startup lock, outside the game / HTTP tree."""
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))


def plain(path):
    if path.resolve() != path or path.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f"Redirected model path {path}")
    return path


def digest(path):
    with plain(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def save(path, data):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        staging = Path(stream.name)
        stream.write(data)
    try:
        staging.replace(path)
    finally:
        staging.unlink(missing_ok=True)


def inputs(folder):
    files = {}
    for item in sorted(folder.rglob("*")):
        plain(item)
        if item.is_file():
            files[item.relative_to(folder).as_posix()] = digest(item)
    return files


def discover_model(folder, files):
    candidates = {name.lower() for name in files if name.lower().endswith((".mdl", ".vmdl_c"))}
    if not candidates:
        from source1 import Files
        for package in Files(folder).packages:
            candidates.update(name for name, _ in package.glob("*.mdl"))
    if len(candidates) == 1:
        return candidates.pop()
    prefix = folder.name[:2]
    if prefix in ("v_", "w_", "p_"):
        choices = [name for name in candidates if Path(name).name.startswith(prefix)]
        if len(choices) == 1:
            return choices[0]
    raise ValueError("Set source in model.json to select one model")


def build(folder, template, files, cache):
    from source1 import relative, source1
    from source2 import source2
    from studio import convert
    settings = folder / "model.json"
    options = json.loads(settings.read_text("utf-8-sig")) if settings.exists() else {}
    source = relative(options.get("source") or discover_model(folder, files))
    if source.endswith(".vmdl_c"):
        model = source2(folder, source, options, HERE / "vrf/Source2Viewer-CLI.exe", cache)
    elif source.endswith(".mdl"):
        model = source1(folder, source, options.get("diffuse"))
    else:
        raise ValueError("Expected .mdl or .vmdl_c")
    if "view" in options:
        if not folder.name.startswith("v_"):
            raise ValueError("Native view requires a first-person slot")
        from viewmodel import native_view
        return native_view(template.read_bytes(), model, folder, options["view"])
    return convert(template.read_bytes(), model, folder.name, options)


def prepare(server):
    source = plain(server / "SourceModels")
    cache = server / ".bingsang-rooms/source-models"
    plain(cache.parent)
    cache.mkdir(exist_ok=True)
    plain(cache)
    manifest = cache / "active.json"
    previous = json.loads(plain(manifest).read_bytes()) if manifest.exists() else {}
    active = {}
    log = []
    revision = [digest(p) for p in sorted(HERE.glob("*.py"))]
    for folder in sorted(source.iterdir()):
        slot = folder.name
        if not plain(folder).is_dir():
            continue
        if not re.fullmatch(r"[a-z0-9_]{1,42}", slot):
            raise ValueError(f"Invalid model slot {slot}")
        name = slot + ".mdl"
        target = name if slot.startswith(("v_", "w_", "p_")) else f"player/{slot}/{name}"
        template = plain(server / "cs/cstrike/models" / target)
        identity = digest(template)
        files = inputs(folder)
        stamp = hashlib.sha256(json.dumps([revision, identity, files]).encode()).hexdigest()
        old = previous.get(slot, {})
        usable = old.get("template") == identity and re.fullmatch("[a-f0-9]{64}", old.get("output", ""))
        if usable:
            saved = cache / (old["output"] + ".mdl")
            usable = saved.is_file() and digest(saved) == old["output"]
        if usable and old["input"] == stamp:
            active[slot] = old
            log.append(f"{slot} cached")
            continue
        try:
            result = build(folder, template, files, cache)
            if digest(template) != identity or inputs(folder) != files:
                raise ValueError("Files changed during model conversion")
            output = hashlib.sha256(result).hexdigest()
            save(cache / (output + ".mdl"), result)
            active[slot] = dict(template=identity, input=stamp, output=output)
            log.append(f"{slot} imported {len(result)} bytes")
        except Exception as error:
            if not usable:
                raise ValueError(f"{slot}: {error}") from error
            log.append(f"{slot} kept last valid model: {error}")
            active[slot] = old
    save(cache / "report.txt", "\n".join(log).encode("utf8"))
    save(manifest, json.dumps(active, indent=2).encode())
    retained = {info["output"] for info in active.values()}
    for item in cache.glob("*.mdl"):
        if re.fullmatch("[a-f0-9]{64}", item.stem) and item.stem not in retained and digest(item) == item.stem:
            item.unlink()


if __name__ == "__main__":
    root = HERE.parent
    try:
        prepare(root)
    except Exception as exc:
        save(plain(root / ".bingsang-rooms") / "model-error.txt", str(exc).encode("utf8"))
        raise
