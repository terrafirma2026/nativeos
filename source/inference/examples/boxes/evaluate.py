"""Evaluate this example's exported bytes on full images with one peak per frame."""
import struct
from pathlib import Path

import numpy as np
import torch
import torch.nn.functional as F


def layers(path):
    data = Path(path).read_bytes()
    magic, count, zero, flag, w, h, channels = struct.unpack_from('<4sHBBIII', data)
    assert (magic, zero, flag, w, h, channels) == (b'NIM1', 128, 1, 640, 640, 1)
    pos = 20
    for _ in range(count):
        op, shift, z, bias, n, k, kh, s, sy, *pad = struct.unpack_from('<4BI8H', data, pos)
        pos += 24
        assert k == kh and s == sy and not any(pad)
        if op == 4:
            yield k, s, None, None, None, None
            continue
        assert op == 1 and bias
        b = np.frombuffer(data, '<i4', n, pos).astype('f')
        pos += 4 * n
        a = np.frombuffer(data, 'i1', n * channels * k * k, pos)
        pos += a.size
        w = a.astype('f').reshape(n, k, k, channels)
        # Keep every intermediate integer exactly representable in FP32.
        assert (np.abs(b) + np.abs(w).sum((1, 2, 3)) * 255 < 2**24).all()
        yield k, s, torch.from_numpy(w).cuda().permute(0, 3, 1, 2), torch.from_numpy(b).cuda(), shift, z
        channels = n
    assert pos == len(data)


def infer(plan, x):
    zero, span, stride = 128, 1, 1
    for k, s, w, b, shift, z in plan:
        span += (k-1) * stride
        stride *= s
        if w is None:
            x = (F.avg_pool2d(x, k, s) + .5).floor()
        else:
            v = F.conv2d(x - zero, w, b, stride=s)
            x = ((v / (1 << shift) + .5).floor() + z).clamp(0, 255)
            zero = z
    return x.permute(0, 2, 3, 1).byte(), span, stride


def peaks(grid, span, stride):
    n, h, w, _ = grid.shape
    best = grid[..., 0].reshape(n, -1).argmax(1)
    p = grid.reshape(n, -1, 5)[np.arange(n), best].astype('i4')
    size = np.maximum(1, p[:, 3:])
    origin = np.stack((best % w, best // w), 1) * stride
    xy = origin + (2 * span + p[:, 1:3] - 128 - 2 * size + 2) // 4
    return np.column_stack((xy.clip(0, 639), (xy + size).clip(1, 640), p[:, 0]))


def metrics(pred, labels):
    xy, wh = labels[:, :, :2], labels[:, :, 2:]
    lo, hi = xy - wh/2, xy + wh/2
    a, b = pred[:, None, :2], pred[:, None, 2:4]
    intersection = np.maximum(0, np.minimum(hi, b) - np.maximum(lo, a)).prod(2)
    iou = intersection / ((b-a).prod(2) + wh.prod(2) - intersection)
    positive = wh[:, :, 0].max(1) > 0
    hit = iou.max(1) >= .5
    print('Images, positive images, successful top box regardless of score',
          len(labels), positive.sum(), hit.sum())
    for threshold in (128, 144, 156, 160, 164, 176, 192):
        accept = pred[:, 4] >= threshold
        tp = (hit & accept).sum()
        print(threshold, 'TP', tp, 'precision', round(tp/max(1, accept.sum()), 4),
              'positive frame recall', round(tp/positive.sum(), 4),
              'blank alerts', (accept & ~positive).sum(), 'of', (~positive).sum())


if __name__ == '__main__':
    torch.backends.cudnn.allow_tf32 = False
    plan = list(layers('boxes.nim'))
    labels = np.load('val.npy')
    images = np.memmap('val.y', mode='c', dtype='u1').reshape(len(labels), 640, 640)
    predictions = []
    for i in range(0, len(images), 64):
        grid, span, stride = infer(plan, torch.from_numpy(images[i:i+64, None]).cuda().float())
        grid = grid.cpu().numpy()
        if not i:
            grid[:8].tofile('reference.u8')
            images[:8].tofile('reference.y')
        predictions.append(peaks(grid, span, stride))
    pred = np.concatenate(predictions)
    np.save('peaks.npy', pred)
    metrics(pred, labels)
