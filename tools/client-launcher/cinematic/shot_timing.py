"""Map a looping eight-second shot to source drawing pairs for offline inbetweening."""
import argparse
import json
from pathlib import Path

import numpy as np
from scipy.interpolate import PchipInterpolator

FRAMES = 480


def local(root, relative):
    path = (root / relative).resolve(strict=True)
    if not path.is_relative_to(root):
        raise ValueError("All timing inputs must belong to the shot directory.")
    return path


def spacing(observed, anchors):
    """Correct uneven motion using measured feature travel in the previous pass.

    A row describes a triplet centered on the output frame. A fraction of 0.5
    means the features have travelled halfway between the two neighboring poses.
    Downweight motion measurements when few tracked points agree.
    """
    if observed is None:
        return np.zeros(FRAMES)
    values = np.asarray(observed, dtype=float)
    if values.shape != (FRAMES, 4) or not np.isfinite(values).all():
        raise ValueError("Expected 480 rows of fraction, count, interquartile range and displacement.")
    fraction, count, spread, _ = values.T
    if np.any(values < 0) or np.any(fraction > 1):
        raise ValueError("Out-of-range motion measurement.")
    offset = np.clip(2*(fraction-.5), -.20, .20)
    confidence = np.minimum(1, count/90.) * np.clip((.35-spread)/.21, .10, 1.)
    # Fit corrections on a ring. Regularization keeps unsupported poses close
    # to their original times. Never displace an approved key frame.
    identity = np.eye(FRAMES)
    lap = identity - .5*(np.roll(identity, 1, 0) + np.roll(identity, -1, 0))
    system = lap.T @ (confidence[:, None]*lap) + identity*.12
    system[anchors, anchors] += 160
    correction = -np.linalg.solve(system, lap.T @ (offset*confidence))
    correction = np.clip(correction, -.175, .175)*.91
    correction[anchors] = 0
    return correction


def schedule(root, spec):
    """Compile a source list and a strictly advancing fractional drawing number per frame."""
    offset = spec.get('offset', 0)
    segments = spec['segments']
    if (type(offset) is not int or spec['length'] != FRAMES or not segments or
            any(type(s['duration']) is not int or s['duration'] < 1 for s in segments) or
            sum(s['duration'] for s in segments) != FRAMES):
        raise ValueError('Expected one continuous 480-frame timing sheet.')
    pins = spec.get('anchors', [])
    if any(type(n) is not int or not 0 <= n < FRAMES for n in pins):
        raise ValueError('Invalid timing anchor.')
    # Segment starts are exact even if no additional keys have been pinned.
    starts = np.cumsum([0] + [s['duration'] for s in segments[:-1]])
    anchors = sorted(set(pins).union((starts-offset) % FRAMES))
    observed = json.loads(local(root, spec['observed']).read_bytes()) if 'observed' in spec else None
    corrections = np.roll(spacing(observed, anchors), offset)
    names, times = [], []
    for segment in segments:
        start, end = segment['range']
        if type(start) is not int or type(end) is not int or not 0 <= start <= end < 10000:
            raise ValueError('Invalid source interval.')
        folder = local(root, segment['path'])
        length, span = end-start+1, segment['duration']
        keys = np.array([[0, 0]] + segment.get('keys', []) + [[span, length]], dtype=float)
        if keys.ndim != 2 or keys.shape[1] != 2 or not (np.diff(keys, axis=0) > 0).all():
            raise ValueError('Time and drawing numbers must both increase.')
        # Exclude the endpoint. It is the first drawing of the next segment.
        at = np.arange(span) + corrections[len(times):len(times)+span]
        u = PchipInterpolator(*keys.T)(at)
        if segment.get('cadence', True):
            path = local(root, folder/'spacing.json')
            grid = np.asarray(json.loads(path.read_bytes())['grid'][start:end+2], dtype=float)
            if grid.shape != (length+1,) or not (np.diff(grid) > 0).all() or not np.isfinite(grid).all():
                raise ValueError('Expected one increasing timestamp per drawing plus the endpoint.')
            grid = (grid-grid[0])*length/(grid[-1]-grid[0])
            u = np.interp(u, grid, np.arange(length+1))
        if u[0] != 0 or not (np.diff(u) > 0).all() or not u[-1] < length:
            raise ValueError('Duplicate or reversed frame time.')
        times.extend((u+len(names)).tolist())
        for i in range(start, end+1):
            source = local(root, folder/f'{i:04d}.png')
            if not source.is_file():
                raise ValueError(f'Missing drawing {i}')
            names.append(source.relative_to(root).as_posix())
    return names, np.roll(times, -offset)


def compile_sheet(path):
    spec = json.loads(path.read_bytes())
    names, times = schedule(path.resolve().parent, spec)
    samples = []
    for n, t in enumerate(times):
        i = int(t)
        samples.append(dict(n=n, src=names[i], next=names[(i+1) % len(names)], t=float(t-i)))
    return dict(spec=spec, samples=samples)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('spec', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    sheet = compile_sheet(args.spec)
    with args.output.open('x', encoding='utf-8') as stream:
        json.dump(sheet, stream, indent=1)
