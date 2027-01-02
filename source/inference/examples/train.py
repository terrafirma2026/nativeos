"""Train a small single-scale face-window example and emit a NIM1 score map.
Offline only. Supply scikit-image's lfw_subset.npy (200 x 25 x 25).
"""
import argparse
import struct
from pathlib import Path

import numpy as np


def fit(x, y):
    # Fold patch mean subtraction into the weights. Background brightness
    # alone must not determine which windows win.
    x = (x - x.mean(1, keepdims=True)) / 64
    rng = np.random.default_rng(19)
    w = rng.normal(0, .18, (25, 16))
    v = rng.normal(0, .2, (16, 1))
    b = np.zeros((1, 16))
    d = np.zeros((1, 1))
    for _ in range(1600):
        h = np.maximum(0, x @ w + b)
        grad = (1 / (1 + np.exp(-(h @ v + d))) - y) / len(y)
        delta = (grad @ v.T) * (h > 0)
        w -= .15 * (x.T @ delta + .002 * w)
        v -= .15 * (h.T @ grad + .002 * v)
        b -= .15 * delta.sum(0)
        d -= .15 * grad.sum(0)
    w -= w.mean(0)
    # First activation unit = 1/16. Last unit = 1/16 logit.
    return (np.rint(w * 32).astype(int), np.rint(b * 2048).astype(int),
            np.rint(v * 32).astype(int), np.rint(d * 512).astype(int))


def layer(size, shift, zero, w, b):
    assert abs(w).max() <= 64
    return (struct.pack('<4BI8H', 1, shift, zero, 1, w.shape[1], size, size, 1, 1, 0, 0, 0, 0)
            + b.astype('<i4').tobytes() + w.T.astype('i1').tobytes())


def train(data, size, path):
    assert data.shape == (200, 25, 25) and 25 <= size <= 4096
    a = np.rint(data * 255).astype(int)
    x = (a.reshape(200, 5, 5, 5, 5).sum((2, 4)) + 12) // 25
    y = np.arange(200) < 100
    use = np.arange(200) % 5 != 0
    samples = np.concatenate([x[use], x[use, :, ::-1]])
    w, b, v, d = fit(samples.reshape(-1, 25), np.tile(y[use], 2)[:, None])
    h = np.clip(((x.reshape(-1, 25) - 128) @ w + b + 64) >> 7, 0, 255)
    score = np.clip(128 + ((h @ v + d + 16) >> 5), 0, 255).ravel()
    print("Held out (20 each) TP", sum(score[~use & y] >= 128),
          "FP", sum(score[~use & ~y] >= 128))
    path.write_bytes(struct.pack('<4sHBBIII', b'NIM1', 3, 128, 0, size, size, 1)
                     + struct.pack('<4BI8H', 4, 0, 0, 0, 0, 5, 5, 5, 5, 0, 0, 0, 0)
                     + layer(5, 7, 0, w, b) + layer(1, 5, 128, v, d))
    return w, b, v, d


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('dataset', type=Path)
    cli.add_argument('output', type=Path)
    cli.add_argument('--size', type=int, default=640)
    args = cli.parse_args()
    train(np.load(args.dataset), args.size, args.output)
