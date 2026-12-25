# SPDX-License-Identifier: GPL-3.0-or-later
"""Render the local launcher layers at build time. No fonts or files from the OS."""
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageOps

SOURCES = {
    'art/city/burnt_warehouse.jpg': '6004d1b5047f5f6253d0b1145d757ca5b21401a312c0f802dce1b66ac4751913',
    'art/paper/concrete_floor_worn_001.jpg': 'e29b45cdcd6d02fae3c087c456196ffa750779a9b62e7071aa3831dc322a0cc4',
    'art/plates/skull.png': '3561a054b0a9d4c51c7e6bd625814ae533541537d39d4515baa860ad952d5a8a',
    'exhibition/avenue.png': 'ff459a19b9e106b7d02a7723a0c66361b109c209477763c6a6ce36e5ce6adbe1',
    'exhibition/rescue.png': 'eb64139d105e9d4623f705a2b36a3a3ef0e4592d1ae52994ceabdb1ec8401811',
    'exhibition/keyart.jpg': '49ca3671eac16f55127ebed8fb4a08ef40e0daa0d30439f039b98f5af85677e3',
    'street-art/masthead.png': '01a3d1e99d624db0861bb6594b908af544a4586e86c3f38d68b91bb16184dbce',
}
RESAMPLE = Image.Resampling.LANCZOS
PANEL = (630, 1065)


def rgb(pixels):
    return Image.fromarray(np.clip(pixels, 0, 255).astype(np.uint8))


def ramp(t):
    t = np.clip(t, 0, 1)
    return t * t * (3 - 2 * t)


def mix(a, b, weight):
    return a + (b - a) * weight[..., None]


def field(size):
    w, h = size
    return np.meshgrid(np.arange(w, dtype=np.float32) / w, np.arange(h, dtype=np.float32) / h)


def warehouse(folder):
    # Project the equirectangular photograph into a rectilinear camera.
    sky = Image.open(folder / 'art/city/burnt_warehouse.jpg')
    sky.draft('RGB', (4096, 2048))
    x, y = field((1920, 1080))
    u, v = (x - .5) / .36, (y - .49) / .64
    azimuth = .424 + np.arctan(u) / (2 * np.pi)
    elevation = .5 + np.arctan2(v, np.sqrt(1 + u * u)) / np.pi
    pixels = np.asarray(sky)[(elevation * sky.height).astype(int), (azimuth * sky.width).astype(int)]
    base = rgb(pixels).filter(ImageFilter.GaussianBlur(3.8))
    light = np.asarray(base.convert('L'), dtype=np.float32) / 255
    veil = np.exp(-((x - .18)**2 / .081 + (y - .33)**2 / .125))
    bloom = np.exp(-((x - .97)**2 / .029 + (y - .4)**2 / .21))
    light = (.14 + light ** 1.65 * .67 + veil * .36 + bloom * .1) * (1 - ramp((y - .1) / .97) * .82)
    color = np.array([5, 10, 16]) + light[..., None] * [103, 133, 156]
    color += (bloom * (.22 + light))[..., None] * [95, 46, 11]
    color += np.random.default_rng(7).normal(0, 1.5, (1080, 1920, 1))
    return rgb(color)


def rescue(folder):
    # Remove the green backing and green spill from the supplied foreground.
    r, g, b = np.asarray(Image.open(folder / 'exhibition/rescue.png').convert('RGB'),
                         dtype=np.float32).transpose(2, 0, 1)
    alpha = ramp((191 - (g - np.maximum(r, b))) / 175)
    g = np.minimum(g, np.maximum(r, b) + 4)
    subject = rgb(np.stack((r, g, b, 255 * alpha), axis=2))
    plate = ImageOps.mirror(Image.open(folder / 'exhibition/avenue.png')).convert('RGB')
    plate = ImageOps.fit(plate, PANEL, method=RESAMPLE, centering=(.88, .16))
    stage = ImageOps.colorize(plate.convert('L'), '#201519', '#ffe2a9').convert('RGBA')
    stage.alpha_composite(subject.resize((1170, 1170), RESAMPLE), (-365, 18))
    x, y = field(PANEL)
    color = np.asarray(stage.convert('RGB'), dtype=np.float32)
    glow = np.exp(-((x - .92)**2 / .04 + (y - .38)**2 / .05))
    return rgb((color - 30) * [1.1, 1.04, 1.02] + [29, 25, 24] + glow[..., None] * [122, 38, 9])


def identity(folder):
    # Raised rolled edge, punched hole and embossed unit mark on two steel tags.
    # All lettering in the live interface is rendered separately by VGUI.
    paper = Image.open(folder / 'art/paper/concrete_floor_worn_001.jpg').convert('L')
    rng = np.random.default_rng(619)
    x, y = field(PANEL)
    metal = np.asarray(paper.crop((0, 0, *PANEL)), dtype=np.float32)
    cloth = (metal * .4 + 8 * np.sin((x + y * .48) * 450) * np.cos((x - y) * 410))
    stage = rgb(cloth[..., None] * [.58, .9, 1.08] + [1, 9, 16]).convert('RGBA')
    w, h = 366, 584
    y, x = np.mgrid[:h, :w].astype(np.float32)
    a, b = np.abs(x - w / 2) - w / 2 + 79, np.abs(y - h / 2) - h / 2 + 79
    edge = 67 - np.hypot(a.clip(0), b.clip(0)) - np.minimum(np.maximum(a, b), 0)
    hole = np.hypot(x - w / 2, y - 61) - 20
    mask = Image.new('L', (w, h))
    d = ImageDraw.Draw(mask)
    for xx in [150, 216]:
        d.line([(xx + 23, 176), (xx - 23, 353)], 255, width=25)
    for yy in [230, 298]:
        d.line([(83, yy), (283, yy)], 255, width=22)
    for xx in range(77, 291, 7):
        d.rectangle((xx, 409, xx + rng.integers(1, 7), 458), 255)
    stamp = np.asarray(mask.filter(ImageFilter.GaussianBlur(2)), dtype=np.float32) / 255
    surface = (10 * ramp(edge / 9) - 6 * ramp((edge - 12) / 6) + 2 * ramp((edge - 25) / 6)
               + 3 * ramp(hole / 4) - 4 * stamp)
    vy, vx = np.gradient(surface)
    specular = (vx + vy) / np.sqrt(2 * (vx * vx + vy * vy + 1))
    brushed = rng.normal(0, 2.5, (h, 1)) + rng.normal(0, 4, (h, w))
    gleam = 50 + 143 * np.exp(-((x * .61 - y + 47) / 158)**2) + 56 * np.exp(-((x + y - 624) / 139)**2)
    light = gleam + 1.7 * (metal[:h, :w] - 75) + brushed - stamp * 40 + specular * 154
    ink = light[..., None] * [.77, .9, 1.0] + [7, 9, 11]
    tag = rgb(ink)
    tag.putalpha(rgb(255 * ramp(np.minimum(edge, hole) / 1.6)))
    for angle, pos in [(-24, (315, 385)), (19, (276, 385))]:
        piece = tag.rotate(angle, resample=Image.Resampling.BICUBIC, expand=True)
        start = (pos[0] - piece.width // 2, pos[1] - piece.height // 2)
        shadow = Image.new('RGBA', piece.size)
        shadow.putalpha(piece.getchannel('A').filter(ImageFilter.GaussianBlur(13)))
        stage.alpha_composite(shadow, (start[0] + 12, start[1] + 16))
        stage.alpha_composite(piece, start)
    # Chain strands follow the two rotated eyelets.
    y, x = np.mgrid[-15:16, -15:16].astype(np.float32)
    radius = np.hypot(x, y)
    gleam = (17 + 121 * ramp((13 - radius) / 4) * ramp((6 - x - y) / 17)
             + 180 * np.exp(-((x + 5)**2 + (y + 6)**2) / 12))
    bead = rgb(gleam[..., None] * [.9, .96, 1.08])
    bead.putalpha(rgb(255 * ramp((13 - radius) / 2)))
    for x0, y0, x1 in [(409, 175, 349), (409, 175, 601), (201, 167, 49), (201, 167, 252)]:
        count = int(np.hypot(x1 - x0, y0 + 28) / 23)
        ImageDraw.Draw(stage).line([(x0, y0), (x1, -28)], '#7e8d94', 7)
        for t in np.linspace(0, 1, count + 1):
            stage.alpha_composite(bead, (int(x0 + (x1 - x0) * t) - 15, int(y0 - (y0 + 28) * t) - 15))
    return stage.convert('RGB')


def plate(source):
    x, y = field(PANEL)
    pixels = np.asarray(source.convert('RGB'), dtype=np.float32)
    # A common black point keeps the live captions legible on every illustration.
    pixels *= (.98 - .22 * (2 * x - 1)**4 - .08 * (2 * y - 1)**2)[..., None]
    pixels = mix(pixels, np.array([12, 19, 26]), ramp((y - .39) / .315))
    pixels += np.random.default_rng(23).normal(0, 1.85, (*x.shape, 1))
    return rgb(pixels)


def symbol(kind):
    """Monochrome taskbar engravings. A common 24-unit grid keeps the strokes aligned."""
    icon = Image.new('L', (192, 192))
    d = ImageDraw.Draw(icon)

    def path(*points, width=2):
        d.line([(round(x * 8), round(y * 8)) for x, y in points], 255, width=round(width * 8), joint='curve')

    def box(x, y, w, h, outline=False):
        d.rectangle((x * 8, y * 8, (x + w) * 8, (y + h) * 8), fill=None if outline else 255,
                    outline=255, width=15)

    if kind == 'home':
        path((1, 11), (12, 2), (23, 11), width=2.3)
        path((4, 11), (4, 21), (9, 21), (9, 14), (15, 14), (15, 21), (20, 21), (20, 11))
    elif kind == 'list':
        for y in (4, 11, 18):
            box(2, y, 3, 3)
            box(8, y, 14, 2)
    elif kind == 'server':
        for y in (3, 13):
            box(2, y, 20, 8, True)
            box(5, y + 3, 2, 2)
            box(13, y + 3, 6, 2)
    elif kind == 'leave':
        path((13, 3), (3, 3), (3, 21), (13, 21))
        path((9, 12), (22, 12))
        path((16, 6), (22, 12), (16, 18))
    elif kind == 'refresh':
        d.arc((26, 26, 166, 166), -45, 237, fill=255, width=17)
        path((15, 8), (21, 8), (21, 2))
    elif kind == 'close':
        path((5, 5), (19, 19))
        path((5, 19), (19, 5))
    elif kind == 'speaker':
        path((3, 9), (9, 9), (18, 4), (18, 20), (9, 15), (3, 15), (3, 9))
        path((6, 15), (7, 21), (10, 21), (9, 15))
        path((21, 9), (21, 15))
    elif kind == 'players':
        d.ellipse((41, 24, 116, 100), outline=255, width=17)
        d.arc((11, 98, 145, 210), 180, 360, fill=255, width=17)
        d.arc((87, 32, 161, 105), -77, 78, fill=255, width=16)
        d.arc((87, 107, 184, 207), -75, 0, fill=255, width=16)
    im = Image.new('RGBA', (72, 72), 'white')
    im.putalpha(icon.resize(im.size, RESAMPLE))
    return im


def render(folder: Path, dest: Path):
    files = {}

    def store(key, name, im):
        target = dest / name
        if target.suffix == '.jpg':
            im.save(target, quality=94, subsampling=0, optimize=True)
        else:
            im.save(target)
        files[key] = target

    store(2101, 'warehouse.jpg', warehouse(folder))
    badge = Image.open(folder / 'art/plates/skull.png').convert('RGBA')
    badge = badge.crop(badge.getbbox())
    badge.thumbnail((160, 160), RESAMPLE)
    store(2102, 'badge.tga', badge)
    cover = Image.open(folder / 'exhibition/keyart.jpg')
    battle = cover.crop((1486, 710, 2194, 1440)).resize((630, 650), RESAMPLE)
    background = Image.new('RGB', PANEL)
    background.paste(ImageOps.flip(battle).filter(ImageFilter.GaussianBlur(5)), (0, 650))
    background.paste(battle)
    store(2110, 'assault.jpg', plate(background))
    # The same battle in a much wider crop supplies the title of the room
    # window. Fade out both the caption area and the close button at source.
    cap = ImageOps.fit(cover.crop((850, 743, 2360, 1165)), (1071, 252), method=RESAMPLE)
    x, y = field(cap.size)
    mask = ramp((x - .20) / .47) * ramp((1 - y) / .63) * ramp((1.12 - x) / .295)
    cap.putalpha(rgb(228 * mask))
    store(2115, 'room.tga', cap)

    avenue = Image.open(folder / 'exhibition/avenue.png')
    town = ImageOps.fit(avenue.crop((241, 73, 1170, 1024)), (630, 710), method=RESAMPLE, centering=(.37, .5))
    background.paste(ImageOps.flip(town).filter(ImageFilter.GaussianBlur(5)), (0, 710))
    background.paste(town)
    store(2111, 'avenue.jpg', plate(background))
    store(2112, 'rescue.jpg', plate(rescue(folder)))
    store(2113, 'identity.jpg', plate(identity(folder)))
    mark = Image.open(folder / 'street-art/masthead.png').convert('RGBA')
    mark = mark.crop(mark.getbbox())
    mark.thumbnail((404, 198), RESAMPLE)
    painted = np.array(mark)
    red = painted[:, :, 0].astype(int) > painted[:, :, 1].astype(int) + 45
    painted[:, :, :3] = np.where(red[:, :, None], [244, 160, 60], [241, 240, 234])
    store(2114, 'wordmark.tga', Image.fromarray(painted))
    for i, kind in enumerate(('home', 'list', 'server', 'leave', 'refresh', 'close', 'speaker', 'players')):
        store(2120 + i, kind + '.tga', symbol(kind))
    return files
