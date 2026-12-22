"""Exercise the actual staging code with original, generated directory fixtures only."""
import argparse
import hashlib
import importlib.util
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
SPEC = importlib.util.spec_from_file_location("machinegun_resources", ROOT / "tools/Prepare-CSOLMachinegunResources.py")
stage = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(stage)
MG, ROTARY = stage.CHRISTMAS_MODELS.values()
BASE = stage.MODELS + stage.SHELLS
COLLECTOR = None


def studio(name, version=10):
    """Minimum directories for the scanner. No playable geometry or copied model data."""
    data = bytearray(244)

    def allocate(length):
        offset = len(data)
        data.extend(bytes(length))
        return offset

    def write(at, *values):
        struct.pack_into("<" + "i" * len(values), data, at, *values)

    data[:4] = b"IDST"
    write(4, version)
    struct.pack_into("64s", data, 8, name.rsplit("/", 1)[1].encode("ascii"))
    count = 8 if name.startswith("models/v_m134") else 5 if name.startswith("models/v_") else 1
    bones = allocate(112)
    write(bones + 32, -1)
    seq = allocate(176 * count)
    group = allocate(104)
    for i in range(count):
        write(seq + i * 176 + 56, 1)
        write(seq + i * 176 + 120, 1, allocate(12))
    part = allocate(76)
    write(part + 64, 1, 1, allocate(112))
    attachments = allocate(88 * 3)
    tex, skin, pixels = allocate(80), allocate(4), allocate(4 + 768)
    texture = stage.OVERLONG_TEXTURE if name in stage.REBOUND_MODELS else "fixture.bmp"
    struct.pack_into("64s", data, tex, texture.encode("ascii"))
    write(tex + 68, 4, 1, pixels)
    write(140, 1, bones, 0, 0, 0, 0, count, seq, 1, group, 1, tex, pixels, 1, 1, skin, 1, part, 3, attachments)
    write(72, len(data))
    return bytes(data)


def changed(data, at, value):
    out = bytearray(data)
    struct.pack_into("<i", out, at, value)
    return bytes(out)


def fixtures():
    return {name: studio(name) for name in BASE + MG + ROTARY}


def select(files):
    def read(name):
        if name not in files:
            raise FileNotFoundError(name)
        return files[name]
    return stage.select_models(read)


class MachinegunResources(unittest.TestCase):
    def test_combinations(self):
        for enabled in ((), MG, ROTARY, MG + ROTARY):
            with self.subTest(enabled=enabled):
                files = {k: v for k, v in fixtures().items() if k in BASE + enabled}
                models, rejected = select(files)
                self.assertEqual(models, stage.MODELS + enabled)
                for key, names in stage.CHRISTMAS_MODELS.items():
                    self.assertEqual(key in rejected, names[0] not in enabled)
                    if key in rejected:
                        self.assertEqual(rejected[key]["incompatible"], list(names))

    def test_incomplete_or_incompatible_triplet(self):
        for family, members in stage.CHRISTMAS_MODELS.items():
            other = MG if members == ROTARY else ROTARY
            for index, name in enumerate(members):
                normal = stage.MODELS[(3 if members == ROTARY else 0) + index]
                for bad in (None, studio(name, 20), studio(name, 21), studio(normal), b"IDST", studio(name)[:-1]):
                    with self.subTest(name=name, length=bad and len(bad)):
                        files = fixtures()
                        if bad is None:
                            del files[name]
                        else:
                            files[name] = bad
                        models, rejected = select(files)
                        self.assertEqual(models, stage.MODELS + other)
                        self.assertEqual(rejected[family]["incompatible"], [name])

    def test_only_verified_nonstandard_inputs_reach_directory_checks(self):
        self.assertEqual({k: v[0] for k, v in stage.VERIFIED_STUDIO.items()},
                         {MG[0]: 20, MG[2]: 20, ROTARY[2]: 21})
        files = fixtures()
        originals = {}
        for name, (version, _) in stage.VERIFIED_STUDIO.items():
            data = files[name] = studio(name, version)
            originals[name] = (version, stage.sha(data))
        with patch.object(stage, "VERIFIED_STUDIO", originals):
            self.assertEqual(select(files), (stage.MODELS + MG + ROTARY, {}))
            corrupt = changed(files[MG[0]], 100, 123)
            self.assertEqual(select(files | {MG[0]: corrupt})[0], stage.MODELS + ROTARY)
            truncated = changed(files[ROTARY[2]], 168, -1)
            originals[ROTARY[2]] = (21, stage.sha(truncated))
            self.assertEqual(select(files | {ROTARY[2]: truncated})[0], stage.MODELS + MG)

    def test_directory_bounds(self):
        name = ROTARY[0]
        good = studio(name)
        seq = struct.unpack_from("<i", good, 168)[0]
        tex = struct.unpack_from("<i", good, 184)[0]
        part = struct.unpack_from("<i", good, 208)[0]
        for offset, value in ((72, 0), (140, 0), (140, 129), (144, 0), (148, -1), (156, 200000),
                              (164, 7), (168, -1), (172, 2), (180, 0), (184, 0), (188, -1),
                              (192, -1), (196, 0), (200, 1), (204, 0), (208, len(good)),
                              (212, 2), (216, len(good)), (seq + 48, 1), (seq + 56, 0),
                              (seq + 120, 0), (seq + 124, 0), (seq + 156, 1), (tex + 68, -1),
                              (tex + 72, 0), (tex + 76, len(good)), (part + 64, 0), (part + 72, 0)):
            with self.subTest(offset=offset):
                files = fixtures()
                files[name] = changed(good, offset, value)
                models, rejected = select(files)
                self.assertEqual(models, stage.MODELS + MG)
                self.assertEqual(rejected["m134xmas"]["incompatible"], [name])
                self.assertEqual(rejected["m134xmas"]["modelVersions"][name], None if offset == 72 else 10)

    def test_invalid_mandatory_input_fails(self):
        for name in BASE:
            files = fixtures()
            files[name] = studio(name, 20)
            with self.assertRaises(ValueError):
                select(files)
        with self.assertRaises(ValueError):
            stage.source_path(ROOT, "../other/file")

    def test_rejects_source_swaps_redirects_extras_and_omissions(self):
        ok = [dict(path=name, source=name) for name in MG]
        stage.check_model_sources(ok, MG)
        for entries in (ok[:-1], ok + ok[:1], ok + [dict(path="other.mdl", source="other.mdl")],
                        [dict(path=MG[0], source=MG[1]), dict(path=MG[1], source=MG[0]), ok[2]],
                        [dict(path=MG[0], source=MG[0], content="redirect"), *ok[1:]]):
            with self.assertRaises(ValueError):
                stage.check_model_sources(entries, MG)

    def test_staged_closure(self):
        for enabled in ((), MG, ROTARY, MG + ROTARY):
            with self.subTest(enabled=enabled), tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
                source, output = Path(directory) / "common", Path(directory) / "output"

                def put(name, data=b"fixture"):
                    dest = source / name
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    dest.write_bytes(data)

                for name in BASE + MG + ROTARY:
                    version = 10 if name in BASE + enabled or not name.startswith("models/w_") else 20
                    put(name, studio(name, version))
                for sound in stage.SOUNDS:
                    put("sound/weapons/" + sound + ".wav")
                put("events/mg3.sc")
                put("events/m134.sc")
                put("events/m134fa.sc", b"")
                for family in ("mg3", "m134", *stage.CHRISTMAS_MODELS):
                    put(f"sprites/weapon_{family}.txt", b"1\nammo 640 640hud7 0 0 10 10\n")
                put("sprites/640hud7.spr")
                put(stage.TEXTURE_DIRECTORY + stage.OVERLONG_TEXTURE)
                expected = stage.MODELS + enabled + stage.SHELLS

                def collect(collector, path, *models, option="--json"):
                    self.assertEqual(models, expected)
                    self.assertEqual((path, option), (source, "--relocatable-json") if path == source
                                     else (output, "--json"))
                    if COLLECTOR:
                        return real(collector, path, *models, option=option)
                    tex = stage.OVERLONG_TEXTURE if path == source else stage.TEXTURE_ALIAS
                    return [dict(path=n, source=n) for n in models + (stage.TEXTURE_DIRECTORY + tex,)]

                real = stage.collect
                with patch.object(stage, "collect", side_effect=collect) as call:
                    receipt = stage.stage(source, COLLECTOR, output)
                    self.assertEqual(call.call_count, 2)
                self.assertEqual(receipt["models"], stage.MODELS + enabled)
                by_path = {row["path"]: row["sha256"] for row in receipt["files"]}
                self.assertEqual({name for name in by_path if name.endswith(".mdl")}, set(expected))
                for name in expected:
                    self.assertEqual((source / name).read_bytes(), (output / name).read_bytes())
                    self.assertEqual(by_path[name], hashlib.sha256((source / name).read_bytes()).hexdigest())
                with self.assertRaises(ValueError):
                    stage.stage(source, COLLECTOR, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--collector", type=Path, help="Exercise both passes with an existing csol_resources executable.")
    args = parser.parse_args()
    if args.collector:
        COLLECTOR = args.collector.resolve(strict=True)
    unittest.main(argv=[sys.argv[0]], verbosity=2)
