#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack the owner's local GameUI resources. No online fetches or runtime player."""
from __future__ import annotations

import argparse
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import struct
import subprocess

import numpy as np
from PIL import Image
from preview import check, compress

ROOT = Path(__file__).resolve().parents[2]
WIDTH, HEIGHT = 2048, 1024
FRAMES, FPS = 242, 25
PIXELS = 512 * 384
MOVIE = "79d570a44efe96fcee8d460fbb055482babfe65f363c3a1226add888307d3826"
SCHEME = "a885c21a53d1b061d55549f72577c318ade4675c5a5c30c74bfafe63417e9b42"


def sources():
    # The numbers also identify the parts to the runtime. Preserve the actual
    # dimensions, straight alpha and the 1 px middle strips of each control.
    pictures = {}
    for i, name in enumerate(("zombisurvival", "quickstart", "roomlist", "studio")):
        pictures[i] = "Lobby/lobby_button_" + name
    pictures.update({
        4: "bg", 5: "taskbar", 6: "WeaponAuction/btn_reset_list",
        7: "Control/TextEntry/pulldownarrow_default@n",
        8: "Control/checkbox/checkbox_off", 9: "Control/checkbox/checkbox_on",
        13: "MapModeV2/Waiting_Big", 14: "MapModeV2/Playing_Big1",
        15: "Roomchief_big", 16: "roomchief", 17: "room_blank", 18: "line_bg",
        19: "Lobby/lobby_banner_season_off",
        52: "community/icon_channel", 53: "community/icon_friend",
        54: "community/icon_clan", 55: "community/icon_message",
        49: "Control/startbutton1", 50: "Control/startbutton2", 51: "Control/readybutton1",
    })
    for i, state in enumerate("noc"):
        pictures[10+i] = "Control/frame/btn_default_close@" + state
        pictures[46+i] = "Control/Button_Team/human@" + state
    for i, name in enumerate(("home", "roomlist", "vip_normal", "bulletin", "store",
                              "weaponmaking", "quest", "clan", "info", "option", "exit",
                              "room", "myinfo")):
        for j, state in enumerate("no"):
            pictures[20+i*2+j] = f"TaskBar/btn_{name}@{state}"
    for group, pattern in enumerate((
            "frame/window_default_{}", "frame_dehilight/window_default_{}",
            "ListPanel/window_default_{}", "Selected/Over_{}",
            "textentry/input_default_{}@n", "textentry/output_default_{}@n",
            "floatingmenu/pulldown_{}@n", "Selected/room_selected_{}")):
        for y, row in enumerate(("top", "center", "bottom")):
            for x, col in enumerate(("left", "center", "right")):
                pictures[60+group*10+y*3+x] = "Control/" + pattern.format(row+"_"+col)
    for x, col in enumerate(("left", "center", "right")):
        for y, state in enumerate("noc"):
            pictures[140+y*3+x] = f"Control/button/btn_default_{col}@{state}"
            pictures[150+y*3+x] = f"Control/button/btn_invensort_{col}@{state}"
            pictures[160+y*3+x] = f"Control/ListPanel/column_{col}_{state}"
        pictures[173+x] = "Control/TabButton/tab_big_abled_" + col + "_c"
        pictures[176+x] = "Control/TabButton/tab_big_disabled_" + col + "_n"
        pictures[170+x] = "Control/ListPanel/window_Roomchief_" + col
    return pictures


def atlas(read):
    panels = {}
    for index, label in sources().items():
        with Image.open(BytesIO(read("resource/" + label + ".tga"))) as image:
            panels[index] = image.convert("RGBA")
    check(all(panels[i].size == (210, 355) for i in range(4)), "lobby image dimensions")
    sheet = Image.new("RGBA", (WIDTH, HEIGHT))
    boxes = {}
    x = y = step = 0
    for index in sorted(panels, key=lambda i: (-panels[i].height, -panels[i].width, i)):
        image = panels[index]
        w, h = image.size
        if x+w+2 > WIDTH:
            y, step, x = y+step, 0, 0
        check(x+w+2 <= WIDTH and y+h+2 <= HEIGHT, "atlas overflow")
        # Extrude the perimeter so linear filtering never blends a neighbour.
        padded = np.pad(np.asarray(image), ((1, 1), (1, 1), (0, 0)), mode="edge")
        sheet.paste(Image.fromarray(padded), (x, y))
        boxes[index] = (x+1, y+1, w, h)
        x += w+2
        step = max(step, h+2)
    png = BytesIO()
    sheet.save(png, format="PNG", compress_level=9)
    probe = Image.open(BytesIO(png.getvalue())).convert("RGBA")
    for key, (x, y, w, h) in boxes.items():
        check(probe.crop((x, y, x+w, y+h)).tobytes() == panels[key].tobytes(), "atlas mismatch")
    return boxes, png.getvalue()


def video(movie, ffmpeg):
    check(sha256(movie).hexdigest() == MOVIE, "unexpected local movie")
    raw = subprocess.run([ffmpeg, "-v", "error", "-nostdin", "-threads", "2",
                          "-i", "pipe:0", "-an", "-pix_fmt", "yuv420p", "-f", "rawvideo", "-"],
                         input=movie, capture_output=True, check=True,
                         creationflags=subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS).stdout
    check(len(raw) == FRAMES*PIXELS*3//2, "movie frame count")
    frames = np.frombuffer(raw, "uint8").reshape(FRAMES, -1, 8)
    previous = frames[0].copy()
    blocks = [previous.tobytes()]
    for frame in frames[1:]:
        delta = frame - previous
        active = np.flatnonzero(delta.any(axis=1)).astype("<u2")
        blocks.extend((struct.pack("<I", len(active)), active.tobytes(), delta[active].tobytes()))
        previous[active] += delta[active]
        check(np.array_equal(previous, frame), "frame mismatch")
    payload = b"".join(blocks)
    return len(payload), compress(payload), sha256(raw).hexdigest()


def build(common, ffmpeg):
    hashes = {}

    def read(name):
        path = common / name
        check(path.resolve().is_relative_to(common) and path.is_file(), name)
        raw = path.read_bytes()
        hashes[name] = sha256(raw).hexdigest()
        return raw

    for name in ("Match/Match_Lobby_Ver2", "Match/Match_RoomList", "Match/Match_MakeRoomPopup",
                 "Res/TaskBarVer8", "Res/RoomList_ChattingManagerDlgVer2",
                 "MapModeV2/Room_RoomInformationV9", "Res/Room_RoomList_List"):
        read("resource/" + name + ".res")
    check(sha256(read("resource/TrackerScheme.res")).hexdigest() == SCHEME, "scheme")
    boxes, png = atlas(read)
    sound = read("sound/events/on mouse.wav")
    check(sound[:4] == b"RIFF" and sound[8:12] == b"WAVE", "hover sound")
    size, packed, movie_sha = video(read("resource/bg_bink.webm"), ffmpeg)
    meta = struct.pack("<8s4H4I", b"CSOHUB01", WIDTH, HEIGHT, len(boxes), FRAMES,
                       len(png), len(sound), size, len(packed))
    table = b"".join(struct.pack("<5H", k, *boxes[k]) for k in sorted(boxes))
    result = meta + table + png + sound + packed
    check(len(result) < 3*1024*1024, "lobby artwork budget")
    return result, dict(files=hashes, regions=boxes, count=len(boxes), frames=FRAMES, fps=FPS,
                        png=len(png), video=len(packed), expanded=size, raw_yuv=movie_sha,
                        bytes=len(result), sha256=sha256(result).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--common", type=Path, required=True)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    target = args.output.absolute()
    check(target.resolve() == target and target.parent.is_dir() and target.suffix == ".bin"
          and target.is_relative_to(ROOT / "build"), "invalid output")
    result, info = build(args.common.resolve(strict=True), args.ffmpeg)
    for path, data in ((target, result), (target.with_suffix(".json"),
                       (json.dumps(info, sort_keys=True, indent=1) + "\n").encode())):
        if path.exists():
            check(path.resolve() == path and path.stat().st_nlink == 1 and path.read_bytes() == data,
                  "preserve previously issued output")
        else:
            with path.open("xb") as out:
                out.write(data)
    print({k: v for k, v in info.items() if k not in ("files", "regions")})
