# SPDX-License-Identifier: GPL-3.0-or-later
"""Paint the field equipment's diffuse map. All shading here survives StudioMDL."""
import numpy as np
from PIL import Image, ImageDraw, ImageFont


# The box faces, strips and cylindrical wraps use separate UV islands.
PANELS = {
    'olive': (0, 0, 128, 128, '606249'),
    'steel': (128, 0, 128, 128, '494a48'),
    'paint': (256, 0, 128, 128, 'b69345'),
    'timber': (384, 0, 128, 128, '947252'),
    'rail': (0, 128, 48, 160, '5a5c50'),
    'conduit': (48, 128, 32, 160, '292727'),
    'coil': (80, 128, 48, 160, '7d6c97'),
    'grille': (128, 128, 128, 80, '474844'),
    'voltage': (128, 208, 80, 80, '615e51'),
    'beacon': (208, 208, 48, 80, 'acebf2'),
    'tape': (256, 128, 128, 32, 'd6a73f'),
    'band': (256, 160, 128, 32, '767773'),
    'shield': (256, 192, 128, 96, '5a5f48'),
    'canvas': (384, 128, 128, 80, '716b47'),
    'emblem': (384, 208, 80, 80, 'ccc6ab'),
    'red': (464, 208, 48, 80, '913d29'),
    'terminal': (0, 288, 192, 128, '191b17'),
    'keypad': (192, 288, 96, 128, '313330'),
    'relays': (288, 288, 96, 128, '575748'),
    'stencil': (384, 288, 128, 128, '605e45'),
    'rubber': (0, 416, 96, 96, '252422'),
    'copper': (96, 416, 64, 96, 'a27845'),
    'token': (160, 416, 96, 96, 'be9542'),
    'lamp': (256, 416, 32, 96, 'e99a31'),
    'latch': (288, 416, 64, 96, '817d6b'),
    'labels': (352, 416, 160, 96, '555943'),
}


def uv_patch(name, u, v):
    x, y, w, h, _ = PANELS[name]
    return ((x + 3 + u * (w - 6)) / 512, 1 - (y + 3 + (1 - v) * (h - 6)) / 512)


def lettering(draw, center, text, size, color):
    font = ImageFont.load_default(size=size)
    draw.text(center, text, anchor='mm', fill=color, font=font, stroke_width=int(size > 14),
              stroke_fill=color)


def bolt(draw, x, y):
    draw.ellipse((x-4, y-3, x+4, y+5), '#23231f')
    draw.ellipse((x-3, y-3, x+3, y+3), '#74736a', '#373731')
    draw.arc((x-3, y-3, x+3, y+3), 190, 305, '#b0ab99')
    draw.line((x-2, y+1, x+2, y-1), '#2d2d29')


def skull(draw, x, y, ink, base):
    for side in (-1, 1):
        draw.line((x-31, y+side*24, x+31, y-side*24), ink, 6)
        for end in (-1, 1):
            xx, yy = x+end*31, y-end*side*24
            for dy in (-3, 3):
                draw.ellipse((xx-4, yy+dy-4, xx+4, yy+dy+4), ink)
    draw.ellipse((x-26, y-26, x+26, y+20), base)
    draw.ellipse((x-22, y-23, x+22, y+16), ink)
    draw.rectangle((x-13, y+10, x+13, y+23), ink)
    for side in (-1, 1):
        draw.polygon([(x+side*a, y+b) for a, b in [(4,-2),(18,-8),(16,4),(8,6)]], base)
    draw.polygon([(x, y+4), (x-4, y+11), (x+4, y+11)], base)
    for offset in (-7, 0, 7):
        draw.line((x+offset, y+17, x+offset, y+24), base, 2)


def console(draw):
    ink = '#ffba54'
    draw.rounded_rectangle((7, 7, 184, 120), 12, '#322314', '#b4702a', 2)
    # Use silhouettes and a coarse scanline pitch for the small CRT.
    for i, pips in enumerate([[(0,0)], [(-1,-1),(0,0),(1,1)],
                              [(-1,-1),(-1,1),(1,-1),(1,1),(0,0)]]):
        x = 45 + i*51
        draw.rounded_rectangle((x-21, 43, x+21, 85), 5, ink)
        for dx, dy in pips:
            u, v = x+dx*11, 64+dy*11
            draw.ellipse((u-4, v-4, u+4, v+4), '#352513')
    lettering(draw, (96, 25), 'HIGH STAKES', 16, ink)
    draw.line((23, 95, 169, 95), '#af6525')
    for x in range(25, 167, 9):
        draw.rectangle((x, 101, x+6, 108), ink if x < 140 else '#8b5524')


def details(name, img):
    w, h = img.size
    draw = ImageDraw.Draw(img)
    ink, dark = '#d4ceb0', '#201f1c'
    if name == 'grille':
        draw.rectangle((7, 7, 120, 72), '#222320', '#868272')
        for y in range(10, 69, 8):
            draw.rectangle((11, y, 116, y+3), '#0c0b0b')
            draw.line((12, y+4, 115, y+4), '#74736a')
            draw.line((12, y+5, 115, y+5), '#41413c')
        for x in (18, 63, 108):
            draw.rectangle((x, 8, x+3, 71), '#464640')
    elif name == 'voltage':
        draw.polygon([(40, 4), (77, 68), (3, 68)], dark)
        draw.polygon([(40, 10), (71, 65), (9, 65)], '#e1ac33')
        draw.polygon([(41,22),(31,44),(39,42),(34,57),(50,35),(41,37),(48,22)], dark)
    elif name == 'rail':
        draw.rectangle((8, 18, 39, 141), '#3a3d30', '#aaa990')
        draw.rectangle((9, 19, 38, 140), '#4e5141', '#272720', 2)
        for y in (28, 34, 126, 132):
            draw.line((15,y,32,y), '#1e1e19', 3)
            draw.line((16,y+2,31,y+2), '#908d7f')
        for y in (10, 149):
            bolt(draw, 24, y)
    elif name == 'shield':
        draw.polygon([(64,12),(95,21),(93,54),(83,70),(64,83),(45,70),(35,54),(33,21)], ink)
        draw.polygon([(64,19),(89,26),(86,52),(78,66),(64,76),(50,66),(42,52),(39,26)], '#424536')
        for dx in (-18, 0, 18):
            x = 64+dx
            length = 18 if dx == 0 else 9
            draw.line((x-5,46,x-3,46,x,46-length,x+3,46+length,x+5,46), ink, 3)
    elif name == 'stencil':
        skull(draw, 64, 57, ink, '#50523c')
        draw.line((21, 94, 107, 94), ink, 2)
        lettering(draw, (64, 106), 'BLACK MARKET', 11, ink)
    elif name == 'emblem':
        draw.ellipse((7, 7, 72, 72), '#3e5d56')
        draw.rectangle((31, 17, 48, 62), '#e2ddc3')
        draw.rectangle((17, 31, 62, 48), '#e2ddc3')
    elif name == 'labels':
        draw.rectangle((16,16,143,79), outline=ink, width=2)
        lettering(draw, (80,36), '7.62 MM', 23, ink)
        lettering(draw, (80,63), 'BALL   M80   200 RD', 12, ink)
    elif name == 'latch':
        draw.rectangle((13, 7, 50, 88), '#393934', '#a49f87', 2)
        draw.rectangle((20, 16, 43, 51), '#6e6c5c', '#151614', 2)
        draw.rectangle((15, 47, 48, 71), '#888578', '#262724', 3)
        draw.line((19, 51, 44, 51), ink, 2)
        bolt(draw, 32, 27)
        bolt(draw, 32, 79)
    elif name == 'terminal':
        console(draw)
    elif name == 'keypad':
        draw.rectangle((6, 6, 89, 121), '#1f211d', '#7a7969')
        for i, digit in enumerate('123456789*0#'):
            x, y = 13+i%3*25, 14+i//3*26
            color = ['#9d452e','#8c8a76','#56825b'][i-9] if i >= 9 else '#565851'
            draw.rectangle((x, y, x+19, y+20), color, '#141512')
            draw.line((x+1, y+1, x+18, y+1), '#a29c8d')
            lettering(draw, (x+10, y+10), digit, 14, '#ece7d3')
    elif name == 'relays':
        draw.rectangle((9, 12, 86, 61), '#d1c6a6', '#201f1b', 4)
        draw.arc((18,23,77,82), 205, 335, dark, 2)
        draw.line((48, 55, 62, 24), '#a42718', 2)
        lettering(draw, (42, 41), 'V', 11, dark)
        for x in (22, 47, 72):
            draw.ellipse((x-9, 71, x+9, 89), '#a38c67', dark, 3)
            draw.ellipse((x-5, 75, x+5, 85), '#edab2e' if x < 50 else '#74331d')
        for y in (100,106,112):
            draw.rectangle((12, y, 83, y+3), '#181915')
    elif name == 'token':
        for radius, color in [(46,'#6f491f'),(43,'#e7bf64'),(40,'#815626'),(36,'#be9146')]:
            draw.ellipse((48-radius,48-radius,48+radius,48+radius), color)
        lettering(draw, (48, 48), '$', 49, '#69441e')
        lettering(draw, (47, 46), '$', 49, '#f3d780')
    if name in ('olive', 'paint', 'steel', 'shield', 'emblem', 'stencil', 'labels'):
        for x in (9, w-10):
            for y in (9, h-10):
                bolt(draw, x, y)


def panel(name, w, h, pigment, rng):
    def noise(width, height):
        source = rng.normal(size=(height, width)).astype('float32')
        return np.asarray(Image.fromarray(source).resize((w, h), Image.Resampling.BICUBIC))

    y, x = np.mgrid[:h, :w]
    edge = np.minimum.reduce([x, y, w-1-x, h-1-y])
    scratches = noise(w, h)
    cloud = noise(8, 8)
    base = np.array(list(bytes.fromhex(pigment)), float)
    rgb = np.broadcast_to(base, (h,w,3)).copy()
    if name in ('beacon', 'lamp', 'coil'):
        # A painted fluorescent tube with dark ferrules and a bright centre.
        light = .63 + .58*np.sin(np.pi*x/w) - .31*np.cos(2*np.pi*y/h)
        light += .26*np.exp(-((x-.4*w)/4)**2)
        rgb *= light[..., None]
        rgb += 32*np.exp(-((x-w*.45)/9)**2)[..., None]
        rgb[y % 8 == 0] *= .9
        return Image.fromarray(np.uint8(np.clip(rgb, 0, 255)))
    if name == 'tape':
        rgb[((x+y*.8) % 35) < 17] = [38,36,31]
    elif name == 'timber':
        grain = noise(8, 92) + .55*noise(15, 52)
        rgb += grain[..., None]*14
        rgb[y%32 < 3] *= .38
        rgb[y%32 == 3] += 21
    elif name == 'canvas':
        rgb[(x+y) % 4 < 2] *= .82
    elif name in ('band', 'conduit', 'rubber', 'copper'):
        rgb += (14*np.cos((x/w-.4)*5))[..., None]
        if name == 'rubber':
            rgb[(y%8) < 3] *= .57
        if name == 'copper':
            rgb[y%7 < 3] *= .58
            rgb[y%7 == 3] += 44
    img = Image.fromarray(np.uint8(np.clip(rgb, 0, 255)))
    details(name, img)
    if name == 'terminal':
        rgb = np.array(img, float)
        rgb[y%3 == 1] *= .65
        return Image.fromarray(np.uint8(rgb))
    brush = ImageDraw.Draw(img)
    for _ in range(w*h//255):
        u, v = rng.integers([2,2], [w-2,h-2])
        color = '#a19980' if rng.random() < .4 else '#33291e'
        brush.line((u,v,u+rng.integers(-8,10),v+rng.integers(-2,4)), color)
    rgb = np.array(img, float)
    wear = noise(w//2, h//2)*.7 + cloud*.35 + scratches*.34
    # Oxidation around seams, rubbed edges and a directional baked highlight.
    rust = np.clip((wear + np.exp(-edge/6) - 1.28)*.65, 0, .78)
    rgb += (np.array([98,56,31])-rgb) * rust[..., None]
    rgb *= (.94 + .09*cloud + .07*noise(4,3) + .12*np.cos(x/w*4-1.6) - .16*y/h)[..., None]
    rgb += (scratches*6 + noise(3,h)*2)[..., None]
    rgb[edge < 4] *= .48
    rgb[(edge == 4) | (edge == 5)] += 31
    rgb[(edge < 8) & (wear > .99)] += 55
    rgb[edge == 6] *= .77
    return Image.fromarray(np.uint8(np.clip(rgb, 0, 255)))


def field_sheet():
    sheet = Image.new('RGB', (512,512))
    rng = np.random.default_rng(163)
    for name, (x,y,w,h,pigment) in PANELS.items():
        sheet.paste(panel(name, w, h, pigment, rng), (x,y))
    return sheet.quantize(colors=256, method=Image.Quantize.MEDIANCUT)
