"""Package the rain portrait and legacy launcher marks for Windows."""
import argparse
from pathlib import Path

from PIL import Image, ImageColor, ImageDraw, ImageEnhance, ImageFilter, ImageOps


SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)
COAL = "#121921"
RIM = "#354957"
BONE = "#E0E1D5"
LIGHT = "#F2F0DA"
SHADE = "#A5B1AE"
RED = "#C85C4C"

# 96 x 96 design coordinates. Features with depth use three solid tones,
# allowing the Windows small icon to read on both light and dark surfaces.
def draw_mark():
    factor = 8
    img = Image.new("RGBA", (96*factor, 96*factor))
    d = ImageDraw.Draw(img)

    def polygon(points, tone):
        d.polygon([(round(x*factor),round(y*factor)) for x,y in points], fill=tone)

    polygon([(48,3),(70,9),(86,24),(91,49),(85,69),(72,81),(48,94),
             (24,81),(11,70),(5,49),(10,24),(26,9)], RIM)
    polygon([(48,7),(69,13),(82,27),(87,49),(81,67),(69,78),(48,89),
             (27,78),(15,67),(9,49),(14,27),(28,13)], COAL)
    polygon([(30,18),(47,13),(66,18),(77,31),(79,49),(71,58),
             (65,59),(64,71),(58,72),(58,81),(48,85),(38,80),
             (38,72),(32,70),(31,60),(25,57),(17,47),(20,30)], BONE)
    polygon([(20,30),(30,18),(47,13),(60,16),(44,22),(36,31),(25,39),(17,47)],LIGHT)
    polygon([(66,18),(77,31),(79,49),(71,58),(65,59),(64,71),(58,72),(58,81),
             (48,85),(51,74),(55,59),(72,47),(71,33)],SHADE)
    polygon([(21,36),(31,34),(43,42),(41,51),(34,55),(25,52),(21,46)],COAL)
    polygon([(53,42),(66,34),(75,38),(74,48),(68,54),(57,54),(53,49)],COAL)
    polygon([(45,52),(49,47),(53,52),(55,61),(49,58),(44,62)],COAL)
    polygon([(31,62),(39,65),(43,62),(49,65),(54,62),(63,63),
             (61,71),(54,72),(52,77),(45,75),(41,72),(33,71)],COAL)
    for x, y in ((36,64),(42,64),(48,66),(54,64),(60,64)):
        polygon([(x-1.5,y),(x+1.5,y),(x+1.2,y+5),(x-.9,y+4.8)], LIGHT)
    polygon([(48,13),(51,20),(45,29),(51,33),(46,44),(47,35),
             (40,31),(47,21),(45,14)],COAL)
    polygon([(73,56),(77,53),(76,60),(71,63),(69,69),(68,63)],RED)
    polygon([(31,43),(39,45),(36,48),(32,47)],RED)
    return img


def resize(master, size):
    margin = 1 if size <= 64 else round(size / 64)
    work = master.resize((size-2*margin,size-2*margin),Image.Resampling.LANCZOS)
    if size <= 32:
        alpha=work.getchannel("A")
        rgb=ImageEnhance.Contrast(work.convert("RGB")).enhance(1.13)
        rgb=rgb.filter(ImageFilter.UnsharpMask(radius=.54,percent=80,threshold=3))
        rgb.putalpha(alpha)
        work=rgb
    square=Image.new("RGBA",(size,size))
    square.paste(work,(margin,margin))
    return square


def painted_mark(source):
    with Image.open(source) as artwork:
        skull = artwork.convert("RGBA")
    alpha = skull.getchannel("A")
    box = alpha.point(lambda a: 255 if a >= 56 else 0).getbbox()
    if box is None or alpha.getextrema()[0] == 255:
        raise ValueError("The painted mark must have an actual transparent surround.")
    cutout = skull.crop(box)
    size = max(cutout.size)
    master = Image.new("RGBA", (size, size))
    master.alpha_composite(cutout, ((size-cutout.width)//2, (size-cutout.height)//2))
    return master


def scream_mark(source):
    """Trim the flat background but keep the black ink in the eye sockets and jaw."""
    with Image.open(source) as original:
        if original.size != (1024, 1024):
            raise ValueError("Expected the square woodcut skull.")
        im = original.convert("RGB")
    # Follow the exterior of the print, including the notch at the broken crown.
    edge = [(164,344),(211,351),(191,255),(212,158),(270,74),(387,11),(557,0),
            (599,13),(523,74),(560,137),(620,125),(628,32),(731,102),(814,167),
            (844,254),(825,376),(870,350),(842,469),(820,532),(743,602),(705,743),
            (679,871),(608,972),(551,1024),(410,1010),(336,926),(287,804),(248,610),
            (186,532),(159,435)]
    mask = Image.new("L", im.size)
    ImageDraw.Draw(mask).polygon(edge, fill=255)
    result = Image.new("RGBA", (1096,1096))
    # Increase the width of the face a little to fill the square at taskbar size.
    im.putalpha(mask.filter(ImageFilter.GaussianBlur(1.6)))
    result.alpha_composite(im.crop((150,0,876,1024)).resize((879,1024),Image.Resampling.LANCZOS),(109,34))
    return result


def cat_mark(source):
    """Validate and clean the transparent master before scaling in premultiplied RGBA."""
    with Image.open(source) as plate:
        if plate.width != plate.height or plate.width < 512 or 'A' not in plate.getbands():
            raise ValueError("The cat plate must be a square RGBA portrait at least 512 px wide.")
        art = plate.convert("RGBA")
    alpha = art.getchannel("A").point(lambda v: v if v >= 8 else 0)
    if alpha.getextrema() != (0, 255) or any(alpha.getpixel((x, y)) for x in (0, art.width-1)
                                             for y in (0, art.height-1)):
        raise ValueError("The cat needs a transparent surround.")
    art.putalpha(alpha)
    return art.resize((1254, 1254), Image.Resampling.LANCZOS)


def tiny_eyes(icon):
    """Optical corrections at the three sizes where the pupil is under one pixel."""
    # Left to right, the blue near eye and the foreshortened amber eye.
    patterns = {
        16: ((6, 6, (" -- ", "WBPB", "BLPB", ".LH.")),
             (11, 6, (".-.", "WPB", "BPB", ".L."))),
        20: ((7, 8, (".---.", "W+PPB", "BBPPB", ".LPLH", " .LL ")),
             (13, 7, (" .-.", ".W+B", ".BPB", ".LLH", " .L."))),
        24: ((9, 10, (".+---.", "BWPPBB", "BBPPBL", ".LLPLH", " .LLL.")),
             (17, 9, (".--.", "W+PB", "BBPB", "BLPL", ".HL."))),
    }
    for (x, y, pattern), colors in zip(patterns[icon.width], (
            ("#5777B7", "#80BDFF", "#B6DDFF", "#E5F2FF"),
            ("#AF5822", "#FF9930", "#FFCB50", "#FFF1AB"))):
        ink = dict(zip("-BLH", colors))
        ink.update({"P": "#1B1626", "W": "#FCF5E5", "+": "#DDD8DD", ".": "#433852"})
        for dy, row in enumerate(pattern):
            for dx, key in enumerate(row):
                if key != " ":
                    icon.putpixel((x+dx, y+dy), ImageColor.getrgb(ink[key]) + (255,))


def portrait_size(master, size):
    """Recover individual droplets and eye glints below the size of the desktop mark."""
    art = master
    if size <= 64:
        art = master.copy()
        d = ImageDraw.Draw(art)
        strength = min(1., 20 / size)

        def oval(x, y, w, h, ink):
            d.ellipse((x-w, y-h, x+w, y+h), fill=ink)

        if size > 24:
            # Preserve the original irises, slit pupils and eyelid contours.
            for x, y, rx, ry, bias in ((618, 618, 124, 105, 0), (991, 580, 74, 94, -7)):
                src = master.crop((x-rx, y-ry, x+rx, y+ry))
                factor = 1 + (.48 if bias else .30)*strength
                w, h = round(rx*factor), round(ry*factor)
                face = src.resize((2*w, 2*h), Image.Resampling.LANCZOS)
                face = ImageEnhance.Color(face).enhance(1.37)
                face = ImageEnhance.Brightness(face).enhance(1.14)
                mask = Image.new("L", face.size)
                ImageDraw.Draw(mask).ellipse((0,0,2*w-1,2*h-1), fill=255)
                art.paste(face, (x-w+bias, y-h), mask.filter(ImageFilter.GaussianBlur(5)))
        # Reinforce the red bead below the chin and the trail on the near cheek.
        for x, y, r in ((586,301,19), (138,530,18), (362,942,19), (822,1206,20)):
            radius = r * (1 + strength * 1.35)
            oval(x, y, radius, radius*1.13, "#EE2240")
            oval(x-3, y-radius*.38, radius*.48, radius*.33, "#FFDDD3")
        d.line([(421,714), (362,820), (362,941)], fill="#CD1939", width=round(7+23*strength))
    # Subpixel rose backlight supports the near-black ears on a dark taskbar.
    target = size * 4
    pad = max(1, round(target * .013))
    ink = art.resize((target-2*pad, target-2*pad), Image.Resampling.LANCZOS)
    high = Image.new("RGBA", (target, target))
    high.alpha_composite(ink, (pad, pad))
    rim = high.getchannel("A").filter(ImageFilter.MaxFilter(5 if size < 64 else 7))
    base = Image.new("RGBA", high.size, "#F38593")
    base.putalpha(rim.point(lambda a: round(a * (.79 if size <= 32 else .54))))
    base.alpha_composite(high)
    result = base.resize((size, size), Image.Resampling.LANCZOS)
    if size <= 24:
        tint = result.copy()
        tiny_eyes(tint)
        result = Image.blend(result, tint, .76)
    return result


def write_icon(output, source=None, scream=False, cat=False):
    output.parent.mkdir(parents=True, exist_ok=True)
    if cat and (scream or source is None):
        raise ValueError("--cat requires a transparent portrait via --source.")
    if scream and source is None:
        raise ValueError("--scream requires the woodcut plate via --source.")
    if cat:
        master = cat_mark(source)
    else:
        master = scream_mark(source) if scream else painted_mark(source) if source else draw_mark()
    frames = []
    for size in SIZES:
        if cat:
            frames.append(portrait_size(master, size))
            continue
        ink = master
        if scream and size <= 64:
            ink = master.copy()
            d = ImageDraw.Draw(ink)
            d.polygon([(629,432),(742,361),(772,402),(713,441)],fill="#ff3417")
            if size <= 32:
                d.polygon([(611,429),(771,338),(800,430),(679,463)],fill="#ff3a1e")
        frames.append(resize(ink,size))
    frames[-1].save(output,format="ICO",sizes=[im.size for im in frames],append_images=frames[:-1])
    frames[-1].save(output.with_suffix(".png"))
    with Image.open(output) as ico:
        if ico.ico.sizes() != {(v,v) for v in SIZES}:
            raise ValueError("Windows ICO did not retain all authored sizes.")
        for frame in frames:
            saved = ico.ico.getimage(frame.size).convert("RGBA")
            if saved.tobytes() != frame.tobytes():
                raise ValueError(f"ICO did not retain the original {frame.width} px drawing.")
    print("Prepared nine Windows ICO frames from 16 to 256 px.")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output",type=Path,required=True)
    parser.add_argument("--source",type=Path,help="Transparent portrait or vintage artwork.")
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--cat", action="store_true", help="Prepare the blue and amber rain portrait.")
    selection.add_argument("--scream", action="store_true", help="Prepare the red-eyed woodcut.")
    options = parser.parse_args()
    write_icon(options.output, options.source, options.scream, options.cat)
