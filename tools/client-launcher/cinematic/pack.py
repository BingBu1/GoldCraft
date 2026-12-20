"""Package finished 2D animation frames for the launcher's WIC decoder."""
import argparse
from hashlib import file_digest
import io
import json
from pathlib import Path
import re
import struct
from tempfile import NamedTemporaryFile

from PIL import Image


FRAME = re.compile(r"frame-([0-9]{4})\.png$")
SIZES = {(px, px) for px in (16, 20, 24, 32, 40, 48, 64, 128, 256)}
LIMIT = 64 * 1024 * 1024


def encode(file, size, quality, subsampling):
    with Image.open(file) as source:
        frame = source.convert("RGB")
    if frame.size != size:
        raise ValueError(f"{file}: expected dimensions {size}, got {frame.size}")
    with io.BytesIO() as out:
        frame.save(out, format="JPEG", quality=quality, subsampling=subsampling, optimize=True)
        return out.getvalue()


def pack(raw, output, icon, fps=24, quality=85, poster_index=164):
    files = sorted((int(m[1]), f) for f in raw.iterdir() if (m := FRAME.fullmatch(f.name)))
    if not fps <= len(files) <= 30*fps or [n for n,_ in files] != list(range(len(files))):
        raise ValueError("Animation frames must be contiguous from zero.")
    if not 0 <= poster_index < len(files) or not 60 <= quality <= 95:
        raise ValueError("The still frame and JPEG quality must be in range.")
    with Image.open(files[0][1]) as first:
        w, h = first.size
    if not (320 <= w <= 1920 and 180 <= h <= 1080 and 12 <= fps <= 60):
        raise ValueError("Frame dimensions or rate are outside the runtime range.")
    with Image.open(icon) as ico:
        if ico.format != "ICO" or ico.ico.sizes() != SIZES:
            raise ValueError("Expected a Windows icon with the nine shell sizes.")
    stamp = encode(files[poster_index][1], (w,h), 95, 1)
    output.mkdir(parents=True, exist_ok=True)
    hdr = struct.pack("<8s4i", b"BSCENE01", w, h, fps, len(files))
    path = output / "scene.frames"
    with NamedTemporaryFile(dir=output, prefix=".scene-", delete=False) as movie:
        temporary = Path(movie.name)
        try:
            movie.write(hdr)
            sizes_at = movie.tell()
            movie.write(bytes(4*len(files)))
            sizes = []
            total = 0
            for _,file in files:
                jpeg = encode(file, (w,h), quality, 2)
                total += len(jpeg)
                if not 4 <= len(jpeg) <= 512*1024 or total > LIMIT:
                    raise ValueError("Background frame data exceeds the launcher's size budget.")
                sizes.append(len(jpeg))
                movie.write(jpeg)
            movie.seek(sizes_at)
            movie.write(struct.pack("<" + "i"*len(sizes), *sizes))
            movie.close()
            temporary.replace(path)
        finally:
            movie.close()
            temporary.unlink(missing_ok=True)
    (output/"poster.jpg").write_bytes(stamp)
    (output/"launcher.ico").write_bytes(icon.read_bytes())
    assets = {}
    for p in (path, output/"poster.jpg", output/"launcher.ico"):
        with p.open("rb") as stream:
            assets[p.name] = dict(bytes=p.stat().st_size, sha256=file_digest(stream,"sha256").hexdigest())
    receipt = dict(width=w,height=h,fps=fps,frames=len(files),posterFrame=poster_index,
                   maxFrameBytes=max(sizes),jpegQuality=quality,jpegChromaSampling="4:2:0",files=assets)
    (output/"assets-report.json").write_text(json.dumps(receipt, indent=2)+"\n",encoding="utf-8")
    print(json.dumps(receipt),flush=True)


if __name__ == "__main__":
    options = argparse.ArgumentParser(description=__doc__)
    options.add_argument("--frames", type=Path, required=True)
    options.add_argument("--output", type=Path, required=True)
    options.add_argument("--icon", type=Path, required=True)
    options.add_argument("--fps", type=int, default=24)
    options.add_argument("--quality", type=int, default=85)
    options.add_argument("--poster-frame", type=int, default=164)
    cmd = options.parse_args()
    pack(cmd.frames, cmd.output, cmd.icon, cmd.fps, cmd.quality, cmd.poster_frame)
