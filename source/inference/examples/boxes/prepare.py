"""Prepare local single-class YOLO splits for training. Keep validation at full size."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import sys

import cv2
import numpy as np


def records(root, split):
    return [root / s for s in (root / (split + '_selected.txt')).read_text().splitlines() if s]


def source_id(p):
    return p.stem.split('.rf.')[0]


def read(p):
    im = cv2.imread(str(p))
    if im is None or im.shape[0] != im.shape[1]:
        raise ValueError(p)
    if len(im) != 640:
        ids = (2 * np.arange(640) + 1) * len(im) // 1280
        im = im[ids[:, None], ids]
    # BT.709 luma, expressed in full-range bytes after NV12 range expansion.
    y = cv2.transform(im, np.float32([[.0722, .7152, .2126]]))
    labels = p.parents[2] / 'labels' / p.parent.name / (p.stem + '.txt')
    rows = np.array([r.split() for r in labels.read_text().splitlines() if r.strip()],
                    dtype=np.float32).reshape(-1, 5)
    if (len(rows) > 12 or not np.isfinite(rows).all() or np.any(rows[:, 0]) or
            (rows[:, 1:] < 0).any() or (rows[:, 1:] > 1).any() or (rows[:, 3:] == 0).any()):
        raise ValueError(labels)
    boxes = np.zeros((12, 4), np.float32)
    boxes[:len(rows)] = rows[:, 1:] * 640
    return y, boxes


def prepare(root):
    cv2.setNumThreads(1)
    val = records(root, 'val')
    held = {source_id(p) for p in val}
    train = records(root, 'train')
    kept = [p for p in train if source_id(p) not in held]
    print('Excluded shared source names', len(train) - len(kept))
    rng = np.random.default_rng(417)
    with ThreadPoolExecutor(10) as pool:
        for split, paths, side in [('train', kept, 224), ('val', val, 640)]:
            labels = []
            with open(split + '.y', 'wb') as dst:
                for k in range(0, len(paths), 256):
                    for im, boxes in pool.map(read, paths[k:k + 256]):
                        centres = boxes[boxes[:, 2] > 0, :2]
                        if split == 'val':
                            centres = [[320, 320]]
                        elif not len(centres):
                            centres = rng.uniform(112, 528, (2, 2))
                        for c in centres:
                            u, v = np.clip(np.rint(c) - side // 2, 0, 640 - side).astype(int)
                            b = boxes.copy()
                            b[:, :2] -= (u, v)
                            dst.write(im[v:v + side, u:u + side].tobytes())
                            labels.append(b)
            np.save(split + '.npy', np.array(labels))
            print(split, len(paths), 'images', len(labels), 'samples')


if __name__ == '__main__':
    prepare(Path(sys.argv[1]))
