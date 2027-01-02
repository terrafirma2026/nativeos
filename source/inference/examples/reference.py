"""Check an uncapped or 60 Hz benchmark CSV against FFmpeg and a NumPy reference.
Use the same sender and encoder settings as benchmark.py. This reference
is specific to the 640 x 640 example from train.py.
"""
import argparse
import csv
from pathlib import Path

import av
import numpy as np
from benchmark import encode, encoder, source


def scores(frame, model):
    # Read the example's fixed NIM1 weights directly, independently of Native.
    b = np.frombuffer(model, '<i4', 16, 68)
    w = np.frombuffer(model, 'i1', 400, 132).reshape(16, 25)
    d = np.frombuffer(model, '<i4', 1, 556)
    v = np.frombuffer(model, 'i1', 16, 560)
    y = np.clip((298 * (frame[:640].astype(int) - 16) + 128) >> 8, 0, 255)
    x = (y.reshape(128, 5, 128, 5).sum((1, 3)) + 12) // 25
    z = np.lib.stride_tricks.sliding_window_view(x, (5, 5)).reshape(-1, 25)
    h = np.clip(((z - 128) @ w.T + b + 64) >> 7, 0, 255)
    return np.clip(128 + ((h @ v + d + 16) >> 5), 0, 255).astype('u1').reshape(124, 124)


def check(args):
    model = args.model.read_bytes()
    if len(model) != 576 or model[:4] != b'NIM1':
        raise ValueError('expected the example model')
    w, h = (1920, 1080) if args.full_hd else (640, 640)
    x0, y0, cw, ch = args.crop or (0, 0, w, h)
    if min(x0, y0) < 0 or min(cw, ch) <= 0 or x0 + cw > w or y0 + ch > h:
        raise ValueError('invalid crop')
    # Match nearest-centre sampling in the image stage using pixel centres.
    centres = 2 * np.arange(640) + 1
    xs = x0 + centres * cw // 1280
    ys = y0 + centres * ch // 1280
    enc = encoder(60, w, h)
    dec = av.CodecContext.create('h264', 'r')
    count, tail = divmod(args.file.stat().st_size, w*h*3//2)
    if not count or tail:
        raise ValueError('expected complete NV12 frames')
    read = source(args, enc)
    expected = []
    with args.csv.open(newline='') as src:
        for i, row in enumerate(csv.DictReader(src)):
            if int(row['sequence']) != i or not row['score']:
                raise ValueError(f'missing reply at {i}')
            if i < count:
                packet, *_ = encode(enc, read, i)
                image, = dec.decode(av.Packet(packet))
                nv = image.to_ndarray(format='nv12')
                grid = scores(nv[ys[:, None], xs], model)
                y, x = np.unravel_index(grid.argmax(), grid.shape)
                expected.append((x * 5, y * 5, 25, 25, grid[y, x]))
            actual = tuple(int(row[k]) for k in ('x', 'y', 'width', 'height', 'score'))
            if actual != expected[i % count]:
                raise ValueError(f'box or score mismatch at {i}')
    if not expected or (i + 1) % count:
        raise ValueError('use complete repetitions of the input for final frame comparison')
    for path, array in ((args.nv, nv), (args.grid, grid)):
        if path and path.read_bytes() != array.tobytes():
            raise ValueError(f'final frame mismatch in {path}')
    print(i + 1, 'matching replies across', len(expected), 'reference frames')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ('model', 'file', 'csv'):
        cli.add_argument(name, type=Path)
    cli.add_argument('--nv', type=Path)
    cli.add_argument('--grid', type=Path)
    cli.add_argument('--full-hd', action='store_true')
    cli.add_argument('--crop', type=int, nargs=4, metavar=('X', 'Y', 'W', 'H'))
    cli.set_defaults(desktop=False)
    check(cli.parse_args())
