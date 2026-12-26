"""Offline checks for the eight-second film, support contacts and PCM loop."""
import json
from pathlib import Path
import struct
import sys
import wave

import cv2 as cv
import numpy as np


def verify(root):
    art = root / 'artwork'
    cues = json.loads((root / 'cues.json').read_bytes())
    poses = json.loads((root / 'poses.json').read_bytes())
    expected = []
    support = []
    for n, pose in enumerate(poses):
        legs = pose['legs']
        support.append(sum(l[6] == 0 for l in legs))
        for j, leg in enumerate(legs):
            if leg[4] < poses[n-1]['legs'][j][4]:
                expected.append([n, 'water', j])
        for side, phase in enumerate((.12, .59)):
            if (n/160+phase) % 1 < ((n-1)/160+phase) % 1:
                expected.append([n, 'boot', side])
    assert [cue[:3] for cue in cues] == expected
    assert [c[2] for c in cues if c[1] == 'water'] == [0, 2, 1, 3]*6
    assert min(support) >= 2 and min(support[170:255]) == 4
    assert not any(170 <= n < 255 and kind == 'water' for n, kind, *_ in cues)
    # A planted toe should move only by the camera displacement until lift.
    residual = []
    for a,b in zip(poses,poses[1:]):
        moves = [np.subtract(q[3], p[3]) for p,q in zip(a['legs'],b['legs'])
                 if p[6] == q[6] == 0 and q[4] >= p[4]]
        if len(moves) > 1:
            residual.append(float(np.ptp(moves, axis=0).max()))
    assert residual and max(residual) < .01
    with wave.open(str(art/'rain.wav')) as w:
        assert w.getparams()[:4] == (2, 2, 44100, 8*44100)
        s = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1,2).astype(float)
    assert np.max(abs(s)) < 32767 and np.max(abs(s[-1]-s[0])) < 2000
    for n,kind,side,*_ in cues:
        if kind == 'boot':
            window = s[n*735:n*735+4410]
            power = np.mean(window**2, axis=0)
            assert power[side] > power[1-side]*1.35
    with (art/'scene.frames').open('rb') as f:
        magic,w,h,fps,count=struct.unpack('<8s4i', f.read(24))
        assert magic == b'BSCENE01' and (w,h,fps,count)==(1440,810,60,480)
        lengths=struct.unpack('<480i', f.read(4*count))
        assert 0 < min(lengths) and max(lengths) <= 512*1024 and sum(lengths)<=64*1024*1024
        frames = []
        for size in lengths:
            im=cv.imdecode(np.frombuffer(f.read(size),np.uint8), cv.IMREAD_REDUCED_GRAYSCALE_4)
            assert im.shape==((h+3)//4,w//4)
            frames.append(im)
        assert not f.read()
    delta=np.array([cv.absdiff(frames[i-1],im).mean() for i,im in enumerate(frames)])
    assert delta.min()>0 and delta[0]<np.percentile(delta,99)*1.5
    print(json.dumps(dict(frames=count, supports=min(support), contactEvents=len(cues),
          maxPlantedDriftPixels=max(residual), maxAudioPeak=int(abs(s).max()),
          seamDifference=float(delta[0]), medianDifference=float(np.median(delta)),
          peakDifference=float(delta.max())),indent=2))


if __name__=='__main__':
    verify(Path(sys.argv[1]))
