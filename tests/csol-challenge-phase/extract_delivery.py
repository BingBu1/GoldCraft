# SPDX-License-Identifier: GPL-3.0-or-later
"""Extract the production GameRules and population reader for the cycle test."""
import argparse
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'csol-scenario-map-vote'))
from extract_client import extract


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--settings-source', type=Path, default=Path(__file__).resolve().parents[2] /
                        'native/csol/server/custom/gameplay_settings.cpp')
    args = parser.parse_args()
    text = args.source.read_text(encoding='utf-8-sig')
    methods = []
    for name in ('AdvanceCustomTime', 'PublishCustomTime'):
        signature = '    bool ' + name + '('
        if text.count(signature) != 1:
            raise ValueError('expected one definition of ' + name)
        method = extract(text, signature)
        if not method or method not in text:
            raise ValueError('invalid source excerpt')
        print(name, hashlib.sha256(method.encode()).hexdigest())
        methods.append(method)
    settings = args.settings_source.read_text(encoding='utf-8-sig')
    signature = 'std::optional<custom::MonsterPopulationControls> CSOL_ReadMonsterPopulation('
    if settings.count(signature) != 1:
        raise ValueError('expected one definition of the population reader')
    population = extract(settings, signature)
    print('CSOL_ReadMonsterPopulation', hashlib.sha256(population.encode()).hexdigest())
    with args.output.with_name('actual_population_rules.inc').open('x', encoding='utf-8', newline='\n') as file:
        file.write(population + '\n')
    with args.output.open('x', encoding='utf-8', newline='\n') as file:
        file.write('\n'.join(methods) + '\n')


if __name__ == '__main__':
    main()
