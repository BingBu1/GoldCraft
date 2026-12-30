"""Export original CSOL buy presentation from the consolidated common folder."""
import argparse
import csv
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import struct

ROOT=Path(__file__).resolve().parent.parent
spec=importlib.util.spec_from_file_location('class_menu',Path(__file__).with_name('Prepare-CSOLCharacterMenu.py'))
module=importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--legacy-cof-root',type=Path,
        help='Carry forward the previously issued CoF-only cards from buymenu_v17/v18.json')
    a=p.parse_args()
    source,output=a.source.resolve(),a.output.resolve()
    if output.exists() or not output.is_relative_to(ROOT/'build'):raise ValueError('Use a fresh workspace build output')
    generated={};inputs={}
    def read(name):
        data=(source/name).read_bytes();inputs[name]=hashlib.sha256(data).hexdigest();return data
    def kv(name):read(name);return next(iter(module.keyvalues(source/name).values()))
    scheme=kv('resource/clientscheme.res');frame=kv('resource/UI/CSO_BuyMenu.res')['buymenu']
    layout=kv('resource/UI/CSO_BuySubMenu_ver7.res')
    text={}
    for n in ['resource/cstrike_chn.txt','resource/cso_chn.txt']:text.update(kv(n)['tokens'])
    def texture(name,alias):
        data=read(name+'.tga');path='gfx/csol/buy/'+alias+'.tga';generated[path]=data;w,h=struct.unpack_from('<HH',data,12);return dict(path=path,width=w,height=h)
    def rect(name):return [int(layout[name].get(k,0)) for k in ['xpos','ypos','wide','tall']]
    theme=scheme['basesettings'];edges=['topleft','topcenter','topright','middleleft','middlecenter','middleright','bottomleft','bottomcenter','bottomright']
    images=[]
    catalog=(ROOT/'native/csol/buy_menu.cpp').read_text(encoding='utf-8')
    items = catalog.split('constexpr Item items[]{', 1)[1].split('\n};', 1)[0]
    catalog_rows = re.findall(
        r'\{\s*(\d+|\w+::Id)\s*,\s*(?:\d+|\w+::Category)\s*,"([^"]+)","[^"]*","([^"]*)",', items)
    # Keep the native catalogue authoritative at runtime. Check both grade
    # fields against the exact source rows here, without adding wire fields.
    grades_by_alias = {}
    for alias, scenario, overall in re.findall(
            r'\{[^{}]*?,"([^"]+)","[^"]*","[^"]*",[^{}]*?WeaponSource::(?:Csol|CounterStrike),(-?\d+),(-?\d+)\}', items):
        if alias in grades_by_alias:
            raise ValueError(f'Duplicate graded item {alias}')
        grades_by_alias[alias] = (int(scenario), int(overall))
    catalog_grades = {}
    for identity, alias, icon in catalog_rows:
        if not icon:
            continue
        if not identity.isdigit():
            # The class definitions are the verified MP/HW weapon identities.
            # Several default IDs have no standalone provider JSON in this dump.
            namespace, constant = identity.split('::', 1)
            if alias != namespace or constant != 'Id':
                raise ValueError(f'Unexpected catalog identity {identity} for {alias}')
            header = (ROOT/'native/csol/weapons'/f'{namespace}.hpp').read_text(encoding='utf8')
            match = re.search(r'\bconstexpr int Id\s*=\s*(\d+)', header)
            if not match:
                raise ValueError(f'Missing weapon identity for {alias}')
            identity = match[1]
        if alias in grades_by_alias:
            if int(identity) in catalog_grades:
                raise ValueError(f'Duplicate graded weapon ID {identity}')
            catalog_grades[int(identity)] = grades_by_alias.pop(alias)
        name = 'gfx/vgui/basket/' + icon
        if not (source / (name+'.tga')).is_file():
            name = 'gfx/vgui/' + icon
        if (source / (name+'.tga')).is_file():
            images.append(dict(id=int(identity), **texture(name,'w'+identity+('_v2' if identity=='1021' else ''))))
    # K3's price is backed by original HW IGBuyMenuMgr record weapon197,+0x18.
    # Localization is only an export-time cross-check of that purchase record.
    # The original mode-15 override table has neither M249EX nor Balrog-XI;
    # their default purchase records therefore also apply in Scenario.
    price_text_differences=[]
    for name,price in [('watergun',2000),('cannon',4100),('tknifeex2',30),('k3',4750),('m249ex',9000),('balrog11',5750),('skull1',1200),('skull2',1550),('skull3',4000),('skull5',6000)]:
        token='cstrike_'+name+'price'
        # Original HW record312,+0x18 is1550; mode15 has no override.
        # Its static Chinese price token says2200. Preserve that discrepancy
        # in the export audit instead of using UI text as runtime pricing.
        expected_text={'skull2':2200, 'watergun':3100}.get(name,price)
        localized_price=int(re.search(r'\d+',text[token])[0])
        if localized_price!=expected_text:
            raise ValueError(f'Unexpected original price text {token}: {localized_price}, expected {expected_text}')
        if localized_price!=price:
            price_text_differences.append(dict(weapon=name,token=token,localizedPrice=localized_price,runtimePrice=price))
    for ident in (29,45,59,68,76,77,96,112,130,142,144,172,177,181,191,193,195,197,203,220,228,242,243,244,245,312,692,725,726,1020,1021,1022,1023):
        if not any(image['id']==ident for image in images):
            raise ValueError(f'Missing original purchase image for weapon {ident}')
    for n in ['soulreaperex','beamgun','beamgunle']:assert json.loads(read('weapons/weapon_'+n+'.json'))['price']==6100
    # Current original Item.csv identities are explicit: InGameID alone is not unique.
    # Cannon's other same-resource row is an excluded enhancement variant.
    item_data=read('resource/item.csv')
    if hashlib.sha256(item_data).hexdigest()!='35545cb7048218b4c6b01427f64f87a04f607fe98b39cf4b616099086f2a3cf1':
        raise ValueError('Unsupported original Item.csv revision; verify its native consumers before exporting')
    rows={int(r[0]):r for r in csv.reader(item_data.decode('cp949').splitlines()) if r and r[0].isdigit()}
    item_identity={
        220: (581, "tknifeex2", 220, 1),
        130: (407, "skull1", 130, 1),
        312: (828, "skull2", 312, 1),
        1: (2, "p228", 1, 1),
        10: (1, "Elites", 10, 1),
        11: (5, "fiveseven", 11, 1),
        16: (6, "usp45", 16, 1),
        17: (3, "Glock18", 17, 1),
        26: (4, "deserteagle", 26, 1),
        5: (8, "xm1014", 5, 2),
        21: (7, "m3", 21, 2),
        203: (554, "balrog11", 203, 2),
        7: (10, "MAC10", 7, 3),
        68: (243, "WaterGun", 68, 3),
        12: (13, "ump45", 12, 3),
        142: (427, "skull3", 142, 3),
        19: (12, "MP5", 19, 3),
        23: (9, "tmp", 23, 3),
        30: (11, "p90", 30, 3),
        3: (17, "Scout", 3, 4),
        8: (16, "aug", 8, 4),
        13: (18, "sg550", 13, 4),
        14: (23, "Galil", 14, 4),
        15: (20, "famas", 15, 4),
        18: (14, "awp", 18, 4),
        22: (15, "m4a1", 22, 4),
        24: (22, "G3SG1", 24, 4),
        27: (19, "sg552", 27, 4),
        28: (21, "AK47", 28, 4),
        112: (367, "skull5", 112, 4),
        20: (24, "m249", 20, 5),
        45: (148, "MG3", 45, 5),
        59: (213, "M134", 59, 5),
        76: (267, "M134_Xmas", 76, 5),
        77: (268, "MG3_Xmas", 77, 5),
        197: (525, "k3", 197, 5),
        96: (327, "m249ex", 96, 5),
        191: (517, "balrog1", 191, 1),
        244: (685, "balrog1b", 244, 1),
        195: (532, "balrog3", 195, 3),
        245: (686, "balrog3b", 245, 3),
        177: (482, "balrog5", 177, 4),
        243: (687, "balrog5b", 243, 4),
        172: (466, "balrog7", 172, 5),
        242: (688, "balrog7b", 242, 5),
        181: (495, "sfsniper", 181, 4),
        228: (598, "janus1", 228, 1),
        193: (518, "chainsaw", 193, 6),
        144: (428, "cannon", 144, 6),
        692: (9506, "soulreaperex", 692, 6),
        725: (9637, "beamgun", 725, 6),
        726: (9638, "beamgunle", 726, 6),
        1001: (27, "Kevlar", 2000, 6),
        1002: (28, "Kevlar_Helmet", 2001, 6),
        1003: (31, "HEGrenade", 2003, 6),
        1004: (30, "Flashbang", 2002, 6),
        1005: (26, "SmokeGrenade", 2004, 6),
        29: (161, "defaultKnife", 4000, 11),
        1020: (504, "balrog9", 4017, 11),
        1021: (689, "balrog9b", 4029, 11),
        1022: (483, "dragonsword", 4016, 11),
        1023: (363, "skullaxe", 4010, 11),
    }
    identities=item_identity
    if grades_by_alias or catalog_grades.keys()!=identities.keys():
        raise ValueError('Original grades and native catalogue IDs disagree')
    for ident,(item_id,resource,in_game,category) in identities.items():
        row=rows[item_id]
        if (row[2],int(row[5]),int(row[4]))!=(resource,in_game,category):
            raise ValueError(f'Unexpected original item identity for host weapon {ident}')
        modes=row[48].split(',')
        expected=(int(modes[2]) if len(modes)>2 else -1,int(row[47]))
        if catalog_grades[ident]!=expected:
            raise ValueError(f'Unexpected Scenario badge or overall grade for host weapon {ident}')
    # Native weapon-provider record maxClip; Item.csv ammo is not consumed here.
    max_clip={1: 13, 3: 10, 5: 7, 7: 30, 8: 30, 10: 30, 11: 20, 12: 25, 13: 30, 14: 35, 15: 25, 16: 12, 17: 20, 18: 10, 19: 30, 20: 100, 21: 8, 22: 30, 23: 30, 24: 20, 26: 7, 27: 30, 28: 30, 30: 50, 68: 40, 96: 120, 112: 24, 130: 7, 142: 35, 144: 20, 197: 150, 203: 7, 220: 30, 312: 7}
    max_clip.update({191:10, 244:10, 195:30, 245:30, 177:40, 243:40,
                     172:120, 242:120, 181:20, 228:5, 193:200,
                     45:200, 59:200, 76:200, 77:200})
    for ident,name in [(692,'soulreaperex'),(725,'beamgun'),(726,'beamgunle')]:
        weapon=json.loads(read('weapons/weapon_'+name+'.json'))
        if (weapon['ingameID'],weapon['maxClip'],weapon['slot'])!=(ident,80,1) or 'WPN_EQUIPMENT' not in weapon['properties']:
            raise ValueError(f'Unexpected original weapon provider record {name}')
        max_clip[ident]=weapon['maxClip']
    attributes=['Damage','Zombie_Damage','Scen_Damage','AccuracyRate','Rebound','Fusillade','Weight','Knockback','Zombie_Delay','Load']
    columns=[21,49,50,22,23,24,25,51,52]
    def localized(token):return text[token.lower()]
    def atoi(value):
        match=re.match(r'\s*([+-]?\d+)',value)
        return int(match[1]) if match else 0
    def vector(value):return [atoi(v) for v in value.split(',') if v] or [0]
    info_items=[]
    for ident,(item_id,resource,in_game,category) in item_identity.items():
        row=rows[item_id]
        values=[vector(row[column]) for column in columns]
        mode_count=max(map(len,values))
        display=[]
        for index,value in enumerate(values):
            suffix='' if index<3 else ' %'
            first=value[0]
            second=value[1] if len(value)>1 else 0
            display.append((str(first)+suffix+((' / '+str(second)+suffix) if mode_count==2 and second else '')) if mode_count in (1,2) else '')
        display.append(str(max_clip[in_game]) if in_game in max_clip else '')
        grades=vector(row[48])
        info_items.append(dict(id=ident,itemId=item_id,name=localized('CSO_Item_Name_'+resource),
            description=localized('CSO_Item_Desc_'+resource),
            table=1<=category<=5 or in_game in (144,725,726),values=display,
            grade=[grades[i] if i<len(grades) else -1 for i in range(3)]))
    # Current client consumers: RichText18170A410, ScrollBar1817127F0,
    # ScrollBarSlider18175CFE0 and arrow181712840 inherit ClientScheme.
    # Its missing ScrollBar/BgColor returns the original GetSchemeColor
    # white default; no host-scheme color or substitute image is allowed.
    def scheme_color(key,default=None):
        value=scheme['colors'].get(key.lower())
        if value is None:
            value=theme
            for part in key.lower().split('/'):
                value=value.get(part) if isinstance(value,dict) else None
                if value is None:break
        if value is None:
            if default is None:raise ValueError(f'Missing original scheme color {key}')
            return list(default)
        seen=set()
        while not re.fullmatch(r'\s*\d+\s+\d+\s+\d+\s+\d+\s*',value):
            alias=value.lower()
            if alias in seen:raise ValueError(f'Cyclic original scheme color {key}')
            seen.add(alias);value=scheme['colors'][alias]
        rgba=[int(channel) for channel in value.split()]
        if any(channel>255 for channel in rgba):raise ValueError(f'Invalid original scheme color {key}')
        return rgba
    arrow_fg=scheme_color('BaseText');arrow_bg=scheme_color('LabelBgColor')
    scroll_style=dict(colors=dict(
        # Update181300CF3 overwrites WindowFgColor; DescText::GetBgColor
        #1812FE960 returns transparent regardless of WindowBgColor.
        richTextFg=[168,168,168,255],richTextBg=[0,0,0,0],
        barBg=scheme_color('ScrollBar/BgColor',[255,255,255,255]),
        sliderFg=scheme_color('ScrollBarSlider/ScrollBarSliderFgColor'),
        sliderBg=scheme_color('ScrollBarSlider/ScrollBarSliderBgColor'),
        arrowFg=arrow_fg,arrowBg=arrow_bg,
        arrowArmedFg=arrow_fg,arrowArmedBg=arrow_bg,
        arrowDepressedFg=arrow_fg,arrowDepressedBg=arrow_bg),
        slider=[texture(theme['scrollbarslider'][key],'scroll_'+part)
            for key,part in [('verticaltopimg','top'),('verticalmiddleimg','center'),('verticalbottomimg','bottom')]])
    weapon_info=dict(priceLabel=localized('CSO_Price'),
        attributeLabels=[localized('CSO_'+attribute+'_Label') for attribute in attributes],
        gradeLabels=[localized('CSO_Tooltip_Desc_ModeType_'+mode) for mode in ['Normal','Zombie','ZombieScen']],
        background=texture('resource/Control/Basket/basket_blank_slot','info_background'),
        divider=texture('resource/tooltip_bar','info_divider'),
        grades={str(grade):texture('resource/tooltip_'+name,'grade'+str(grade)) for grade,name in [(0,'d'),(1,'c'),(2,'b'),(3,'a'),(4,'s'),(5,'ss'),(6,'sss'),(8,'legend')] if any(grade in item['grade'] for item in info_items)},
        scroll=scroll_style,items=info_items)
    # Runtime consumers, not screenshot measurements: 02942780 chooses the
    # normal/Scenario outer root; 02934D80 creates the left list; 02938920
    # creates favorite children relative to their own panel. Keep that parent
    # relationship so each level retains the original integer rounding.
    generated['sound/events/tab_1.wav']=read('sound/events/tab_1.wav')
    generated['resource/font/df_gb_y9.ttf']=read('resource/Font/DF_GB_Y9.TTF')
    # Current x64 client (0c71f6dc...), docs/2026-11-12_分析-CSOL购买菜单当前版原版结构-report.md:
    # RebuyButton is ThreePicsButton 1816C6690 'resource/Control/Button_Glow/btn_glow'
    # (_left/_center/_right @n/@o/@c, 1816C6A50/1816C7D00) labelled #Cstrike_BuyMenuRebuy.
    # The TER/CT TabButton group visibility is hw buy-manager [+0x11] (181314C50 byte4).
    # Its writer was not closed (the +0x11 initial value comes from uninitialised memory);
    # the user confirmed the original shows the tabs, so they stay visible.
    menu=dict(version=4,width=606,height=444,root=[17,22,606,444],
              rebuyLabel=text['cstrike_buymenurebuy'],teamTabs=True,
              rebuyButtons=[[texture('resource/Control/Button_Glow/btn_glow_'+edge+'@'+state,'g'+str(i)+str(j)) for j,edge in enumerate(['left','center','right'])] for i,state in enumerate(['n','o','c'])],
              listPanel=[0,0,217,352],favoritePanel=[372,30,215,162],
              title=text['cso_weaponselectmenu'],listTitle=text['cso_buysubmenutitle'],
              favoriteDescription=text['cso_buyeditdesc'],
              teamNames=[text['cso_buyshowter'],text['cso_buyshowct']],font=scheme['fonts']['default']['1']['name'],
              info=[216,56,152,220],weaponInfo=weapon_info,
              # Ctor 1812FD940 places slot%d at (12,50+25i,194,25); every normal
              # (non-search) show re-lays them via 1812FE440 to (16,56+25i,200,25).
              slots=[[16,56+i*25,200,25] for i in range(10)],
              previous=[28,309,66,17],next=[126,309,66,17],quit=[12,275,194,25],account=rect('account_num'),
              rebuy=rect('rebuybutton'),
              favorites=[[(i%2)*109,26+(i//2)*35,106,31] for i in range(8)],
              slotBackground=[texture(theme['buybutton'][key],'slot'+str(i)) for i,key in enumerate(['up','on'])],
              keyboard=texture('resource/control/button_ingame/keyboard','keyboard'),
              favoriteBackground=texture('resource/control/button_ingame/favoritebg','favorite'),
              frame=[texture(theme['frame'][edge],'f'+str(i)) for i,edge in enumerate(edges)],
              buttons=[[texture(theme['button'][edge+state],'b'+str(i)+str(j)) for j,edge in enumerate(['left','center','right'])] for i,state in enumerate(['n','o','c'])],
              tabs=[[texture('resource/control/TabButton/tab_small_'+enabled+'_'+edge+'_'+suffix,'tab'+str(i)+str(j)) for j,(edge,suffix) in enumerate(zip(['left','center','right'],suffixes))] for i,(enabled,suffixes) in enumerate([(enabled,suffixes) for enabled in ['abled','disabled'] for suffixes in ['nnn','ooo','occ']])],
              close=[texture('resource/control/frame/btn_default_close@'+s,'x'+str(i)) for i,s in enumerate(['n','o','c'])],
              colors={k:[int(x) for x in scheme['colors'][k].split()] for k in ['basetext','brightcontroltext','labeldimtext','windowbg','borderbright']},images=images)
    # Share the exact revision with both native consumers. Reusing the old
    # filename leaves already connected clients with an incompatible cached file.
    contract=(ROOT/'native/csol/buy_menu.hpp').read_text(encoding='utf8')
    def resource(symbol):
        found=re.search(r'\b'+symbol+r'\[\]="(models/csol/buymenu_v\d+\.json)";',contract)
        if not found:
            raise ValueError(f'Missing versioned purchase contract for {symbol}')
        return found[1]
    def emit(symbol, value):
        generated[resource(symbol)]=json.dumps(value,ensure_ascii=False,separators=(',',':')).encode('utf8')
    if len({r['id'] for r in images})!=len(images):
        raise ValueError('Duplicate image IDs in the native catalogue')
    emit('PresentationResource',menu)
    if a.legacy_cof_root:
        for symbol,legacy in (('EquipmentPresentationResource','LegacyEquipmentPresentationResource'),
                              ('ArsenalPresentationResource','LegacyArsenalPresentationResource')):
            path=resource(legacy)
            old_data=(a.legacy_cof_root/path).read_bytes()
            inputs['previous:'+path]=hashlib.sha256(old_data).hexdigest()
            old=json.loads(old_data)
            def carry(base, old_rows):
                cof=[row for row in old_rows if row['id'] in cof_ids]
                if len({row['id'] for row in cof})!=len(cof) or not {976,977} <= {row['id'] for row in cof}:
                    raise ValueError(f'Invalid guest cards in {path}')
                return [*base,*cof]
            # Only guest entries are carried forward, so the original catalogue,
            # prices, descriptions and images are all rebuilt from current inputs.
            cof_ids={976,977,*range(880,913)}
            emit(symbol,dict(menu,images=carry(images,old['images']),
                weaponInfo=dict(weapon_info,items=carry(info_items,old['weaponInfo']['items']))))
    output.mkdir(parents=True);files=[]
    for name,data in generated.items():
        path=output/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data);files.append(dict(path=name,bytes=len(data),sha256=hashlib.sha256(data).hexdigest()))
    output.with_suffix('.manifest.json').write_text(json.dumps(dict(inputs=inputs,files=files,
        priceTextDifferences=price_text_differences,scenarioAndItemGrades=catalog_grades),indent=2),encoding='utf8')
    print(json.dumps(dict(files=len(files),images=len(images),bytes=sum(x['bytes'] for x in files))))
if __name__=='__main__':main()
