#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Render original mono GoldSrc cues from a local, hash-pinned bank of CC0 Foley.

Python 3.11, NumPy 1.26.4, SciPy 1.13.1, FFmpeg with MP3 decoding.
Supply the matching ID.mp3 recordings in one or more --foley folders. No networking or playback.
All in/out positions below are milliseconds. Each layer references only the
specified nonmusical recording. No game data or music is required. The page for a recording is
https://freesound.org/people/<uploader>/sounds/<ID>/ .
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import wave
from functools import lru_cache
from fractions import Fraction

for _key in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMEXPR_NUM_THREADS"):
    os.environ[_key] = "1"

import numpy as np
from scipy import signal, ndimage
import scipy

FS = 44100
OUT = 22050
TAU = math.tau
DEMO = (3, 24, 25, 29, 30)
FOLEY = ()
FFMPEG = None
INPUTS = {}
# Freesound recording ID -> uploader and SHA-256 of HQ MP3. CC0 1.0.
CREDITS = {
    50623: ("vibe_crc", "f6479f6b80d298abfcb37f1aad8f25db27cf57e01c9410d0c8439e0fd4af9100"),
    74488: ("qubodup", "0098a9823ab177fc35b0eceec7173448c48a5ef64e6d51e129746d7d3e0953f3"),
    89099: ("powpowrider", "dae12aa55f4dfc74005c34f0450211de8ec799989fa97746cf96082197c9d169"),
    93781: ("rdneubauer", "f55ce44bc79857fdef942e317da49f14d091f84e453b4e89e00538ac8fa6f1d9"),
    118068: ("G.Lamont", "0d73514b0cf432d44c138101e95066f39053082226ddb077b4644bdd11d3792d"),
    124561: ("alienistcog", "e2bafa048cc0e0302371ee450dd1550da81a8878cb1a95876e9bbcb44d63d47d"),
    126565: ("ikbenraar", "913e59ea17c71a65532cd1d6b919917d32824d581a26f7cea3e7abe055b2fe4a"),
    140711: ("j1987", "92f4063904d29e5b541c9d7af7f49ce960b022eae532db79480fdff4f4222856"),
    154841: ("pawsound", "513e8e1d86a3093e319b91369fdfc5bee5975171040366e3b9c2ffb61be48356"),
    171322: ("swidmark", "a233b73d78fc6af3d0dc8feb8df6daa86f660225fa378cf595fba354657e5f03"),
    181611: ("CapsLok", "d865d270f6d390d11da7a7d1a0c9ca99c9e5c8ad8d732a2b6293ea3d340811ae"),
    186374: ("samararaine", "0c130f9a45747d648ce6bf2f6351fded5ab860e2187cf91fd40a8aaf1cd674d1"),
    202094: ("spookymodem", "22cabc5eeb129a5bdf04d20518fdfa5665d1ac77291ae976eb315f0820ae1f78"),
    218319: ("SpliceSound", "e80c55d6b4f4163b7f4adb8e8bdf2ab19e7017156501f6d3441c85b1d6f97c34"),
    240594: ("the_yura", "37f4a283a35cd6aae2659595fad1df43790b31f056dae9f68dc393e88bf1d6e3"),
    244258: ("bajko", "00ead022834367888e418494fc5f93d5a226353031cdca4bd692e63fa895fc0f"),
    259758: ("mnslugger20", "0348a615ade23b322d1b98214cf36098f291463e32e771e7c9d4fb4101e4cfb7"),
    262635: ("j_p_higgins", "274a0ca9872b0048abc2c373545f6c26c5061f677eb2c8a3e9905cde0059b391"),
    265247: ("AnthonyChan0", "645c86f41f173966219e6fe1192eebd58710a3e78145cf7ee3a507761f0912d5"),
    267551: ("Yoyodaman234", "fbe6c67ce375ae9586e393b394ddfbf9221845696a6596692408508087fbcb23"),
    276939: ("gladkiy", "abab1b81781d59a25cdbc366714fc84b3a7133c56ea2ec1a39b92daed92bbf79"),
    342888: ("oscaraudiogeek", "f26a270c4fe94fd6f09c5ecf211098e8bf6c48c0999419d780e8e503732a7d71"),
    351312: ("petebuchwald", "5259233c31655974623b5aaa65169923e5143e819e8967415506922e1845addd"),
    382313: ("bottles", "a47d705449e1cdff47614c51b42304a73fb2494a90a5a0097feb05458b342918"),
    382709: ("hmoosher", "27da0ec8d28db8c59059a7bac18be917f8b1851cf10845c5ee77b19459882721"),
    383631: ("newagesoup", "5febdaec58d0f6444d846b43b31052b361e3809c98ffa0c67cbe318686767359"),
    385810: ("mickeymephistopheles", "cfb266d4321dba0421bb989c7fbcc8d43725428e65c8c09bd53d9dd3f015e6cf"),
    386208: ("ldezem", "6d9bdfbb2d03626dd3f863915bbcfe60bfc304c465bc5c75deed8eabc35b5bd9"),
    396240: ("weaveofkev", "ffd8e3cc4eebf2ea6676ac694755f697899f6386eb3ef74dcef2bd4dc947dd3e"),
    401609: ("1histori", "fb2f6ee249ab2434b68defdbb49d4e9332f382bfb4011e1df9e69aa9fdadadb3"),
    403253: ("The_Chemical_Workshop", "d1788e06beed3d22f38415e471fa46ddd8713d99b8bd6d98b966587e8e3e9048"),
    406197: ("kyles", "7d47db3055687043178bbfa73f930ff99eb5a04ea70c2d29feacda520ebcbad4"),
    406220: ("Anthousai", "33014e378770cecf556527f6363471a8e1fb5cdd004ee840cd72179e902d43cb"),
    414515: ("Kinoton", "babc68f0c0db67f34af6ff816814d433607275ab1536c2082d0f7fab8b2aa8d0"),
    431830: ("moosegravy", "8eb5f1e3f2fc72b3cbc7a12e798c7e6a31428708877dad7aae14f8f3f3f00f1f"),
    434338: ("draftcraft", "830ba69cb44c33f86820099584007a6da1a398fddaaccfb3c5185c4e187b8818"),
    434359: ("csengeri", "1eb7ddad74d711bdc337e848be80683c6650f19e92f28a3ce69c265236012d02"),
    449013: ("parabolix", "6fd5cbf0c82b83f31ec7fefba66db0d2b2a12f91da6acc9f4e5b33ba66c554ad"),
    450852: ("kyles", "108ecff14de9088fb335d820d7d43fe6530846fcde177932c688e623c2139c11"),
    455770: ("kyles", "9eb659dfda7904716284da3baf56f840ca579ad7206a317ca2b095fdad6c45d4"),
    457029: ("Breviceps", "8ae07633dffeb0fd6686aa55aa0abea5e4a46832bef61f04b2fd20f3b6791f65"),
    458423: ("Coniela", "00bd239c2a57e09b3ccf98c2be5e204cad7d6222080f289ced3ea2a9ac779c87"),
    462363: ("keng-wai-chane-chick-te", "cd46741a2f3144938589aefa1a9c5880c9a574cf5b02d1d1384d2538d7d4fc59"),
    465495: ("taure", "6b2fb0f09aa180c60506348ae52b2e25bda2fb3ca168e8e54db40dfc0ead2bef"),
    482267: ("npeng", "0c6316d3f926dfcea638f71105867039736c2446a2c1aa0e2fc69dd4ee4d638b"),
    500912: ("Bertsz", "acddec6cc4462525f42df77028cc8a5cab743cbf9168919fa399bcd899ac4a87"),
    515621: ("mrickey13", "09a38ccf223e3570d653719fd24af00741c1156de0e23a7f47c63b6f8b85f362"),
    519413: ("Iridiuss", "9656a256694a99d1628da400150187e02ffc7535e7f2d1fa3295b40ca4648c91"),
    520684: ("Tonik1105", "63ab3eb744668c6f95e97f7903dcd947283bd425ca92406821a6a4b3002002ca"),
    523403: ("C-V", "1c20919e6714948af24d46463bd940b4e1442f117f19357bd332f5f12cced25f"),
    530216: ("brittmosel", "cc57bf6242fef8c631f94c8bdb7f05e5c4060164bbaf67c1875da16cfd4073eb"),
    545523: ("rsellick", "8c70a942dae83d6c40673c2153e5c7e75a9bf029be3022013588eb8634e5e981"),
    546089: ("45t", "2b4ad63430176bed421b5ad9583547546f40ea820c4af49ec93f6ce63ed7d219"),
    553240: ("t-man95", "431e2d2a7e11e0eaa1ffa2545cb9c4f74880b6cc118ad74bd7ee1189432b7b9b"),
    554148: ("Nox_Sound", "53f0356a8376daf69ffbf939cf0d87e8feb0f75c1e44fb1175bc96c349d9ae00"),
    579884: ("yfjesse", "867acb3e28ff53c91ce0f60a68a141964192f8785a2614688aaf5361116bf18d"),
    592000: ("SamsterBirdies", "fbc04a0bcbdba5647d5546d33c853d3ba2ef4cd2e24095bb62113202076f93ef"),
    594042: ("SamsterBirdies", "996c39bb6abd3ca5e5c3b05b728dbdfdaf8b865ae92eb3cc2a0e08291643eed9"),
    594043: ("SamsterBirdies", "3e6303837eb03e98643be752703cafae058a2c0f6e8edb4427412f3c35b23d2b"),
    637533: ("kyles", "7d0ac55c43955b3533e4e894f446842ce08725722cd3e4428cf1d048def61b02"),
    665084: ("sunflora", "1d1f5921b0749372a14b2996eb75d1b602eeb76b83e4d21eb416ed67b0879329"),
    672392: ("Greener_Sounds", "bab5426fa2454b0318a19b45c61081abfd1920b47a8f7a40af2e2a2d544058d6"),
    696760: ("Headphaze", "30d9487e89c904dc214d470faffe35989fdee4aeb7cab0a1ca464be84ab36fb5"),
    706979: ("JesterWhoo", "ad164af2b61093f8964f076f0139c3491aa5df0a1dfa8407e8341725a5c0c22d"),
    713705: ("iainmccurdy", "5ab79e799f3b95ee8391784cc28e20a5c412e64f7f193f34c4d737f7ad296491"),
    726474: ("Canakinsound", "9588f287ba9a654aad5d164e775a7400cb99faa573a21048b1b344cd05624b1c"),
    753138: ("wavecal22", "28241f54799c23dd3ef86631783f6e162c1506060b3258f948e130a3d78b52a0"),
    777923: ("BlondPanda", "30acae4b56c352a5b8ae535217a30a8b8b5ed62adea534c249f2260430e07e8f"),
    810250: ("SethAuldsAudio", "f0d8d52d631760a50e71c998f950931734bd10fe54245a5a81689a5a4765f790"),
    815100: ("Kinoton", "f12c329a6ec18d9a59accfa06dca48a20a7925857aa69430e659bf1978899da5"),
    817032: ("modusmogulus", "b125d2e7f7109a5b968228e35ca30c2d7dd4200387c13cd908853e27a686bf61"),
    818514: ("artisan187", "fe33aafaf479f967cf9b17c5cc77adcef2dd53f28b42998ed9922df3f5cc45fb"),
    840471: ("JW_Audio", "24bd37e6c46909c6ce255df22674cb528c213bcbc49a15d8937d6ee61ecc818d"),
    852934: ("Mihacappy", "643e831f114ea438d6d101493cea000db735c3f3d90bf06165249a655fa68aef"),
    855248: ("qubodup", "46a7506c5b5c5429ea81235146957584924cc00641cbad206ffa5890d057d8b5"),
    856233: ("RICHERlandTV", "9310ca8d3b6f5e3366b7f0eeda46aa3d8a48d4469e6352aaa5548790a4b401ac"),
}


def samples(ms):
    return round(float(ms) * (FS / 1000))


def db(value):
    return 20 * math.log10(max(1.0e-12, float(value)))


def rms(x):
    return max(1.0e-12, float(np.sqrt(np.mean(x * x))))


def top_rms(x, n):
    n = min(len(x), max(1, n))
    s = np.cumsum(np.pad(x * x, (1, 0)))
    return float(np.sqrt((s[n:] - s[:-n]).max() / n))


def cutband(x, hp, lp, order=2):
    if hp:
        x = signal.sosfilt(signal.butter(order, hp, "highpass", output="sos", fs=FS), x)
    if lp:
        x = signal.sosfilt(signal.butter(order, lp, "lowpass", output="sos", fs=FS), x)
    return x


@lru_cache(maxsize=6)
def source(key):
    candidates = [folder / f"{key}.mp3" for folder in FOLEY]
    path = next((p for p in candidates if p.is_file()), None)
    if path is None or path.resolve() != path:
        raise ValueError(f"Missing source recording {key}")
    fingerprint = hashlib.sha256(path.read_bytes()).hexdigest()
    if key not in CREDITS or CREDITS[key][1] != fingerprint:
        raise ValueError(f"Recording {key} does not match the CC0 source list")
    INPUTS[key] = fingerprint
    args = [
        FFMPEG,
        "-nostdin",
        "-hide_banner",
        "-loglevel",
        "error",
        "-threads",
        "1",
        "-i",
        str(path),
        "-ar",
        str(FS),
        "-ac",
        "1",
        "-f",
        "f32le",
        "pipe:1",
    ]
    data = subprocess.check_output(args, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    return np.frombuffer(data, "<f4")


def k_filter(x):
    """Static response of the 48 kHz K-weighting sections, evaluated in Hz."""
    n = 1 << (len(x) + 4095).bit_length()
    z = np.exp((-1j * TAU / 48000) * np.fft.rfftfreq(n, 1 / OUT))
    shelf = 1.53512485958697 - 2.69169618940638 * z + 1.19839281085285 * z * z
    shelf /= 1 - 1.69065929318241 * z + 0.73248077421585 * z * z
    hp = (1 - 2 * z + z * z) / (1 - 1.99004745483398 * z + 0.99007225036621 * z * z)
    return np.fft.irfft(np.fft.rfft(x, n) * shelf * hp, n)[: len(x) + 1024]


def max_k(y, ms):
    """Strongest contiguous K-weighted window in dB. Include silence for short clips."""
    n = round(ms * OUT / 1000)
    s = np.cumsum(np.pad(y * y, (1, max(0, n - len(y)))))
    return float(-0.691 + 10 * np.log10(max(1.0e-16, np.max(s[n:] - s[:-n]) / n)))


def true_peak(x):
    """Peak including between-sample positions on an eightfold bandlimited grid."""
    n = len(x) + 1024
    spec = np.fft.rfft(x, n)
    if not n % 2:
        spec[-1] *= 0.5
    return float(8 * np.max(np.abs(np.fft.irfft(spec, 8 * n))))


def encode(pcm):
    f = io.BytesIO()
    with wave.open(f, "wb") as w:
        w.setparams((1, 2, OUT, len(pcm), "NONE", "not compressed"))
        w.writeframes(pcm.tobytes())
    return f.getvalue()


def analyse(pcm):
    x = pcm.astype(float) / 32768
    y = k_filter(x)
    fft = np.abs(np.fft.rfft(x)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / OUT)
    bands = (0, 60, 200, 650, 2300, 5000, 11026)
    relative = [
        round(100 * np.sum(fft[(f >= lo) & (f < hi)]) / np.sum(fft), 2)
        for lo, hi in zip(bands, bands[1:])
    ]
    return dict(
        peak_dbtp=round(db(true_peak(x)), 3),
        rms_db=round(db(rms(x)), 3),
        k400_db=round(max_k(y, 400), 3),
        k100_db=round(max_k(y, 100), 3),
        k20_db=round(max_k(y, 20), 3),
        decay_db=round(db(rms(x[-round(0.024 * OUT) :])), 2),
        onset_ms=round(1000 * np.where(np.abs(x) > 0.01)[0][0] / OUT, 2),
        power_percent=relative,
        centroid_hz=round(float(np.dot(f, fft) / np.sum(fft))),
    )


def write_file(root, name, data):
    p = root / name
    if (
        not p.is_relative_to(root)
        or p.resolve() != p
        or p.exists()
        and (not p.is_file() or p.stat().st_nlink != 1)
    ):
        raise ValueError(f"Unsafe destination: {name}")
    p.parent.mkdir(parents=True, exist_ok=True)
    if p.exists() and p.read_bytes() == data:
        return
    if p.exists():
        raise FileExistsError(f"Refusing to replace a differing asset, use a new output directory: {p}")
    with p.open("xb") as f:
        f.write(data)


class Track:
    def __init__(self, ident, ms):
        self.ident = ident
        self.x = np.zeros(2 * round(ms * OUT / 1000))
        self.events = 0
        self.materials = set()

    def add(
        self,
        key,
        src,
        at,
        ms,
        speed,
        gain,
        hp,
        lp,
        *,
        fade=16,
        rise=0.11,
        fall=0,
        flip=False,
        bite=0,
        snap=0,
        width=16,
    ):
        """Place a varispeed slice. gain is relative dB at the loudest short window.
        fall is a natural time constant, not the slice duration. snap discards
        leading room tone within a hand-picked transient. flip is tape reversal.
        """
        start = samples(at)
        n = min(samples(ms), len(self.x) - start)
        if n <= 0 or start < 0:
            raise ValueError((self.ident, key, at, ms))
        off = samples(src)
        sound = source(key)
        if snap:
            check = abs(sound[off : off + samples(snap)])
            off += max(0, int(np.argmax(check > check.max() * 0.19)) - 5)
        end = off + math.ceil(n * speed) + 48
        raw = sound[off:end].astype(float)
        if len(raw) < samples(3):
            raise ValueError((self.ident, key, src, len(sound) / FS))
        if speed != 1.0:
            pitch = Fraction(str(speed)).limit_denominator(256)
            raw = signal.resample_poly(raw, pitch.denominator, pitch.numerator, window=("kaiser", 8.0))
        y = raw[:n]
        n = len(y)
        if flip:
            y = y[::-1]
        y = cutband(y, hp, lp)
        y -= np.mean(y)
        norm = top_rms(y, samples(width))
        if norm < 1.0e-7:
            raise ValueError((self.ident, key, src, "silence"))
        y *= 10 ** (gain / 20) / norm
        if bite:
            y = np.tanh(bite * y) / bite
        if fall:
            y *= np.exp(np.arange(n) * (-1000 / (fall * FS)))
        for dur, z in ((rise, y), (fade, y[::-1])):
            k = min(n, samples(dur))
            z[:k] *= 0.5 - 0.5 * np.cos(np.linspace(0, np.pi, k))
        self.x[start : start + n] += y
        self.events += 1
        self.materials.add(key)

    def tap(self, lo, hi, delay, gain, hp=175, lp=4100, rate=1.0):
        # A short, filtered return off the target or a wall.
        y = self.x[samples(lo) : samples(hi)].copy()
        if rate != 1:
            ratio = Fraction(str(rate)).limit_denominator(160)
            y = signal.resample_poly(y, ratio.denominator, ratio.numerator)
        y = cutband(y, hp, lp)
        start = samples(delay)
        y = y[: len(self.x) - start]
        k = min(samples(14), len(y))
        y[-k:] *= np.linspace(1, 0, k)
        self.x[start : start + len(y)] += y * (10 ** (gain / 20))
        self.events += 1


def master(track, drive, bass, edge, release=48):
    """Band-limit, add controlled parallel compression, then set the peak ceiling.
    The mix is built at twice the playback rate. Preserve brief inter-layer gaps.
    """
    x = cutband(track.x, 42, 9700, 3)
    x += bass * cutband(x, 59, 210) + edge * cutband(x, 1440, 4200)
    x /= top_rms(x, samples(22))
    amp = np.sqrt(np.maximum(0, ndimage.uniform_filter1d(x * x, samples(15), mode="constant")))
    # Parallel body only at useful levels. Keep the first millisecond intact.
    blend = 1 + 0.39 * np.clip(1 - amp, 0, 1) * np.minimum(amp * 18, 1)
    x *= blend
    x *= 10 ** (drive / 20)
    # A smooth tape knee. Keep a direct path for transient contrast.
    x = 0.76 * np.tanh(x) + 0.24 * x / np.sqrt(1 + 0.76 * x * x)
    y = signal.resample_poly(x, 1, 2, window=("kaiser", 10.0))
    y -= y.mean()
    k = min(len(y) // 3, round(OUT * release / 1000))
    y[-k:] *= 0.5 + 0.5 * np.cos(np.linspace(0, np.pi, k))
    y[:5] *= np.linspace(0, 1, 5)
    # Shape contacts and repeated detonations. A wet hit can lead an acid blast by
    # 80 ms, and another bomb may land 200 ms later. Ease sparse
    # peaks ahead of time, preserving quiet fizz between the transients.
    if track.ident in (3, 25, 29):
        if track.ident == 3:
            ms, limits = (0, 38, 77, 145, 225), (1, 1, .40, .22, .08)
        elif track.ident == 25:
            ms, limits = (0, 79, 152, 300, 588), (1, 1, .43, .175, .045)
        else:
            ms, limits = (0, 58, 105, 156, 310, 622), (1, 1, .72, .38, .195, .05)
        ceiling = np.interp(np.arange(len(y)), np.asarray(ms) * OUT / 1000, limits)
        peaks = ndimage.maximum_filter1d(np.abs(y), round(.008 * OUT), mode="constant")
        gain = np.minimum(1., ceiling * true_peak(y) / np.maximum(peaks, 1.e-9))
        y *= ndimage.gaussian_filter1d(gain, .0014 * OUT)
    y *= 10 ** (-3.32 / 20) / true_peak(y)
    rng = np.random.Generator(np.random.PCG64(0x50564500 + track.ident))
    pcm = np.rint(y * 32768 + rng.random(len(y)) - rng.random(len(y))).astype("<i2")
    pcm[:2] = pcm[-4:] = 0
    return pcm


def acid(s):
    # The quick wet contact can recur under automatic fire. Keep the last
    # 80 ms clear for the rupture, even when hits arrive in rapid groups.
    a = s.add
    a(515621, 1, 0, 139, 1.09, -2.6, 450, 8300, fall=63)
    a(500912, 0, 0, 174, 0.94, -0.4, 98, 3590, fall=82)
    a(74488, 6860, 1, 122, 0.92, -1.4, 110, 2010, snap=38, fall=71)
    a(810250, 10, 3, 151, 0.85, -5.9, 712, 7400, snap=15, fall=75)
    a(726474, 576, 17, 99, 0.75, -3.8, 770, 6950, snap=14, fall=72)
    a(202094, 1147, 33, 176, 1.26, -2.9, 335, 2510, rise=8, fall=110, fade=68)
    a(713705, 10362, 43, 192, 0.88, -3.8, 980, 7470, rise=13, fall=126, fade=74)
    a(672392, 1287, 18, 204, 1.29, -0.2, 316, 3980, rise=4, fall=133, fade=73)
    s.tap(0, 66, 48, -15, 216, 3230, 0.89)


def rupture(s):
    # A breaking fluid membrane, pressurised spray, caustic hiss and bubbles.
    # The long, bright tail belongs to the full stack, never to a DOT tick.
    a = s.add
    a(401609, 32, 0, 223, 0.82, -0.1, 202, 7670, snap=24, fall=127)
    a(515621, 0, 0, 209, 0.69, -1.1, 514, 7300, fall=93)
    a(545523, 7802, 1, 188, 0.64, 0.9, 62, 686, snap=22, fall=102)
    a(546089, 74818, 2, 265, 0.72, -0.2, 160, 4180, snap=41, fall=163)
    a(462363, 385, 5, 353, 0.72, -1.8, 73, 1817, snap=20, fall=138)
    a(50623, 12094, 9, 448, 0.91, -1.0, 195, 5290, snap=27, fall=216, fade=105)
    a(726474, 11148, 47, 201, 0.57, -4.5, 742, 7610, snap=31, fall=129)
    a(382313, 28270, 59, 529, 0.67, -3.5, 962, 7160, rise=12, fall=307, fade=127)
    a(202094, 606, 35, 383, 0.71, -0.8, 368, 1838, rise=8, fall=244, fade=95)
    a(672392, 2047, 68, 441, 0.95, -0.75, 260, 3852, rise=15, fall=236, fade=121)
    a(713705, 16512, 225, 475, 0.56, -7, 1240, 7430, rise=19, fall=332, fade=129)
    a(382709, 14150, 361, 425, 0.53, -10.9, 1670, 6810, rise=13, fall=217, fade=151)
    a(672392, 1250, 151, 320, 0.81, -0.6, 255, 4310, rise=12, fall=214, fade=88)
    s.tap(7, 171, 93, -13, 123, 3140, 0.75)


def laser(s):
    # High voltage at the muzzle, then the downward sweep of a stretched
    # spring recorded with a contact mic. Keep this shorter than the gap
    # between main-beam cues. The two forks never repeat the sweep.
    a = s.add
    a(403253, 5488, 0, 86, 0.91, -2.4, 460, 7870, snap=27, fall=57)
    a(855248, 0, 0, 110, 0.85, -2.3, 390, 7150, fall=67)
    a(406197, 322, 2, 131, 1.33, 0.1, 110, 1220, fall=53)
    a(449013, 2510, 4, 122, 0.59, -6.8, 683, 5930, rise=3, fall=53)
    a(124561, 56813, 6, 221, 0.78, -1.3, 609, 7370, snap=9, fall=122, fade=81)
    a(385810, 97, 17, 225, 1.30, 1.0, 544, 6420, rise=6, fall=177, fade=89)
    a(840471, 131, 37, 124, 0.72, -9.5, 842, 5180, rise=7, fall=81, fade=58)
    a(519413, 28627, 39, 206, 0.96, -10, 610, 5400, rise=5, fall=117, fade=81)
    s.tap(0, 94, 84, -15.1, 580, 3250, 0.72)


def arc(s):
    # The charge jumps the initial gap, burns briefly, then finds two
    # further paths. Keep audible silence between the discharges.
    a = s.add
    a(396240, 774, 0, 125, 0.64, -1.7, 420, 9200, snap=22, bite=0.46)
    a(403253, 919, 0, 129, 0.33, -0.7, 340, 5350, snap=33, fall=102)
    a(706979, 987, 1, 123, 0.59, -2.4, 105, 3300, snap=21)
    a(553240, 76063, 0.5, 225, 1.23, 1.4, 65, 1180, snap=21, fall=106, fade=85, rise=2.1)
    a(406220, 0, 2, 92, 0.51, -1.2, 142, 2630, fall=55)
    a(265247, 227, 9, 99, 0.59, -6.5, 1040, 6400, snap=25)
    a(449013, 2510, 18, 149, 0.22, -4.3, 380, 4000, rise=5, fall=98)
    a(403253, 5488, 157, 83, 0.43, -4.5, 398, 6200, snap=27, fall=73)
    a(396240, 1656, 157, 85, 0.8, -4.5, 569, 7700, snap=25)
    a(406197, 321, 158, 129, 1.03, -3.8, 75, 530, fall=61)
    a(265247, 1490, 178, 72, 0.57, -8.7, 1270, 6410)
    a(449013, 16, 289, 213, 0.44, -6.6, 370, 7300, snap=16)
    a(396240, 1611, 289, 146, 0.84, -6.6, 500, 9220, snap=20)
    a(403253, 929, 300, 139, 0.63, -8, 710, 6400, fall=61)
    s.tap(280, 424, 416, -12, 261, 2730, 0.91)
    s.tap(0, 155, 52, -13, 210, 3900)
    s.tap(289, 399, 347, -14, 280, 4200, 0.87)


def blast(s):
    # Snap, fireball, initial spall, then gravity takes over.
    a = s.add
    a(126565, 924, 0, 265, 1.17, 0.2, 55, 8500, snap=22)
    a(554148, 19, 0.6, 403, 0.72, -0.4, 144, 7200, snap=22, fall=282)
    a(455770, 4460, 3, 480, 0.78, 0.4, 62, 7600, snap=30, fall=258)
    a(553240, 69778, 1.4, 831, 0.79, 1.25, 44, 3340, snap=32, fall=263, fade=140)
    a(267551, 1815, 29, 847, 0.61, -4.6, 103, 1680, rise=16, fall=238, fade=125)
    a(706979, 988, 47, 132, 0.72, -2.7, 398, 6100, snap=22)
    a(554148, 362, 79, 673, 0.83, -7.1, 460, 7300, rise=10, fall=378, fade=81)
    a(276939, 1900, 131, 553, 0.66, -16.7, 950, 7380, rise=8, fall=276, fade=56)
    a(554148, 8520, 267, 656, 0.94, -9.9, 280, 5200, rise=13, fall=291, fade=146)
    s.tap(0, 143, 104, -11, 105, 3100, 0.86)
    s.tap(71, 260, 271, -15, 134, 1840, 0.91)


def thunder(s):
    a = s.add
    a(403253, 5496, 0, 131, 0.28, -1, 520, 7950, snap=12, fall=106)
    a(126565, 563, 0, 206, 0.78, 0, 80, 7050, snap=22)
    a(434359, 3177, 2, 852, 0.82, -0.2, 51, 3200, rise=1.4, fall=255, fade=222)
    a(267551, 1706, 10, 988, 0.51, -0.4, 48, 1733, rise=3.5, fall=304, fade=212)
    a(396240, 771, 44, 245, 0.42, -5.1, 732, 7200, snap=28, fall=131)
    a(434359, 5140, 113, 845, 0.48, -4.2, 60, 860, rise=16, fall=220, fade=137)
    a(449013, 2530, 151, 283, 0.43, -8.5, 1070, 6160, rise=3, fall=159)
    a(267551, 2136, 363, 619, 0.39, -10.5, 60, 902, rise=47, fall=190, fade=139)
    s.tap(0, 247, 59, -10, 190, 3100, 0.93)
    s.tap(26, 338, 211, -13, 116, 1550, 0.69)


def rifle(s):
    # For the offline masking comparison only. The same stem plays in A/B.
    a = s.add
    a(450852, 219, 0, 539, 0.92, 0, 175, 9020, snap=24)
    a(259758, 68, 0, 116, 1.23, -1.3, 71, 490, snap=23, fall=64, fade=38)
    a(545523, 8556, 1, 150, 0.88, -0.4, 55, 633, snap=27)
    a(218319, 635, 52, 247, 0.89, -11, 1150, 8200, snap=22)


def frost(s):
    # An ice sphere crushed against concrete, then smaller glassy plates
    # shear away at different rates. The fine pieces land well after the crack.
    a = s.add
    a(406220, 0, 0, 312, 0.58, 0.4, 78, 7200, fall=183)
    a(262635, 129, 0, 136, 0.72, -2.9, 870, 9000, snap=22, fade=37)
    a(342888, 16927, 1.9, 248, 0.71, -0.72, 59, 2800, snap=24)
    a(482267, 1773, 5.3, 171, 0.78, 1.2, 52, 369, snap=12, fall=115)
    a(665084, 1106, 12, 163, 0.41, -3.5, 439, 5800, snap=23, fall=97)
    a(276939, 1865, 25, 521, 0.61, -4.41, 308, 7620, snap=15, fall=183, fade=114)
    a(154841, 1467, 47, 322, 0.40, -10.7, 203, 6900, rise=11.5, fade=88)
    a(262635, 528, 89, 167, 0.54, -6.5, 450, 7340, snap=19)
    a(665084, 663, 140, 145, 0.86, -6.7, 1146, 8600, snap=32)
    a(276939, 2237, 229, 490, 0.84, -9.4, 600, 7900, rise=21, fall=225, fade=102)
    a(406220, 13, 317, 299, 1.08, -10.6, 1235, 8200, fall=155)
    a(665084, 2224, 434, 136, 1.19, -15, 1449, 8320, snap=18)
    s.tap(0, 187, 65, -14, 235, 4900, 0.941)


def pull(s):
    # Low pressure arrives first. Overlapping reversed metal and wind
    # feed a long intake through a spinning motor, with no second blast.
    a = s.add
    a(406197, 320, 0, 223, 0.81, 0.5, 69, 1300, fall=117)
    a(401609, 37, 0, 185, 0.66, -0.3, 260, 7200, fall=71)
    a(817032, 11361, 3, 199, 0.49, -2.45, 356, 3100, snap=15, fall=86)
    a(594043, 405, 23, 871, 0.57, -6.3, 197, 2864, rise=28, fade=259)
    a(815100, 51410, 24, 1157, 1.45, -5.56, 55, 861, rise=80, fall=840, fade=226)
    a(240594, 0, 33, 681, 0.36, -6.74, 223, 1806, flip=True, rise=150, fade=54)
    a(406197, 305, 79, 591, 0.67, -6.7, 78, 1330, flip=True, rise=209, fade=107)
    a(852934, 144, 254, 815, 0.43, -7.83, 134, 1500, flip=True, rise=83, fade=153)
    a(154841, 1357, 412, 639, 0.33, -12.9, 261, 4090, flip=True, rise=106, fade=161)
    a(401609, 29, 652, 515, 0.46, -11.8, 83, 2971, flip=True, rise=156, fade=87)
    a(594042, 1500, 264, 812, 0.64, -8.3, 80, 384, rise=83, fade=256, flip=True)
    a(414515, 298, 2, 294, 0.95, -3.2, 60, 410, snap=13, fall=87)
    s.tap(0, 174, 104, -17, 190, 3700, 0.79)


def collapse(s):
    # Intake snaps closed before the secondary impact, timed to the
    # contraction of the ring. Debris is sucked back into the transient.
    a = s.add
    a(265247, 226, 0, 74, 0.51, -3.4, 495, 7900, snap=19)
    a(855248, 0, 0, 99, 0.72, -1.2, 156, 5292, rise=0.4, flip=True)
    a(401609, 65, 1, 114, 0.44, 0.24, 69, 4794, flip=True, fade=7, rise=13)
    a(276939, 1871, 2, 116, 0.59, -6.7, 729, 7490, flip=True, rise=21, fade=10)
    a(93781, 2485, 112, 295, 0.63, -1.7, 80, 5100, snap=13, fall=176)
    a(140711, 303, 114, 623, 0.82, 1.46, 46, 1944, snap=43, fall=237, fade=139)
    a(406197, 325, 114, 532, 0.47, -0.9, 65, 2392, fall=129, fade=77)
    a(706979, 5042, 116, 197, 0.71, -0.5, 147, 4823, snap=18, fall=98)
    a(530216, 8328, 121, 426, 0.23, -5.5, 362, 3765, snap=20, fall=125)
    a(449013, 2441, 140, 412, 0.37, -7.8, 354, 4420, rise=16, fall=141)
    a(414515, 298, 116, 437, 1.14, -1.1, 53, 356, snap=13, fall=141)
    s.tap(106, 235, 226, -12.4, 112, 2780, 0.64)
    s.tap(118, 331, 356, -16, 97, 1900, 0.73)


def refund(s):
    # Hard cranial slap. A bolt snaps back, pauses, and chambers a round.
    a = s.add
    a(515621, 0, 0, 163, 0.73, -1.13, 421, 8100, fall=61)
    a(74488, 6857, 0, 193, 0.64, 0.66, 108, 2652, snap=35, fall=82)
    a(545523, 8562, 1, 167, 0.88, 0.54, 72, 720, snap=18, fall=103)
    a(546089, 74806, 8, 158, 0.82, -2.62, 107, 3400, snap=49, fall=108)
    a(218319, 635, 33, 167, 0.66, -1.3, 353, 7138, snap=26, fall=116)
    a(431830, 2829, 79, 183, 0.69, -3.28, 248, 6110, snap=21)
    a(386208, 4540, 105, 82, 0.51, -4.52, 635, 7201, snap=23)
    a(579884, 3328, 129, 186, 0.48, -5.77, 575, 6920, snap=22)
    a(171322, 7064, 192, 252, 0.69, -7.96, 910, 9150, snap=32, fade=107)
    a(777923, 0, 204, 284, 0.54, -10.77, 1047, 8001, fade=86, fall=187)
    s.tap(23, 128, 162, -15.8, 653, 3994, 0.81)


def fury(s):
    # The rush folds into the listener. Two different pad impacts under
    # fabric and reversed spray give the double beat a physical texture.
    a = s.add
    a(545523, 7803, 0, 219, 0.64, 0.49, 52, 967, snap=28, fall=123)
    a(546089, 68942, 1, 284, 0.76, -1.72, 99, 4826, snap=35, fall=102)
    a(401609, 42, 3, 263, 0.58, -6.2, 89, 4295, flip=True, rise=79, fade=47)
    a(50623, 1722, 25, 259, 0.74, -6.05, 200, 4782, flip=True, rise=67, fade=32)
    a(815100, 51506, 109, 544, 1.69, -7, 107, 1299, rise=158, fade=179)
    a(545523, 11612, 202, 222, 0.69, -0.74, 64, 782, snap=31, fall=105)
    a(74488, 3650, 212, 219, 0.82, -4.37, 267, 3720, snap=31, fall=141)
    a(810250, 9, 261, 383, 0.42, -10.74, 338, 5700, flip=True, rise=137, fade=61)
    a(753138, 164, 303, 413, 0.78, -10.31, 257, 4156, rise=82, fade=129)
    a(545523, 8556, 0, 177, 0.61, -2, 55, 335, snap=27, fall=60)
    a(545523, 7802, 204, 212, 0.62, -2.4, 55, 315, snap=22, fall=68)


def pact(s):
    # A wet puncture, a clipped metal edge, then a second hook on the return.
    a = s.add
    a(817032, 11358, 0, 144, 0.65, -0.49, 157, 5940, snap=20)
    a(515621, 0, 0, 284, 0.54, -1.64, 313, 8290, fall=134)
    a(482267, 1764, 2, 168, 1.03, 0.46, 59, 674, snap=26, fall=83)
    a(74488, 11114, 6, 208, 0.89, -0.95, 145, 1811, snap=29, fall=109)
    a(434338, 16674, 7, 218, 0.33, -4.55, 890, 6030, snap=42, fall=113)
    a(244258, 525, 36, 247, 0.74, -5.08, 543, 7180, rise=32, fall=156)
    a(855248, 0, 112, 148, 0.71, -6.8, 217, 6404)
    a(546089, 58120, 143, 303, 0.89, -4.24, 106, 3176, snap=44, fall=116)
    a(519413, 31740, 159, 324, 0.38, -10.44, 570, 8410, snap=54, fall=127, fade=103)
    s.tap(0, 83, 198, -17, 220, 3760, 0.84)


def fire(s):
    # Fuel valve, ignition and the turbulent roar of a pressurized flame.
    a = s.add
    a(579884, 3332, 0, 97, 0.56, -4.5, 515, 8600, snap=21)
    a(186374, 1360, 1, 523, 1.16, 1.32, 53, 1200, snap=22, fall=218)
    a(637533, 46, 0, 678, 1.13, 0.48, 81, 4688, fall=418)
    a(154841, 1468, 6.7, 293, 0.61, -6.15, 975, 9372, fall=147)
    a(401609, 46, 18, 436, 0.89, -2.6, 188, 4900, rise=8, fall=184)
    a(382709, 14512, 41, 583, 0.43, -11.94, 875, 8343, rise=19, fade=131)
    a(637533, 242, 116, 618, 0.73, -3.49, 114, 2751, rise=46, fade=190)
    a(186374, 1472, 270, 481, 0.89, -5.31, 80, 1359, rise=36, fade=131)
    a(396240, 1656, 356, 112, 0.53, -10.1, 520, 7310, snap=14)
    a(382709, 15142, 493, 215, 0.77, -10.3, 732, 7849, snap=17, fall=98)


def gas(s):
    # Puncture an air pocket, followed by three differently sized gas bubbles.
    # Leave the soft bubbling audible even when the impact is masked.
    a = s.add
    a(181611, 578, 0, 191, 0.46, -1, 165, 7299, snap=47, fall=106)
    a(458423, 1751, 0, 189, 0.25, 0.31, 129, 2471, snap=22, fall=114)
    a(500912, 1, 1, 313, 0.79, 0.87, 62, 1600, fall=119)
    a(672392, 2077, 17, 584, 0.71, -2.05, 76, 3616, fall=335)
    a(154841, 1460, 33, 316, 0.48, -6.12, 344, 6171, rise=16, fade=82)
    a(672392, 3714, 126, 277, 1.16, -5.3, 164, 4949, rise=8, fall=221)
    a(50623, 12375, 219, 293, 0.49, -6.14, 197, 2911, rise=49, fall=189)
    a(672392, 4034, 368, 478, 0.61, -6.2, 71, 3897, rise=12, fade=186)
    a(458423, 1756, 507, 175, 0.45, -11.4, 280, 4221, fall=108)
    a(181611, 3290, 411, 472, 0.77, -12.8, 487, 7400, rise=34, fade=174)
    s.tap(0, 109, 95, -16, 142, 2303, 0.87)


def flashover(s):
    # The fuel-air secondary is a close double concussion with a hot tail.
    a = s.add
    a(455770, 6582, 0, 212, 0.87, 0.55, 53, 7265, snap=30)
    a(637533, 104, 0, 419, 0.87, 0.46, 69, 3441, fall=198)
    a(186374, 1370, 1, 575, 0.84, 0.55, 48, 935, snap=23, fall=213)
    a(118068, 5480, 5, 132, 0.49, -2.94, 473, 8912, snap=31, fall=58)
    a(401609, 53, 18, 365, 0.67, -3.04, 92, 5803, fall=261)
    a(126565, 2057, 74, 417, 1.02, -1.34, 56, 5450, snap=30, fall=163)
    a(637533, 141, 107, 719, 1.04, -4.8, 99, 3580, rise=18, fall=366, fade=144)
    a(382709, 15127, 132, 753, 0.27, -7.1, 394, 6888, rise=9, fall=352, fade=144)
    a(186374, 1422, 214, 613, 0.65, -5.93, 89, 1944, rise=16, fall=279, fade=142)
    s.tap(0, 146, 129, -12.8, 86, 3280, 0.74)


def holy(s):
    # Broad, soft low end under an air pop. The bright afterimage is the
    # partial decay of real struck steel, raised slowly behind the flash.
    a = s.add
    a(401609, 49, 0, 271, 1.08, 0.15, 69, 4317, fall=107)
    a(126565, 4160, 1, 313, 1.17, 1.0, 51, 2021, snap=24, fall=139)
    a(118068, 13597, 0, 248, 0.63, -6.7, 480, 8074, snap=32, fall=79)
    a(276939, 1868, 9, 263, 1.29, -6.23, 625, 9040, snap=12, fall=128)
    a(530216, 8351, 18, 796, 0.41, -8.91, 409, 4489, rise=19, fall=238, fade=139)
    a(383631, 34, 31, 798, 0.52, -8.7, 821, 5501, rise=26, fall=294, fade=186)
    a(154841, 1420, 67, 512, 0.26, -10.08, 728, 7130, flip=True, rise=49, fade=158)
    a(154841, 5390, 102, 541, 0.41, -12.73, 533, 4822, rise=26, fall=235, fade=109)
    a(406197, 322, 2, 324, 0.68, -1.6, 65, 620, fall=106)
    s.tap(0, 149, 95, -12, 247, 4570, 0.91)
    s.tap(106, 373, 307, -15.9, 586, 4064, 0.74)


def midas(s):
    # The payout strikes the tray in clusters. Unequal gaps between
    # contacts keep the last three coins distinct in a burst of gunfire.
    a = s.add
    a(431830, 2827, 0, 132, 0.67, -1.02, 241, 3827, snap=23)
    a(818514, 821, 0, 119, 1.04, -1.76, 221, 3904, snap=13, fall=65)
    a(545523, 1208, 1.8, 141, 1.33, 0.98, 91, 894, snap=23, fall=69)
    a(171322, 952, 2, 285, 0.44, -1.07, 571, 6507, snap=14, fall=146)
    a(383631, 23, 6, 369, 0.66, -5.9, 1328, 6947, snap=14, fall=201)
    a(777923, 0, 48, 276, 0.61, -5.03, 698, 6407, fall=147)
    a(171322, 4227, 135, 238, 0.72, -4.26, 895, 7793, snap=26)
    a(818514, 1084, 145, 124, 1.26, -6.38, 266, 3529, snap=22, fall=79)
    a(777923, 0, 213, 337, 0.58, -6.41, 654, 8215, fall=208)
    a(171322, 7067, 326, 243, 0.54, -6.84, 910, 8306, snap=20)
    a(431830, 2835, 329, 203, 1.09, -11.47, 548, 4710, snap=13)
    a(171322, 952, 443, 277, 0.71, -12.92, 843, 7329, snap=18, fade=96)
    s.tap(0, 141, 94, -16.2, 578, 3700, 0.87)


def nano(s):
    # A soft cartridge click, a short breath of compressed air, then a
    # gentle rising confirmation through the resonance of the metal sleeve.
    a = s.add
    a(458423, 1752, 0, 181, 0.76, -4.67, 117, 3165, snap=21, fall=95)
    a(465495, 20228, 0, 208, 1.11, 0.37, 87, 875, snap=35, fall=85)
    a(579884, 1511, 3, 138, 0.71, -5.84, 458, 5012, snap=14)
    a(810250, 7, 7, 189, 0.79, -7.27, 479, 5460, rise=3, fall=113, fade=76)
    a(856233, 88881, 28, 167, 0.96, -9.73, 243, 2273, snap=25, fall=83)
    a(383631, 211, 52, 481, 0.26, -17.24, 487, 2173, rise=42, fade=196)
    a(154841, 5446, 37, 362, 0.66, -10.7, 288, 4931, rise=42, fade=173)
    a(383631, 43, 44, 344, 0.37, -10.7, 459, 1320, rise=18, fall=152)
    s.tap(17, 193, 131, -17.41, 282, 3957, 0.96)


def mark(s):
    # Rangefinder shutter closes twice, with a short locked carrier.
    a = s.add
    a(520684, 805, 0, 148, 0.72, -0.63, 274, 7813, snap=22, fall=104)
    a(594043, 466, 0, 153, 0.89, -1.51, 121, 2167, snap=22, fall=91)
    a(386208, 4536, 2, 114, 0.64, -5.93, 560, 6090, snap=24)
    a(406197, 329, 3, 115, 1.79, -0.49, 90, 730, fall=65)
    a(579884, 3330, 94, 185, 0.88, -1.64, 481, 8400, snap=21, fall=128)
    a(431830, 8939, 107, 215, 0.94, -4.45, 310, 4164, snap=33, fall=103)
    a(457029, 6682, 6, 53, 0.58, -8, 820, 4960, rise=2, fall=36)
    a(457029, 25604, 101, 122, 0.66, -7, 860, 4510, rise=1.5, fall=63)
    a(457029, 27610, 239, 86, 0.65, -7.3, 914, 4780, rise=1.5, fall=55)
    s.tap(92, 202, 205, -15.1, 250, 4109, 0.99)


def shock(s):
    # Fast displacement and a low pressure trough. No pitched explosion or
    # persistent debris. The return is a short reflection in the same room.
    a = s.add
    a(817032, 11361, 0, 239, 0.33, -0.26, 172, 4900, snap=21, fall=132)
    a(401609, 54, 0, 307, 0.54, 0.47, 65, 3327, fall=148)
    a(545523, 7805, 1, 244, 0.59, -0.14, 62, 702, snap=21, fall=127)
    a(140711, 318, 3, 560, 1.18, 0.62, 48, 691, snap=31, fall=157, fade=163)
    a(240594, 145, 13, 514, 0.62, -3.88, 98, 2859, rise=12, fall=204, fade=118)
    a(154841, 1457, 27, 493, 0.34, -6.9, 731, 6116, rise=13, fall=197, fade=87)
    a(406197, 338, 65, 383, 0.74, -6.2, 101, 1550, rise=14, fall=142)
    a(815100, 51349, 106, 612, 1.47, -10.23, 81, 923, rise=54, fade=197)
    a(414515, 298, 1, 407, 1.26, -0.7, 63, 496, snap=13, fall=133)
    s.tap(0, 134, 81, -12.4, 127, 3609, 0.64)
    s.tap(21, 208, 211, -19.3, 173, 1551, 0.72)


def bounce(s):
    # A hard edge followed by a real ricochet peeling away from it. A
    # darker second ping fixes the direction reversal on the far target.
    a = s.add
    a(523403, 158, 0, 417, 1.07, -1.5, 173, 7721, snap=20, fall=183)
    a(351312, 4928, 0, 251, 0.61, -2.55, 492, 8810, snap=19, fall=111)
    a(342888, 16930, 2, 154, 0.95, 0.31, 76, 2010, snap=21, fall=89)
    a(855248, 0, 19, 123, 0.63, -2.81, 323, 6702, fall=106)
    a(530216, 8340, 54, 281, 0.76, -5.92, 784, 6935, fall=99)
    a(777923, 0, 57, 216, 0.81, -8.14, 1458, 8713)
    a(523403, 325, 69, 410, 0.84, -4.2, 691, 8210, rise=13, fade=103)
    a(351312, 8701, 141, 254, 0.47, -7.8, 482, 7510, snap=25, fall=136)
    a(523403, 196, 18, 247, 0.91, -9.5, 770, 5340, rise=4, fall=71)
    s.tap(54, 188, 247, -16.44, 634, 3508, 0.85)


def pierce(s):
    # A fast passing projectile tears through two successive plates.
    a = s.add
    a(855248, 0, 0, 127, 0.69, -0.05, 357, 7826, fall=81)
    a(118068, 5479, 0, 164, 0.64, -2.73, 715, 8753, snap=29, fall=72)
    a(706979, 989, 1, 192, 1.14, 0.22, 78, 2059, snap=22, fall=69)
    a(259758, 63, 2, 147, 1.32, 1.11, 52, 581, snap=22, fall=61)
    a(93781, 2486, 7, 216, 0.98, -1.28, 371, 5000, snap=16, fall=75)
    a(545523, 8556, 3, 172, 0.72, -1.1, 74, 456, snap=27, fall=59)
    a(855248, 1, 41, 114, 0.68, -3.39, 159, 7350)
    a(218319, 4922, 53, 177, 0.58, -4.35, 365, 7280, snap=23)
    a(530216, 16681, 60, 328, 0.43, -7.23, 641, 6996, snap=34, fall=116)
    a(351312, 12520, 109, 225, 0.54, -9.67, 981, 6910, snap=29, fall=93)
    a(855248, 0, 141, 195, 0.44, -6.26, 371, 7150)
    a(530216, 8332, 151, 281, 0.51, -8.69, 284, 5322, snap=14, fall=136)
    a(519413, 28628, 68, 257, 0.53, -10.8, 487, 2301, rise=4, fall=103)
    s.tap(0, 106, 81, -13.1, 156, 3612, 0.8)


def split(s):
    # One brittle fracture and a cluster of five chips. Stagger their
    # metal transients within 63 ms instead of repeating one sampled hit.
    a = s.add
    a(554148, 3999, 0, 398, 0.83, 0.65, 73, 4041, snap=31, fall=151)
    a(406220, 0, 1, 176, 0.97, -0.87, 169, 4387, fall=77)
    a(93781, 2484, 2, 174, 1.13, -0.68, 87, 3900, snap=26, fall=92)
    a(351312, 4931, 5, 189, 0.37, -3.7, 721, 8262, snap=17, fall=98)
    a(171322, 4238, 17, 169, 0.49, -6.32, 737, 7279, snap=22)
    a(777923, 0, 34, 267, 0.54, -6.42, 993, 7118, fall=129)
    a(431830, 7936, 46, 183, 0.53, -4.24, 383, 7740, snap=24)
    a(530216, 8326, 68, 244, 0.77, -5.13, 360, 6955, snap=20, fall=91)
    a(554148, 8410, 83, 433, 1.1, -6.76, 422, 7720, rise=8, fall=208, fade=139)
    a(276939, 1880, 106, 229, 1.23, -11.02, 1218, 8897, rise=14, fall=107)
    s.tap(8, 145, 148, -13.8, 330, 4610, 0.93)


def reaper(s):
    # Two cuts, the backhand is lower and heavier. A wet rupture and the
    # spine of the blade continue after the two edges have crossed.
    a = s.add
    a(519413, 31751, 0, 382, 0.52, -2.09, 421, 7062, snap=31, fall=138, fade=81)
    a(855248, 0, 0, 133, 0.54, -1.43, 261, 7690)
    a(74488, 6858, 3, 227, 0.69, 0.05, 76, 1346, snap=29, fall=89)
    a(244258, 521, 9, 389, 0.44, -5.18, 474, 6440, rise=16, fall=162)
    a(817032, 11360, 47, 195, 0.44, -1.16, 311, 4046, snap=22, fall=81)
    a(434338, 33032, 51, 217, 0.46, -6.07, 437, 7102, snap=33, fall=117)
    a(482267, 1771, 52, 247, 0.79, 1.8, 54, 678, snap=19, fall=151)
    a(406197, 323, 46, 253, 0.73, -2.1, 86, 492, fall=72)
    a(515621, 1, 59, 314, 0.73, -2.41, 476, 6184, fall=127)
    a(519413, 28628, 52, 544, 0.46, -4.37, 381, 6115, rise=9, fall=215, fade=143)
    a(546089, 61144, 108, 328, 0.81, -6.09, 105, 4906, snap=74, fall=158)
    s.tap(36, 197, 154, -13.03, 241, 3160, 0.84)
    s.tap(142, 362, 287, -16.14, 373, 4797, 0.77)


def final_act(s):
    # Extra weight under the player's weapon. Keep the bolt and breech
    # audible, but use the bass of a salute, not a second sharp rifle crack.
    a = s.add
    a(93781, 2486, 0, 243, 0.73, -0.45, 123, 5425, snap=22, fall=136)
    a(450852, 218, 0, 307, 0.91, -0.47, 248, 7081, snap=18, fall=121)
    a(553240, 87412, 1, 506, 1.16, 1.21, 51, 1813, snap=32, fall=154, fade=139)
    a(455770, 4457, 3, 236, 0.97, -0.96, 141, 6355, snap=34, fall=118)
    a(406197, 325, 17, 287, 0.73, -3.97, 87, 1783, fall=106)
    a(554148, 20, 49, 235, 1.35, -3.95, 289, 5299, fall=126)
    a(218319, 11521, 85, 221, 0.64, -6.96, 725, 7905, snap=26)
    a(259758, 6940, 88, 389, 0.59, -8.81, 124, 2599, snap=32, fall=91)
    a(171322, 4241, 191, 352, 0.64, -13.2, 893, 7910, snap=24, fall=125)
    a(406197, 316, 97, 358, 0.69, -1.84, 54, 780, rise=6, fall=169, fade=116)
    a(218319, 4915, 171, 312, 0.43, -6.35, 493, 5560, snap=22, fall=152)
    a(414515, 299, 1, 402, 1.03, -0.3, 62, 448, snap=13, fall=171)
    s.tap(18, 169, 179, -9.7, 78, 1291, 0.68)
    s.tap(0, 162, 116, -11.7, 145, 4385, 0.79)
    s.tap(44, 211, 238, -16.26, 116, 1815, 0.88)


def overclock(s):
    # Fast motor contact, three powered ratchet stops, electrical spatter.
    # This is an additive sound, never the player's actual trigger cadence.
    a = s.add
    a(386208, 4539, 0, 111, 0.54, -2.36, 321, 6101, snap=21)
    a(594043, 466, 0, 244, 0.88, -0.13, 135, 2693, snap=13, fall=143)
    a(93781, 2488, 1, 147, 1.34, 0.15, 77, 1637, snap=12, fall=69)
    a(852934, 18, 7, 323, 1.72, -4.61, 152, 2611, rise=7, fall=179)
    a(594042, 1500, 4, 393, 1.76, -7.33, 121, 2964, rise=13, fade=108)
    a(89099, 574, 22, 351, 0.79, -7.19, 613, 4918, rise=32, fade=98)
    a(396240, 770, 11, 113, 0.45, -4.38, 648, 8220, snap=21)
    a(696760, 2207, 36, 302, 1.49, -4.82, 231, 5970, rise=7, fall=147)
    a(265247, 1488, 86, 108, 0.52, -4.81, 485, 7476, snap=31)
    a(218319, 634, 108, 135, 0.84, -3.02, 381, 7004, snap=27)
    a(406197, 341, 173, 173, 1.29, -4.37, 92, 873, fall=79)
    a(386208, 4782, 169, 112, 0.65, -5.06, 277, 7615, snap=12)
    a(403253, 2078, 229, 212, 0.53, -3.75, 531, 8397, snap=22, fall=117)
    s.tap(56, 192, 241, -17.4, 240, 3360, 0.89)


def beam(s):
    # Discharge a high-voltage gap into the report of a cannon. A rapidly
    # falling plasma whine feeds the lower, unfocused plasma tail.
    a = s.add
    a(403253, 5488, 0, 208, 0.56, -1.56, 429, 8587, snap=27, fall=118)
    a(855248, 0, 0, 169, 0.47, -0.07, 346, 7036)
    a(553240, 76058, 1, 437, 1.31, 1.29, 53, 1481, snap=29, fall=211)
    a(406197, 332, 3, 297, 0.68, -0.68, 113, 2576, fall=165)
    a(449013, 2506, 4, 447, 0.36, -3.32, 363, 7761, rise=5, fall=236)
    a(594043, 429, 7, 637, 1.38, -4.96, 217, 3085, rise=44, fall=223, fade=115)
    a(523403, 191, 43, 420, 0.68, -4.39, 230, 5618, rise=7, fall=189)
    a(154841, 1449, 73, 494, 0.36, -6.51, 694, 6678, rise=17, fall=194)
    a(530216, 16696, 94, 672, 0.38, -7.92, 215, 3927, rise=19, fall=239, fade=146)
    a(449013, 14, 278, 548, 0.41, -10.38, 379, 5313, rise=63, fade=189)
    a(523403, 178, 1, 317, 0.88, -3.9, 367, 4107, rise=2, fall=106)
    a(414515, 298, 3, 514, 1.41, -1.6, 70, 470, snap=13, fall=159)
    s.tap(3, 189, 104, -12.19, 261, 4389, 0.71)
    s.tap(42, 357, 324, -16.87, 211, 2997, 0.74)


def roulette(s):
    # Pawl releases and the second hit lands as the gold rim breaks.
    # End on a real bell and scattered coin drops. No musical stinger.
    a = s.add
    a(696760, 2208, 0, 297, 0.89, -2.5, 251, 6233, snap=18, fall=213)
    a(386208, 4543, 0, 155, 0.48, -3.34, 315, 8159, snap=13)
    a(482267, 1771, 1, 208, 0.88, 0.65, 69, 735, snap=22, fall=106)
    a(93781, 2484, 3, 213, 0.59, 0.14, 143, 3805, snap=24, fall=148)
    a(777923, 0, 9, 304, 1.12, -7.67, 1221, 8248, fall=198)
    a(126565, 918, 48, 413, 0.91, 0.5, 64, 3561, snap=25, fall=217)
    a(383631, 17, 83, 827, 0.59, -3.73, 677, 5301, snap=23, fall=418, fade=181)
    a(530216, 8330, 88, 705, 0.54, -6.74, 466, 4703, snap=13, fall=391, fade=226)
    a(818514, 823, 142, 623, 1.13, -6.63, 417, 6156, snap=17, fall=314)
    a(276939, 1865, 166, 431, 0.87, -8.41, 945, 9216, snap=17, fall=188)
    a(777923, 1, 367, 413, 0.69, -8.21, 473, 6719, fall=183, fade=146)
    a(171322, 4242, 295, 570, 0.7, -10.92, 971, 8110, snap=22, fall=184, fade=183)
    s.tap(79, 242, 231, -14.9, 679, 4012, 0.89)


def fuse(s):
    # Physical switch contacts and a recorded device buzzer. The pitch ramp
    # and faster spacing come from the real fuse, including early deaths.
    a = s.add
    a(520684, 807, 0, 43, 0.84, -4.5, 462, 6580, snap=13, fall=27, fade=12)
    a(386208, 4544, 0, 39, 1.06, -5.6, 334, 7190, snap=15, fall=18, fade=10)
    a(594043, 466, 1, 51, 1.17, -2.1, 153, 1675, snap=16, fall=29)
    a(457029, 6682, 2, 54, 0.72, -3.5, 760, 5260, rise=1.8, fade=15, fall=68)
    a(431830, 8939, 24, 31, 1.35, -8.7, 510, 7160, snap=33, fall=21, fade=9)


def detonate(s):
    # Keep the near crack separate from the body of the detonation. Floor
    # return and debris decay before the next fuse reaches its final stage.
    a = s.add
    a(462363, 385, 0, 318, 1.09, -0.5, 165, 8230, snap=18, fall=170)
    a(455770, 6577, 0, 207, 0.93, -1, 290, 7050, snap=31, fall=126)
    a(546089, 74818, 1, 201, 0.74, -1.8, 191, 5370, snap=41, fall=108)
    a(414515, 298, 2, 642, 1.16, 0.68, 52, 584, snap=13, fall=220, fade=128)
    a(592000, 0, 7, 769, 1.28, 0.72, 65, 2720, rise=4, fall=251, fade=142)
    a(140711, 305, 18, 350, 1.19, -2.5, 259, 5670, snap=49, fall=217)
    a(74488, 18991, 21, 265, 0.71, -3.8, 284, 2840, snap=39, fall=178)
    a(554148, 7992, 62, 607, 0.72, -3.95, 188, 4840, snap=18, fall=308, fade=180)
    a(276939, 1871, 114, 371, 0.6, -8.8, 925, 6150, fall=224)
    a(267551, 2181, 131, 768, 0.84, -7.15, 68, 1154, rise=21, fall=310, fade=197)
    a(554148, 8320, 237, 595, 1.04, -8.6, 456, 5140, rise=23, fall=309, fade=146)
    s.tap(1, 169, 87, -10.7, 93, 4420, 0.83)
    s.tap(84, 321, 213, -15.6, 144, 1820, 0.88)


BANK = {
    1: ("电弧连锁", 559, -2.56, 0.21, 0.06, 201, arc),
    2: ("极寒碎冰", 792, -2.82, 0.25, 0.076, 196, frost),
    3: ("腐蚀命中", 242, -1.1, 0.11, 0.2, 190, acid),
    4: ("高爆破片", 994, -1.45, 0.21, 0.15, 220, blast),
    5: ("奇点牵引", 1216, -3.7, 0.32, 0.14, 185, pull),
    6: ("斩首回弹", 517, -3.9, 0.18, 0.07, 178, refund),
    7: ("嗜血狂怒", 731, -3.45, 0.20, 0.15, 170, fury),
    8: ("鲜血契约", 528, -3.52, 0.14, 0.18, 178, pact),
    9: ("龙息点燃", 769, -3.9, 0.17, 0.19, 184, fire),
    10: ("瘟疫毒雾", 894, -3.9, 0.25, 0.065, 175, gas),
    11: ("圣光闪爆", 899, -3.3, 0.29, 0.05, 182, holy),
    12: ("赏金入账", 763, -4.95, 0.16, 0.046, 164, midas),
    13: ("纳米治疗", 607, -4.1, 0.27, 0.07, 163, nano),
    14: ("猎手锁定", 444, -4.25, 0.13, 0.033, 170, mark),
    15: ("震荡冲击", 745, -2.41, 0.32, 0.18, 210, shock),
    16: ("跳弹折射", 531, -3.84, 0.13, 0.05, 173, bounce),
    17: ("穿甲贯通", 441, -2.97, 0.24, 0.14, 184, pierce),
    18: ("分裂破片", 532, -3.23, 0.21, 0.05, 183, split),
    19: ("处决收割", 664, -3.05, 0.32, 0.047, 187, reaper),
    20: ("终幕重击", 634, -2.52, 0.26, 0.12, 200, final_act),
    21: ("超频过载", 514, -3.71, 0.20, 0.12, 176, overclock),
    22: ("蓄能光束", 922, -2.35, 0.21, 0.12, 207, beam),
    23: ("轮盘核爆", 997, -3.35, 0.25, 0.04, 198, roulette),
    24: ("活体引信", 79, -3.6, 0.10, 0.06, 149, fuse),
    25: ("活体引爆", 928, -1.1, 0.18, 0.19, 217, detonate),
    26: ("奇点坍缩", 784, -2.48, 0.27, 0.082, 212, collapse),
    27: ("龙息爆燃", 901, -2.58, 0.19, 0.17, 210, flashover),
    28: ("电弧落雷", 999, -2.6, 0.24, 0.18, 219, thunder),
    29: ("腐蚀满层酸爆", 806, -1.35, 0.15, 0.16, 218, rupture),
    30: ("死亡射线弹主束", 274, -2.25, 0.14, 0.14, 192, laser),
}


def make(ident):
    name, ms, drive, bass, edge, volume, render = BANK[ident]
    track = Track(ident, ms)
    render(track)
    pcm = master(track, drive, bass, edge, release=25 if ident == 24 else 48)
    blob = encode(pcm)
    info = analyse(pcm)
    row = dict(
        id=ident,
        name=name,
        file=f"sound/goldcraft/ench/e{ident:02}.wav",
        sha256=hashlib.sha256(blob).hexdigest(),
        bytes=len(blob),
        ms=ms,
        frames=len(pcm),
        layers=track.events,
        volume=volume,
        sources=sorted(track.materials),
        **info,
    )
    if not (
        0 < ms <= (1250 if ident == 5 else 1000)
        and info["peak_dbtp"] <= -3
        and 0 < volume < 229
        and info["onset_ms"] < 8.0
        and info["decay_db"] < -32
        and track.events >= 4
    ):
        raise ValueError(f"Mastering check failed: {row}")
    return row, blob


def main():
    global FOLEY, FFMPEG
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--output", type=Path, required=True)
    ap.add_argument("--foley", type=Path, action="append", required=True, help="CC0 source folder, repeat for additions")
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--demo", action="store_true")
    args = ap.parse_args()
    root = args.output.absolute()
    FOLEY = tuple(p.absolute() for p in args.foley)
    FFMPEG = args.ffmpeg
    if root.resolve() != root or any(p.resolve() != p or not p.is_dir() or root == p for p in FOLEY):
        ap.error("Use separate physical directories")
    ids = DEMO if args.demo else range(1, len(BANK) + 1)
    rows = []
    for ident in ids:
        row, blob = make(ident)
        write_file(root, row["file"], blob)
        rows.append(row)
        print(
            ident,
            row["name"],
            row["ms"],
            row["peak_dbtp"],
            row["k400_db"],
            row["k100_db"],
            row["k20_db"],
            row["onset_ms"],
            row["decay_db"],
            row["power_percent"],
            flush=True,
        )
    if args.demo:
        track = Track(90, 545)
        rifle(track)
        write_file(root, "rifle.wav", encode(master(track, -3.1, 0.16, 0.09)))
    if not args.demo and set(INPUTS) != set(CREDITS):
        raise ValueError("CC0 source list does not match the render")
    info = dict(
        sample_rate=OUT,
        bits=16,
        channels=1,
        encoding="PCM signed little-endian",
        python=sys.version.split()[0],
        numpy=np.__version__,
        scipy=scipy.__version__,
        source_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        bytes=sum(item["bytes"] for item in rows),
        power_bands_hz=[0, 60, 200, 650, 2300, 5000, 11026],
        sources={
            k: dict(
                sha256=INPUTS[k],
                page=f"https://freesound.org/people/{CREDITS[k][0]}/sounds/{k}/",
                license="https://creativecommons.org/publicdomain/zero/1.0/",
            )
            for k in sorted(INPUTS)
        },
        items=rows,
    )
    write_file(
        root,
        "demo.json" if args.demo else "manifest.json",
        (json.dumps(info, ensure_ascii=False, indent=2) + "\n").encode("utf8"),
    )


if __name__ == "__main__":
    main()
