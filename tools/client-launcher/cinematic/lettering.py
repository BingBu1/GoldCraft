"""Render the launcher wordmark, with custom angular Chinese display lettering."""

import argparse
from pathlib import Path

import cv2 as cv
import numpy as np
from PIL import Image, ImageDraw, ImageFont


def characters():
    """Draw at three times layout resolution to retain the tips of the cuts."""
    panel = Image.new("L", (3 * 966, 3 * 328))
    d = ImageDraw.Draw(panel)
    offset = 10

    def mark(*points, fill=255):
        d.polygon([((xx + offset) * 3, (yy + 6) * 3) for xx, yy in points], fill)

    # 大. The right leg has a deliberate break where the crossbar ends.
    mark((12, 67), (300, 67), (300, 129), (12, 129))
    mark(
        (116, 1),
        (194, 1),
        (187, 94),
        (170, 159),
        (150, 211),
        (105, 270),
        (52, 306),
        (-5, 318),
        (-5, 244),
        (45, 223),
        (85, 186),
        (106, 144),
    )
    mark(
        (157, 143),
        (219, 143),
        (249, 199),
        (302, 236),
        (302, 316),
        (251, 295),
        (202, 253),
        (161, 193),
    )
    mark((118, 68), (133, 68), (112, 89), fill=0)
    mark((244, 254), (310, 277), (310, 287), fill=0)
    # 灾. Negative space around the central 火 remains open at thumbnail sizes.
    offset = 332
    mark((110, 1), (190, 1), (202, 37), (122, 37))
    mark(
        (6, 38),
        (295, 38),
        (295, 124),
        (233, 124),
        (233, 91),
        (68, 91),
        (68, 124),
        (6, 124),
    )
    mark(
        (115, 103),
        (184, 103),
        (178, 162),
        (166, 205),
        (140, 246),
        (99, 280),
        (41, 306),
        (0, 316),
        (0, 249),
        (60, 230),
        (95, 208),
        (110, 179),
    )
    mark((8, 136), (73, 136), (100, 204), (33, 204))
    mark((228, 136), (295, 136), (261, 199), (194, 199))
    mark(
        (179, 163),
        (209, 209),
        (245, 231),
        (301, 246),
        (301, 315),
        (240, 299),
        (196, 278),
        (150, 242),
        (136, 210),
    )
    mark((20, 269), (0, 277), (-1, 283), fill=0)
    # 变. Square shoulders, open counters and two wide, intersecting leg strokes.
    offset = 650
    mark((108, 1), (187, 1), (203, 38), (126, 38))
    mark((4, 38), (301, 38), (301, 84), (4, 84))
    mark((82, 77), (144, 77), (135, 151), (74, 151))
    mark((155, 77), (214, 77), (214, 151), (155, 151))
    mark((19, 94), (74, 94), (60, 147), (-3, 147))
    mark((224, 94), (279, 94), (305, 147), (240, 147))
    mark(
        (16, 161),
        (286, 161),
        (286, 202),
        (233, 247),
        (153, 283),
        (56, 309),
        (-2, 316),
        (-2, 265),
        (99, 244),
        (162, 226),
        (210, 202),
        (16, 202),
    )
    mark(
        (24, 211),
        (107, 211),
        (161, 235),
        (242, 255),
        (308, 262),
        (308, 316),
        (211, 298),
        (113, 271),
        (66, 247),
    )
    mark((306, 45), (263, 83), (308, 61), fill=0)
    # Two thin register breaks in the print, aligned across the glyphs.
    d.polygon([(184, 737), (990, 458), (558, 622)], 0)
    d.polygon([(1804, 752), (2897, 327), (2273, 584)], 0)
    return panel.crop(panel.getbbox())


def latin(text, font_path, tracking):
    font = ImageFont.truetype(str(font_path), 231)
    image = Image.new("L", (5400, 420))
    d = ImageDraw.Draw(image)
    x = 12.0
    for letter in text:
        d.text((round(x), 8), letter, font=font, fill=255)
        x += d.textlength(letter, font=font) + tracking
    return image.crop(image.getbbox())


def masthead(texture, condensed):
    """The charcoal logotype is printed separately from the art at every window size."""
    canvas = Image.new("RGBA", (2160, 1070))
    black, red = (20, 20, 21), (199, 37, 22)

    def paste(image, x, y, w, h, tone):
        alpha = image.resize((w * 2, h * 2), Image.Resampling.LANCZOS)
        ink = Image.new("RGBA", alpha.size, tone)
        ink.putalpha(alpha)
        canvas.alpha_composite(ink, (x * 2, y * 2))

    paste(latin("COUNTER-STRIKE", condensed, 20), 46, 23, 470, 51, black)
    paste(latin("1.6", condensed, 13), 534, 23, 78, 51, red)
    paste(characters(), 26, 95, 997, 337, black)
    paste(latin("ZOMBIE SCENARIO", condensed, 36), 194, 457, 681, 51, red)
    d = ImageDraw.Draw(canvas)
    for i in range(4):
        x = 36 + i * 34
        d.polygon(
            [
                (2 * a, 2 * b)
                for a, b in ((x + 17, 457), (x + 39, 457), (x + 22, 508), (x, 508))
            ],
            fill=red,
        )
    d.polygon([(1776, 1016), (1811, 914), (2044, 914), (2044, 1016)], fill=red)
    warp = np.array([[0.985, -0.132, 130], [-0.037, 0.952, 80]], dtype=np.float32)
    rgba = cv.warpAffine(np.asarray(canvas), warp, canvas.size, flags=cv.INTER_CUBIC)
    with Image.open(texture) as image:
        paper = np.asarray(image.convert("L").resize(canvas.size), dtype=np.float32)
    wear = cv.GaussianBlur(paper, (0, 0), 6) - paper
    row = np.arange(rgba.shape[0], dtype=np.float32)[:, None]
    strength = np.where((row > 220) & (row < 871), 1, 0.27)
    alpha = rgba[:, :, 3].astype(np.float32)
    rgba[:, :, :3] = np.minimum(
        255,
        rgba[:, :, :3].astype(np.float32) * (255 / np.maximum(alpha, 1))[:, :, None],
    ).astype(np.uint8)
    rgba[:, :, 3] = np.minimum(
        alpha, np.clip(272 - 7.1 * wear * strength, 0, 255)
    ).astype(np.uint8)
    im = Image.fromarray(rgba)
    return im.crop(im.getbbox()).resize((1560, 760), Image.Resampling.LANCZOS)


def street_print(panorama, detail):
    """Register the detailed original painting to the extended still, keeping the margin."""
    with Image.open(panorama) as image:
        if image.size != (1536, 1024):
            raise ValueError("Expected the extended 1536x1024 street cover.")
        wide = np.asarray(
            image.convert("RGB").resize((2560, 1706), Image.Resampling.LANCZOS)
        )
    with Image.open(detail) as image:
        if image.size != (1536, 1024):
            raise ValueError("Expected the detailed 1536x1024 central panel.")
        close = np.asarray(image.convert("RGB"))
    # The outpainting kept the panel but shifted some of its brushwork by a few pixels.
    # Transfer the original's fine spatial frequencies without double contours at joins.
    result = wide.copy()
    panel = result[302:1326, 820:2356]
    low = cv.cvtColor(panel, cv.COLOR_RGB2GRAY)
    high = cv.cvtColor(close, cv.COLOR_RGB2GRAY)
    flow = cv.calcOpticalFlowFarneback(low, high, None, 0.5, 5, 27, 5, 7, 1.5, 0)
    y, x = np.mgrid[:1024, :1536].astype(np.float32)
    reg = cv.remap(
        close,
        x + flow[:, :, 0],
        y + flow[:, :, 1],
        cv.INTER_CUBIC,
        borderMode=cv.BORDER_REFLECT_101,
    ).astype(np.float32)
    blend = np.clip(
        np.minimum(np.minimum(x, 1535 - x), np.minimum(y, 1023 - y)) / 46, 0, 1
    )
    blend *= np.clip(
        1 - cv.blur(cv.absdiff(panel, reg.astype(np.uint8)).mean(2), (9, 9)) / 58, 0, 1
    )
    panel[:] = np.clip(panel + (reg - panel) * blend[:, :, None], 0, 255)
    # Let the interior lights and red flares come through the print without crushing the jaw.
    result = result.astype(np.float32)
    result += (result - cv.GaussianBlur(result, (0, 0), 1.25)) * 0.38
    result = (result - 102) * 1.085 + 102
    return Image.fromarray(np.clip(result, 0, 255).astype(np.uint8))


def section_art(poster):
    w, h = 1450, 592
    image = poster.crop((1240, 287, 2532, 815)).resize((w, h), Image.Resampling.LANCZOS)
    art = np.asarray(image, np.float32)
    y, x = np.ogrid[0:h, 0:w]
    base = np.array((25, 26, 28), np.float32)
    strength = np.clip((x / w - 0.04) * 1.55, 0, 1) * (1 - y / h) ** 1.85
    light = np.array([0.275, 0.225, 0.2], np.float32)
    return Image.fromarray(
        np.clip(base + (art - 47) * light * strength[:, :, None], 0, 255).astype(
            "uint8"
        )
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--paper", type=Path, required=True)
    parser.add_argument("--condensed", default="impact.ttf")
    parser.add_argument("--art", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    cv.setNumThreads(2)
    masthead(args.paper, args.condensed).save(
        args.output / "masthead.png", optimize=True
    )
    print_art = street_print(args.art / "panorama.png", args.art / "cover-defense.png")
    print_art.save(args.output / "street.jpg", quality=96, subsampling=0, optimize=True)
    section_art(print_art).save(args.output / "section.jpg", quality=94, subsampling=0)
