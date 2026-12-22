"""Stage the host-compatible MG3 and M134 download closure from an original common root."""
import argparse
import hashlib
import json
import re
from pathlib import Path
import stat
import struct
import subprocess

from csol_material_stage import prepare_materials, resource_name

ROOT = Path(__file__).resolve().parent.parent
MODELS = tuple(f"models/{kind}_{name}.mdl" for name in ("mg3", "m134") for kind in "vpw")
SHELLS = ("models/shell762.mdl", "models/shell762_m134.mdl", "models/shell762_m134_01.mdl")
OVERLONG_TEXTURE = "#256255M134pCopyright(C)[2009]NEXON&Valve_Corp_AllRightsRes.bmp"
TEXTURE_ALIAS = "#256255m134_pw.bmp"
TEXTURE_DIRECTORY = "models/texture/"
REBOUND_MODELS = ("models/p_m134.mdl", "models/w_m134.mdl")
CHRISTMAS_MODELS = {
    "mg3xmas": ("models/v_mg3_xmas.mdl", "models/p_mg3_xmas.mdl", "models/w_mg3_xmas.mdl"),
    "m134xmas": ("models/v_m134_xmas.mdl", "models/p_m134_xmas.mdl", "models/w_m134_xmas.mdl"),
}
SOUNDS = (
    "mg3-1", "m134-1", "mg3_open", "mg3_clipout", "mg3_clipin", "mg3_close", "mg3_cliplock",
    "m134_pinpull", "m134_clipoff", "m134_clipon", "m134_spinup", "m134_spindown",
)
ATLAS_NAMES = frozenset(("640hud7", "640hud28", "640hud34", "640hud35", "640hud43", "crosshairs"))


def verified_studio_inputs():
    # Same three known files as the dedicated server. Version alone is insufficient.
    table = ROOT / "native/csol/weapons/machinegun_models.inc"
    allowed = {}
    for line in table.read_text(encoding="ascii").splitlines():
        match = re.fullmatch(r'\{"(models/[vpw]_(?:mg3|m134)_xmas\.mdl)", (20|21), "([a-f0-9]{64})"\},', line)
        if not match or match[1] in allowed:
            raise ValueError("Invalid machine gun Studio file table")
        allowed[match[1]] = (int(match[2]), match[3])
    return allowed


VERIFIED_STUDIO = verified_studio_inputs()


def sha(data):
    return hashlib.sha256(data).hexdigest()


def studio_header(data):
    if len(data) < 244 or data[:4] != b"IDST" or struct.unpack_from("<i", data, 72)[0] != len(data):
        raise ValueError("Invalid Studio file")
    return struct.unpack_from("<i", data, 4)[0]


def validate_studio(data, model):
    """Check identity and the public Studio directories before both collector passes."""
    version = studio_header(data)
    if version != 10 and VERIFIED_STUDIO.get(model) != (version, sha(data)):
        raise ValueError("Unsupported Studio version: " + model)

    if data[8:72].split(b"\0", 1)[0].lower() != model.rsplit("/", 1)[1].encode("ascii"):
        raise ValueError("Unexpected internal Studio model name: " + model)

    def extent(offset, count, stride, minimum=0, maximum=None):
        if (count < minimum or (maximum is not None and count > maximum)
                or count and (offset < 244 or offset + count * stride > len(data))):
            raise ValueError("Studio directory out of bounds: " + model)

    # regamedll/engine/studio.h, 32-bit studiohdr_t and table record sizes.
    (bones, bone_at, controls, control_at, boxes, box_at, sequences, seq_at,
     groups, group_at, textures, tex_at, pixels, refs, skins, skin_at, parts,
     part_at, attachments, attach_at) = struct.unpack_from("<20i", data, 140)
    view = model.startswith("models/v_")
    rotary = model.startswith("models/v_m134")
    extent(bone_at, bones, 112, 1, 128)
    extent(control_at, controls, 24, 0, 8)
    extent(box_at, boxes, 32)
    extent(seq_at, sequences, 176, (8 if rotary else 5) if view else 1, 2048)
    extent(group_at, groups, 104, 1, 1)
    extent(tex_at, textures, 80, 1, 100)
    extent(pixels, 1, 1)
    if refs < 1 or skins < 1:
        raise ValueError("Missing Studio skins: " + model)
    extent(skin_at, refs * skins, 2)
    extent(part_at, parts, 76, 1, 32)
    extent(attach_at, attachments, 88, (3 if rotary else 2) if view else 0)
    for index in range(parts):
        count, _, offset = struct.unpack_from("<iii", data, part_at + 76 * index + 64)
        extent(offset, count, 112, 1, 32)
    for index in range(textures):
        width, height, offset = struct.unpack_from("<iii", data, tex_at + 80 * index + 68)
        if width < 1 or height < 1 or offset < pixels:
            raise ValueError("Invalid Studio texture: " + model)
        extent(offset, width * height + 768, 1)
    for index in range(sequences):
        at = seq_at + 176 * index
        events, event_at, frames = struct.unpack_from("<iii", data, at + 48)
        blends, anim_at = struct.unpack_from("<ii", data, at + 120)
        if frames < 1 or blends < 1 or struct.unpack_from("<i", data, at + 156)[0] != 0:
            raise ValueError("Invalid or external Studio sequence: " + model)
        extent(event_at, events, 76, 0, 1024)
        extent(anim_at, blends * bones, 12)


def source_path(source, name):
    resource_name(name, 128)
    path = source
    for part in name.split("/"):
        path = path / part
        try:
            info = path.lstat()
        except FileNotFoundError:
            return None
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError("Resource link: " + name)
    if not stat.S_ISREG(info.st_mode) or path.resolve(strict=True) != path:
        raise ValueError("Invalid source path: " + name)
    return path


def select_models(read):
    models = list(MODELS)
    for model in (*MODELS, *SHELLS):
        data = read(model)
        validate_studio(data, model)
        if model in REBOUND_MODELS:
            verify_texture_slot(data)

    blocked = {}
    for family, members in CHRISTMAS_MODELS.items():
        seen, incompatible = {}, []
        for model in members:
            seen[model] = None
            try:
                data = read(model)
            except FileNotFoundError:
                incompatible.append(model)
                continue
            try:
                seen[model] = studio_header(data)
                validate_studio(data, model)
            except ValueError:
                incompatible.append(model)
        if incompatible:
            blocked[family] = dict(modelVersions=seen, incompatible=incompatible, included=False)
        else:
            models.extend(members)
    return tuple(models), blocked


def check_model_sources(entries, expected):
    models = [entry for entry in entries if entry["path"].lower().endswith(".mdl")]
    if (len(models) != len(expected) or {e["path"] for e in models} != set(expected)
            or any(e.get("source") != e["path"] or "content" in e for e in models)):
        raise ValueError("Missing, additional or redirected model dependency")


def verify_texture_slot(data):
    count, offset = struct.unpack_from("<ii", data, 180)
    if count != 1 or offset < 244 or offset + 80 > len(data):
        raise ValueError("Review changed M134 texture table")
    name = data[offset:offset + 64].split(b"\0", 1)[0].decode("ascii")
    if name != OVERLONG_TEXTURE:
        raise ValueError("Review changed M134 texture slot 0")


def hud_list(data):
    lines = data.decode("ascii").splitlines()
    if not lines or int(lines[0]) != len(lines) - 1:
        raise ValueError("Invalid weapon HUD list")
    result = [lines[0]]
    atlases = set()
    for line in lines[1:]:
        item, resolution, name, *rect = line.split()
        if (item not in {"weapon", "weapon_s", "ammo", "crosshair", "autoaim"} or resolution != "640"
                or name not in ATLAS_NAMES or len(rect) != 4 or any(not v.isdecimal() for v in rect)):
            raise ValueError("Invalid weapon HUD record: " + line)
        atlases.add(name)
        alias = "640hud7_v2" if name == "640hud7" else name
        result.append(" ".join((item, resolution, "csol/" + alias, *rect)))
    return ("\n".join(result) + "\n").encode("ascii"), atlases


def collect(collector, root, *models, option="--json"):
    process = subprocess.run([str(collector), str(root), option, *models], capture_output=True,
                             text=True, encoding="utf-8", check=True)
    return json.loads(process.stdout)


def stage(source, collector, output):
    if (output.exists() or output.resolve() != output or ".." in output.parts
            or not output.is_relative_to(ROOT / "build")):
        raise ValueError("Use a fresh build directory")
    for p in (source, *source.parents, output, *output.parents):
        if p.is_symlink() or (p.exists() and
                getattr(p.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
            raise ValueError("Reparse point in resource path")
    if not source.is_dir() or source.resolve(strict=True) != source:
        raise ValueError("Use a canonical common directory")
    inputs = {}

    def read(name):
        path = source_path(source, name)
        if path is None:
            raise FileNotFoundError(name)
        data = path.read_bytes()
        record = dict(bytes=len(data), sha256=sha(data))
        if inputs.setdefault(name, record) != record:
            raise ValueError("Input changed during staging: " + name)
        return data

    models, blocked = select_models(read)
    expected = (*models, *SHELLS)
    entries = collect(collector, source, *expected, option="--relocatable-json")
    check_model_sources(entries, expected)
    old, new = TEXTURE_DIRECTORY + OVERLONG_TEXTURE, TEXTURE_DIRECTORY + TEXTURE_ALIAS
    previous = [entry for entry in entries if entry["path"] == old]
    if previous != [{"path": old, "source": old}]:
        raise ValueError("Review changed external M134 texture dependency")
    entries.remove(previous[0])
    entries.append(dict(path=new, source=old))
    for model in REBOUND_MODELS:
        path = model.removesuffix(".mdl") + ".json"
        if source_path(source, path) is not None:
            raise ValueError("Review existing model sidecar before rebinding: " + path)
        entries.append(dict(path=path, content=json.dumps(
            {"bindTex": [{"texIndex": 0, "texName": TEXTURE_ALIAS}]}, separators=(",", ":"))))
    payloads, conversions = prepare_materials(entries, read)
    if payloads[new] != read(old):
        raise ValueError("M134 alias bytes changed")

    for sound in SOUNDS:
        path = f"sound/weapons/{sound}.wav"
        payloads[path] = read(path)
    for event in ("mg3", "m134", "m134fa"):
        path = f"events/{event}.sc"
        raw = read(path)
        # ReHLDS assigns an event index from the file. The compiled handler
        # consumes it. A comment lets v4 include the originally empty file.
        if event == "m134fa" and not raw:
            raw = b"// CSOL M134 native stop event.\n"
        payloads[path] = raw

    atlas_names = set()
    for family in ("mg3", "m134", *CHRISTMAS_MODELS):
        list_path = f"sprites/weapon_{family}.txt"
        data, atlases = hud_list(read(list_path))
        payloads[f"sprites/csol/weapon_{family}_v2.txt"] = data
        atlas_names.update(atlases)
    for name in sorted(atlas_names):
        alias = "640hud7_v2" if name == "640hud7" else name
        payloads[f"sprites/csol/{alias}.spr"] = read(f"sprites/{name}.spr")

    for name, data in payloads.items():
        resource_name(name)
        if not data:
            raise ValueError("Empty download: " + name)
    # Do not place any transformed content beside original assets.
    output.mkdir(parents=True)
    for name, data in sorted(payloads.items()):
        path = output / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    dependencies = collect(collector, output, *expected)
    check_model_sources(dependencies, expected)
    if any(entry["path"] not in payloads for entry in dependencies) or old in {
        entry["path"] for entry in dependencies
    }:
        raise ValueError("Prepared model closure does not resolve")
    for model in expected:
        if sha((output / model).read_bytes()) != inputs[model]["sha256"]:
            raise ValueError("Model changed in staging: " + model)
    return dict(models=models, shells=SHELLS, unavailableVariants=blocked, inputs=inputs,
                hostTextureAlias=dict(source=old, target=new, models=REBOUND_MODELS, sha256=sha(payloads[new])),
                hostEventMarker="events/m134fa.sc", materialConversions=conversions,
                files=[dict(path=name, bytes=len(data), sha256=sha(data)) for name, data in sorted(payloads.items())])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--collector", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = args.output.absolute()
    manifest = output.with_suffix(".manifest.json")
    if manifest.exists():
        raise ValueError("Manifest path already exists")
    receipt = stage(args.source.absolute(), args.collector.resolve(strict=True), output)
    with manifest.open("x", encoding="utf-8") as file:
        json.dump(receipt, file, ensure_ascii=False, indent=2)
        file.write("\n")
    print(json.dumps({key: receipt[key] for key in ("models", "unavailableVariants")}))
    print(f"{len(receipt['files'])} files in the staged pack")


if __name__ == "__main__":
    main()
