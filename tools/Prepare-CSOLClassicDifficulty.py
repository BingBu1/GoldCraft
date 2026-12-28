# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage the supplied legacy scenario set in a NEW cstrike directory, never over a server."""
import argparse
import hashlib
import json
from pathlib import Path

from csol_table_codec import class_table_codec

SURVIVAL = {"zs_lostcity": 50, "zs_trap": 50, "zs_2gate": 20,
            "zs_lostcityhard": 20, "zs_2gatehard": 20}
PURSUIT = {"zs_lastclue": 2, "zs_chaos": 7, "zs_deadend": 2,
           "zs_nightmare": 5, "zs_trace": 2, "zs_decoy": 2}


def unpack(data):
    if not data or len(data) % 8 or len(data) > 8 * 1024 * 1024:
        raise ValueError("invalid legacy table size")
    raw = class_table_codec(data, encrypt=False).rstrip(b"\0")
    if not raw or b"\0" in raw:
        raise ValueError("invalid legacy table text")
    return raw.splitlines(keepends=True)


def pack(rows):
    raw = b"".join(rows)
    data = class_table_codec(raw + b"\0" * (-len(raw) % 8), encrypt=True)
    if unpack(data) != rows:
        raise ValueError("table conversion changed original rows")
    return data


def rounds(data, count):
    # The host's positional reader expects a wall XP field before RewardRound.
    rows = unpack(data)
    keys = [line.split(b",", 1)[0].lower() for line in rows]
    if (keys[:2] != [b"gametype", b"roundtime"] or
            keys[2:4] not in ([b"wall", b"wall"], [b"wallbonusdmg", b"wallbonuspoint"]) or
            keys[4] != b"rewardround" or keys[5] not in (b"round", b"room") or
            [int(n) for n in keys[6:]] != list(range(1, count + 1))):
        raise ValueError("expected original six-row metadata and complete round sequence")
    return pack(rows[:4] + [b"wallexp,0\r\n"] + rows[4:])


def drops(data):
    rows = unpack(data)
    if len(rows) != 22 or any(len(line.split(b",")) != 7 for line in rows):
        raise ValueError("expected legacy drop fields plus comment")
    converted = []
    for index, line in enumerate(rows):
        item, rest = line.split(b",", 1)
        if index and int(item) != index:
            raise ValueError("unexpected legacy drop ID")
        # No overrides by grade and no modern special effect.
        converted.append(item + (b",0,0," if index else b",difficulty,dropeffect,") + rest)
    return pack(converted)


def inputs():
    yield "zbs_dropitem.cso", drops
    for name, count in (SURVIVAL | PURSUIT).items():
        yield f"zbs_{name}.cso", lambda data, n=count: rounds(data, n)
        prefixes = ["wave", "zt", "sp"]
        if name in PURSUIT:
            prefixes += ["sk", "trg", "map_trg"]
        if name == "zs_chaos":
            prefixes.append("rrr")
        if name == "zs_decoy":
            prefixes.append("evt")
        for prefix in prefixes:
            yield f"zbs_{prefix}_{name}.cso", None


def prepare(original):
    files = {}
    identity = hashlib.sha256()
    for name, convert in inputs():
        raw = (original / "maps" / name).read_bytes()
        identity.update(name.encode("ascii") + b"\0" + hashlib.sha256(raw).digest())
        if not raw or len(raw) % 8:
            raise ValueError(f"invalid table: {name}")
        files[name] = convert(raw) if convert else raw
    if identity.hexdigest() != "ab29ff2262343e5eeae956ebfe2d9bab23e40e383a9534837fe06edaae55c6ad":
        raise ValueError("mixed or different legacy scenario revision")
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, required=True, help="extracted legacy cstrike")
    parser.add_argument("--output", type=Path, required=True, help="new staging cstrike")
    args = parser.parse_args()
    files = prepare(args.original)
    # The original client uses the base HP.res panel, independent of map.
    background = (args.original / "resource/hud/zbs/zbslevelupbg.tga").read_bytes()
    if hashlib.sha256(background).hexdigest() != "1d411df6bd470622e9b74a8c89a93c5c5e8b94ec466a9b687263d1d1868b431a":
        raise ValueError("unexpected classic level panel")
    sound = (args.original / "sound/zombi/td_heal.wav").read_bytes()
    if hashlib.sha256(sound).hexdigest() != "adc72ef8cd33374aa74e66bae049eed5ed8bcb6814b849ab8af9a714751a4090":
        raise ValueError("unexpected classic upgrade sound")
    recovery = (args.original / "resource/zombi/directitem.tga").read_bytes()
    if hashlib.sha256(recovery).hexdigest() != "68eacf5700dcabb76460ed1c085df89ac952806c3879df9fc951c01730bd22ba":
        raise ValueError("unexpected classic medicine panel")
    buff = (args.original / "sound/zombi/td_buff.wav").read_bytes()
    if hashlib.sha256(buff).hexdigest() != "c410f7d64f3212fa4d0968cf623cc3306e3fa33ec4975482cbf0abb906cb7700":
        raise ValueError("unexpected classic medicine sound")
    output = args.output.resolve()
    if output.is_relative_to(args.original.resolve()):
        raise ValueError("staging must be separate from the supplied original")
    output.mkdir(parents=True, exist_ok=False)
    folder = output / "maps" / "classic"
    folder.mkdir(parents=True)
    receipt = {}
    for name, data in files.items():
        target = folder / name
        with target.open("xb") as stream:
            stream.write(data)
        if target.read_bytes() != data:
            raise OSError(f"short write: {name}")
        receipt[f"maps/classic/{name}"] = hashlib.sha256(data).hexdigest()
    for name, data in (("resource/csol/classic/v1/level.tga", background),
                       ("resource/csol/classic/v1/directitem.tga", recovery),
                       ("sound/zombi/TD_Heal.wav", sound),
                       ("sound/zombi/TD_Buff.wav", buff)):
        target = output / name
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as stream:
            stream.write(data)
        if target.read_bytes() != data:
            raise OSError(f"short write: {name}")
        receipt[name] = hashlib.sha256(data).hexdigest()
    print(json.dumps(receipt, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
