"""Export original CSOL map cards for GoldCraft's authoritative end-map vote.

The menu uses the supplied modern GameUI's measured card layout and original
images/font and continuous scrolling. Multiplayer ballots, counts and countdown
are GoldCraft policy. The animated ModeBg.bik background is not exported or emulated.
"""
import argparse
import csv
import hashlib
import importlib.util
import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parent.parent
GAMEUI = 'bd31fdf1c4ee795bf24de64ab28a6fcf0671c86db485ff3d563cbd505aa48770'
MAPS = [(74, 'zs_lostcity'), (75, 'zs_2gate'), (76, 'zs_trap'),
        (77, 'zs_lastclue'), (85, 'zs_chaos'), (98, 'zs_deadend'), (101, 'zs_nightmare'),
        (106, 'zs_trace'), (113, 'zs_decoy'), (146, 'zs_evacuate1'), (255, 'at_attack')]
spec = importlib.util.spec_from_file_location('character_menu_exporter',
    Path(__file__).with_name('Prepare-CSOLCharacterMenu.py'))
kv_module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(kv_module)

MAX_CHOICES = 30  # map_vote.hpp
CHALLENGES = (
    (60201, 'zs_lostcitythirty', '失落之城·深渊', '本服自定义，固定第 5 档（地狱）。\n失落之城第 1 至 30 关，共 30 关。',
     '72c56650bc2031d767e6a50185199e35514f70904c83a8058b59baf1719fb471'),
    (60202, 'zs_lostcitythirtyhard', '失落之城·黑暗深渊', '本服自定义，固定第 6 档（炼狱）。\n失落之城第 11 至 40 关，共 30 关。',
     '72c56650bc2031d767e6a50185199e35514f70904c83a8058b59baf1719fb471'),
    (60203, 'zs_2gatehardagain', '黑暗之门·噩梦再临', '本服自定义，固定第 6 档（炼狱）。\n黑暗之门噩梦版，共 20 关。',
     'e1732c50f9abac967bcee014f20d9445eeabbe4fd3cd131f83ab64f01880a861'),
    (60204, 'zs_trapmax', '地狱围栏·噩梦', '本服自定义，固定第 4 档（噩梦）。\n地狱围栏长关版，共 50 关。',
     'f3b29395db1de7bf2d57ad7e50a0b57169f561cc103271350d367f21cfd927eb'),
    (60205, 'zs_trapagain', '地狱围栏·深渊', '本服自定义，固定第 5 档（地狱）。\n地狱围栏长关版，共 50 关。',
     'f3b29395db1de7bf2d57ad7e50a0b57169f561cc103271350d367f21cfd927eb'),
    (60206, 'zs_lastcluemax', '异乱之战·噩梦MAX', '本服自定义，固定第 6 档（炼狱）。\n沿用异乱之战的 2 关追击路线。',
     '74e9a5490d15dd057a95ca1ff509d87510c1fa51fa651662c676ed93cf6805df'),
    (60207, 'zs_chaosmax', '生化魔方·噩梦MAX', '本服自定义，固定第 6 档（炼狱）。\n沿用生化魔方的 7 关随机路线。',
     '1095b476d245ddec82c43c05b5215731d92b4621ce1039b37d00cb6a74db6a28'),
    (60208, 'zs_deadend_max', '穷途末路·噩梦MAX', '本服自定义，固定第 6 档（炼狱）。\n沿用穷途末路的 2 关追击路线。',
     '10ebdbd91fa947ad59dc7c61f58813d4c46ddd36cdecefa59d0100d9d25071f1'),
)
EVENT_MAPS = (
    (60101, 'zs_nightmare_event', 'cso_nightmare_kr', '泰迪熊'),
    (60102, 'zs_nightmare_lightzombie', 'cso_nightmare_lightzombie', '僵尸少女'),
)


def classic_survival_cards(maps):
    """Keep the current maps in their original slots and append their classic rulesets."""
    variants = {74: ('zs_lostcity', 50), 75: ('zs_2gate', 20), 76: ('zs_trap', 50)}
    output = []
    classic = []
    for card in maps:
        if card['id'] not in variants:
            output.append(card)
            continue
        bsp, rounds = variants[card['id']]
        if card['map'] != bsp:
            raise ValueError('Unexpected survival map for ID ' + str(card['id']))
        name = card['name'].removesuffix('[求生]')
        output.append(dict(card, name=name + '·现行5关'))
        classic.append(dict(card, id=16000 + card['id'], map=bsp + '_classic',
                            name=f'{name}·原版{rounds}关'))
    merged = output + classic
    if (len(classic) != len(variants) or len(merged) > MAX_CHOICES
            or len({card['id'] for card in merged}) != len(merged)
            or len({card['map'] for card in merged}) != len(merged)):
        raise ValueError('Classic survival map selection conflicts with the vote catalog')
    return merged


def finale_cards(cards, tile):
    if (len(cards) != 29 or any(c['id'] == 60209 or c['map'] == 'zs_trapgate' for c in cards)
            or len({c['id'] for c in cards}) != 29 or len({c['map'] for c in cards}) != 29):
        raise ValueError('Expected the complete v4 catalog')
    return [*cards, dict(id=60209, map='zs_trapgate', name='灾厄之章Ⅲ(终章)',
                         description='求生模式，共 20 关。\n抵挡僵尸的袭击，坚持到最后。\n\n地图制作  SkyBoyCso\n本服按录像适配波次与技能。',
                         thumbnail=tile, detail=tile)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--panel-evidence', type=Path,
                        help='Optional original GameUI round-panels.json evidence cross-check')
    parser.add_argument('--legacy-difficulty-source', type=Path,
                        help='extracted common directory with the original Easy/Hard map art')
    parser.add_argument('--challenge-source', type=Path,
                        help='local CS2024 dstrike folder with eight original gfx/maps previews')
    parser.add_argument('--finale-source', type=Path, help='local dstrike with the Trapgate preview')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.finale_source and not args.challenge_source:
        parser.error('finale card requires v4')
    if args.challenge_source and not args.legacy_difficulty_source:
        parser.error('challenge cards require the previous three catalog tiers')
    source, output = args.source.resolve(), args.output.resolve()
    if output.exists() or not output.is_relative_to(ROOT/'build'):
        raise ValueError('Require a new workspace build output')
    evidence_bytes = args.panel_evidence.read_bytes() if args.panel_evidence else b''
    evidence = json.loads(evidence_bytes) if evidence_bytes else None
    if evidence and evidence['binarySha256'] != GAMEUI:
        raise ValueError('This layout requires the analyzed modern GameUI identity')
    generated, inputs = {}, {}
    challenges = args.challenge_source.resolve() if args.challenge_source else None

    def read(name, origin=None):
        folder = origin or source
        path = (folder/name).resolve()
        if not path.is_relative_to(folder):
            raise ValueError('Input path escapes common')
        data = path.read_bytes()
        key = ('challenge:' if origin == challenges else 'finale:' if origin == args.finale_source else 'legacy:') + name if origin else name
        inputs[key] = dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
        return data

    def kv(name):
        read(name)
        return next(iter(kv_module.keyvalues(source/name).values()))

    def image(name, alias, expected=None, origin=None):
        data = read(name+'.tga', origin)
        if expected and hashlib.sha256(data).hexdigest() != expected:
            raise ValueError('Original map-panel image changed: '+name)
        if len(data) < 18:
            raise ValueError('Truncated TGA: '+name)
        width, height = struct.unpack_from('<HH', data, 12)
        if not 0 < width <= 4096 or not 0 < height <= 4096:
            raise ValueError('Invalid image bounds')
        path = 'gfx/csol/mapvote/v1/'+alias+'.tga'
        if path in generated and generated[path] != data:
            raise ValueError('Conflicting output identity')
        generated[path] = data
        return dict(path=path, width=width, height=height)

    theme = kv('resource/clientscheme.res')
    font = theme['fonts']['default16']['1']
    if font != dict(name='DFYuanW9-GB', tall='16', weight='0', antialias='1', dropshadow='0'):
        raise ValueError('Default16 differs from the analyzed original scheme')
    translations = {}
    for name in ['resource/cstrike_chn.txt', 'resource/cso_chn.txt']:
        translations.update(kv(name)['tokens'])
    rows = list(csv.reader(read('resource/maplist.csv').decode('latin1').splitlines()))
    catalog = {}
    for row in rows[2:]:
        if row and row[0].strip().isdigit():
            catalog.setdefault(int(row[0]), row)
    maps = []
    for identity, name in MAPS:
        row = catalog.get(identity)
        if identity == 255 and row is None:
            if any(record[2] == name for record in catalog.values()):
                raise ValueError('Conflicting numeric ID for '+name)
            # Original map 255 was retired. Its localization and original preview survive.
            row = ['255', '#CSO_attack', name]
        if row is None or row[2] != name:
            raise ValueError('Map catalog identity changed: '+name)
        label = translations.get(row[1].lstrip('#').lower())
        description = translations.get('cso_mapinfo_'+name)
        if not label or not description:
            raise ValueError('Original Chinese map localization missing')
        thumbnail = image('gfx/maps/'+name+'_cso', 'map-'+name)
        # The alternate %s2_cso branch is not a general detail-image rule.
        # Keep the selected map's same original preview until its branch is needed.
        maps.append(dict(id=identity, map=name, name=label, description=description,
                         thumbnail=thumbnail, detail=thumbnail))
    legacy_cards = classic_survival_cards(maps)
    map_cards = list(legacy_cards)
    if args.legacy_difficulty_source:
        source_legacy = args.legacy_difficulty_source.resolve()
        table_spec = importlib.util.spec_from_file_location('survival_exporter',
            Path(__file__).with_name('Prepare-CSOLClassicSurvival.py'))
        survival = importlib.util.module_from_spec(table_spec)
        table_spec.loader.exec_module(survival)
        by_map = {card['map']: card for card in maps}
        used_images = {hashlib.sha256(generated[card['thumbnail']['path']]).digest() for card in maps}
        for identity, base, tier in survival.LEGACY_DIFFICULTY:
            name = f'{base}_{tier}'
            thumb = image(f'gfx/maps/{base}{tier}_cso', 'map-' + name, origin=source_legacy)
            digest = hashlib.sha256(generated[thumb['path']]).digest()
            if digest in used_images:
                raise ValueError('Old difficulty requires a distinct card image: ' + name)
            used_images.add(digest)
            card = by_map[base]
            title = card['name'].removesuffix('[求生]')
            tier_name = {'easy': '入门', 'hard': '噩梦'}[tier]
            original = translations.get('cso_' + base.removeprefix('zs_') + tier)
            description = translations.get('cso_mapinfo_' + base + tier)
            if original != f'{title}({tier_name})' or not description:
                raise ValueError('Old difficulty localization missing or mismatched: ' + name)
            map_cards.append(dict(card, id=16000 + identity, map=name,
                                  name=f'{title}·{tier_name}20关', description=description,
                                  thumbnail=thumb, detail=thumb))
        if (len(map_cards) > MAX_CHOICES or len({card['id'] for card in map_cards}) != len(map_cards)
                or len({card['map'] for card in map_cards}) != len(map_cards)):
            raise ValueError('Old difficulty selection conflicts with the vote catalog')
    groups = {panel['kind']: panel for panel in evidence['panels']} if evidence else {}
    cards = []
    for kind in ['normal', 'selected', 'hover']:
        if evidence:
            group = groups[kind]
            if [part['index'] for part in group['parts']] != list(range(9)):
                raise ValueError('Missing original nine-slice part')
            cards.append([image(part['name'], kind+str(part['index']), part['files'][0]['sha256'])
                          for part in group['parts']])
        else:
            # Original CRoundPanel type0/type1/type10 tables. Paths and layout
            # are source metadata; no copyrighted game image is published.
            parts = [vertical+'_'+horizontal for vertical in ['top', 'center', 'bottom']
                     for horizontal in ['left', 'center', 'right']]
            base = {'normal': 'resource/control/button_list/9/Button_List_',
                    'selected': 'resource/control/selected/Selected_',
                    'hover': 'resource/Control/Selected/Over_'}[kind]
            cards.append([image(base+part+('@n' if kind == 'normal' else ''), kind+str(i))
                          for i, part in enumerate(parts)])
    # Root frame is an explicit static adaptation; original GameUI creates a
    # BIK EffectPanel and chooses its height at runtime. Card/side-panel skins
    # retain the actual CRoundPanel type0/1/10 assets and measured positions.
    corners = ['topleft', 'topcenter', 'topright', 'middleleft', 'middlecenter',
               'middleright', 'bottomleft', 'bottomcenter', 'bottomright']
    frame = [image(theme['basesettings']['frame'][key], 'frame'+str(i))
             for i, key in enumerate(corners)]
    buttons = [[image('resource/control/button_glow/btn_glow_'+edge+'@'+state,
                      'button'+str(s)+str(e)) for e, edge in enumerate(['left', 'center', 'right'])]
               for s, state in enumerate(['n', 'o', 'c'])]
    close = [image('resource/control/frame/btn_default_close@'+state, 'close'+str(i))
             for i, state in enumerate(['n', 'o', 'c'])]
    scroll = [image(theme['basesettings']['scrollbarslider'][name], 'scroll'+str(i))
              for i, name in enumerate(['verticaltopimg', 'verticalmiddleimg', 'verticalbottomimg'])]
    font_path = 'resource/csol/mapvote/v1/df_gb_y9.ttf'
    generated[font_path] = read('resource/font/df_gb_y9.ttf')
    menu = dict(version=1, width=932, height=510, font=font['name'], fontResource=font_path,
                fontSize=16, fontWeight=0, columns=3, rows=3, strideX=210, strideY=147,
                list=[53, 19, 638, 432], info=[698, 19, 206, 432], preview=[701, 65, 200, 97],
                scrollbar=[676, 19, 14, 431],
                card=[0, 0, 200, 134], cardImage=[0, 0, 200, 97], cardLabel=[10, 105, 170, 21],
                confirm=[715, 352, 172, 41], close=[908, 1, 20, 20],
                cards=cards, frame=frame, infoBackground=cards[0], buttons=buttons,
                closeImages=close, scrollThumb=scroll, maps=map_cards)
    def save_menu(path, cards):
        generated[path] = json.dumps(dict(menu, maps=cards), ensure_ascii=False,
                                     separators=(',', ':')).encode('utf8')
    save_menu('models/csol/mapvote_v1.json', legacy_cards)
    if args.legacy_difficulty_source:
        save_menu('models/csol/mapvote_v2.json', map_cards)
        # The two event variants share their original Chinese title with map 101.
        # Leave v1/v2 byte-identical, including their 14/18-card parser limits.
        original = by_map['zs_nightmare']
        title = original['name'].removesuffix('[歼灭]')
        event_cards = [dict(card, name=title + '·原版5关') if card['id'] == 101 else card
                       for card in map_cards]
        for identity, name, token, boss in EVENT_MAPS:
            description = translations.get('cso_mapinfo_' + name)
            if (not description or translations.get(token) != original['name']
                    or identity in catalog or any(row[2] == name for row in catalog.values())):
                raise ValueError('Unexpected Nightmare event map identity: ' + name)
            thumbnail = image('gfx/maps/' + name + '_cso', 'map-' + name)
            event_cards.append(dict(id=identity, map=name, name=f'{title}·{boss}6关',
                                    description=f'共 6 关，第 6 关挑战{boss}。\n\n' + description,
                                    thumbnail=thumbnail, detail=thumbnail))
        if (len(event_cards) > MAX_CHOICES or len({c['id'] for c in event_cards}) != len(event_cards)
                or len({c['map'] for c in event_cards}) != len(event_cards)):
            raise ValueError('Nightmare selection conflicts with the vote catalog')
        save_menu('models/csol/mapvote_v3.json', event_cards)
        menu['maps'] = event_cards
        if challenges:
            cards = list(event_cards)
            # Two pairs of the supplied thumbnails are byte-identical. Share
            # their texture IDs without conflating the selections.
            artwork = {}
            for identity, name, label, description, digest in CHALLENGES:
                original = name.removesuffix('_max')
                tile = image('gfx/maps/' + original + '2_cso', 'map-' + artwork.setdefault(digest, name),
                             digest, challenges)
                cards.append(dict(id=identity, map=name, name=label, description=description,
                                  thumbnail=tile, detail=tile))
            row = catalog.get(117)
            if not row or row[2] != 'zs_angra' or translations.get(row[1].lstrip('#').lower()) != '母巢之战[追击]':
                raise ValueError('Original Angra map identity changed')
            tile = image('gfx/maps/zs_angra_cso', 'map-zs_angra',
                         '8d279c6334b190a68f18c39d9c889af44937e44bd06100f9b4b7045ac5527513')
            cards.append(dict(id=117, map='zs_angra', name='母巢之战·原版',
                              description=translations['cso_mapinfo_zs_angra'], thumbnail=tile, detail=tile))
            if (len(cards) != 29 or len({c['id'] for c in cards}) != 29
                    or len({c['map'] for c in cards}) != 29):
                raise ValueError('Challenge selection conflicts with the vote catalog')
            save_menu('models/csol/mapvote_v4.json', cards)
            if args.finale_source:
                args.finale_source = args.finale_source.resolve()
                tile = image('gfx/maps/zs_trapgate2_cso', 'map-zs_trapgate',
                             'dd7ab4a2f57ebce859742c1fc3605d5e63ad05f3b9d78b787fb7f999fcc6ea6a',
                             args.finale_source)
                cards = finale_cards(cards, tile)
                save_menu('models/csol/mapvote_v5.json', cards)
            menu['maps'] = cards
    output.mkdir(parents=True)
    files = []
    for name, data in generated.items():
        path = output/name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        files.append(dict(path=name, bytes=len(data), sha256=hashlib.sha256(data).hexdigest()))
    manifest = dict(gameuiSha256=GAMEUI, panelEvidenceSha256=hashlib.sha256(evidence_bytes).hexdigest() if evidence else None,
                    inputs=inputs, files=files,
                    originalConsumers=['CMapSelectDialogV2', 'Default16', 'CRoundPanel::SetType'],
                    adaptations=['authoritative multiplayer vote', 'static root frame (no ModeBg.bik)',
                                 'close control and countdown'],
                    doesNotEnableMaps=True)
    output.with_suffix('.manifest.json').write_text(json.dumps(manifest, indent=2, ensure_ascii=False), encoding='utf8')
    print(json.dumps(dict(files=len(files), bytes=sum(item['bytes'] for item in files), maps=len(menu['maps']))))


if __name__ == '__main__':
    main()
