#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Extract exact runtime methods for genuine SDK motion tests; never compile."""
from pathlib import Path
import argparse
import hashlib
import json
import re


def function(raw: bytes, signature: bytes):
    """Return one exact function, ignoring braces in comments and literals."""
    matches = [m.start() for m in re.finditer(re.escape(signature), raw)]
    if len(matches) != 1:
        raise ValueError((signature.decode(), len(matches)))
    start = matches[0]
    brace = raw.index(b'{', start)
    i, depth, state = brace, 0, 'code'
    while i < len(raw):
        a, b = raw[i:i + 1], raw[i:i + 2]
        if state == 'line':
            if a == b'\n':
                state = 'code'
        elif state == 'block':
            if b == b'*/':
                state = 'code'
                i += 1
        elif state in ('"', "'"):
            if a == b'\\':
                i += 1
            elif a.decode('latin1') == state:
                state = 'code'
        elif b == b'//':
            state = 'line'
            i += 1
        elif b == b'/*':
            state = 'block'
            i += 1
        elif a in (b'"', b"'"):
            state = a.decode('latin1')
        elif a == b'{':
            depth += 1
        elif a == b'}':
            depth -= 1
            if depth == 0:
                return start, i + 1, raw[start:i + 1]
        i += 1
    raise ValueError('Unterminated function: ' + signature.decode())


def generate(source: Path, output: Path):
    output.mkdir(parents=True, exist_ok=False)
    runtime = source / 'native/csol/server/scenario/core/scenario_player_runtime.cpp'
    equipment = source / 'native/csol/scenario/core/equipment.cpp'
    pieces = []

    def extract(path, signature):
        raw = path.read_bytes()
        start, end, body = function(raw, signature.encode())
        pieces.append(dict(source=str(path), sourceSha256=hashlib.sha256(raw).hexdigest(),
                           begin=start, end=end, signature=signature,
                           sha256=hashlib.sha256(body).hexdigest()))
        return body

    fixture = source / 'tests/csol-player-frost/sdk_fixture.hpp'
    result = b'#include "' + fixture.as_posix().encode() + b'"\n'
    result += b'namespace {\nstd::uint32_t nextStatusLabel = 1;\n'
    result += extract(runtime, 'float AddonProductAdd(') + b'\n}\n'
    for name, prefix in [
        ('Resolve', 'std::shared_ptr<CSOLScenarioPlayerRuntimeState> '),
        ('Find', 'std::shared_ptr<const CSOLScenarioPlayerRuntimeState> '),
        ('Find', 'const CSOLScenarioPlayerRuntimeState* '),
        ('InstallSkillLabel', 'std::int32_t '), ('RemoveSkillLabel', 'bool '),
        ('UpdatePlayerBuffs', 'bool '), ('MonsterTrapActive', 'bool '),
        ('ResetMonsterSkillState', 'bool '),
        ('ApplyMonsterTrapMovement', 'bool '), ('CheckMonsterAddon13', 'bool '), ('TryMonsterTrap', 'bool '),
        ('InstallStatBuff', 'std::uint64_t '),
    ]:
        result += extract(runtime, prefix + 'CCSOLScenarioPlayerRuntime::' + name + '(') + b'\n'
    result += b'namespace csol::scenario {\n' + extract(equipment, 'float EquipmentAddon::Parameter(') + b'\n}\n'
    for name in ['sdk_edges.inc', 'sdk_tests.inc']:
        result += b'#include "' + (source / 'tests/csol-player-frost' / name).as_posix().encode() + b'"\n'
    target = output / 'sdk_main.cpp'
    target.write_bytes(result)
    report = dict(pieces=pieces, output=str(target), outputSha256=hashlib.sha256(result).hexdigest(),
                  allMethodsByteIdentical=True,
                  boundary='Actual SDK/runtime headers, exact runtime methods and complete motion TU. '
                  'Registry admission, session Active, ResetMaxSpeed and label transport are controlled. '
                  'Unrelated gameplay/protection virtuals abort. No full Rules, inventory, message writer, '
                  'spawn hook or engine execution is claimed.')
    (output / 'extraction.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return target


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    print(generate(args.source.resolve(strict=True), args.output.resolve()))
