"""Train an unsigned-luma NIM1 detector from scratch on a CUDA PC."""
import math
import struct
import time
from pathlib import Path

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F


# All convolutions are valid. A cell sees 108 pixels and moves 16 per step.
def network():
    layers = []
    c = 1
    for n, k, stride in [(16, 5, 1), (16, 3, 2), (32, 3, 2), (32, 3, 1), (16, 3, 1)]:
        layers.append(nn.Sequential(nn.Conv2d(c, n, k, stride, bias=False),
                                    nn.BatchNorm2d(n), nn.ReLU()))
        c = n
    last = nn.Conv2d(c, 5, 1)
    with torch.no_grad():
        last.bias.copy_(torch.tensor([-1.5, 0., 0., -3., -3.]))
    return nn.Sequential(*layers, last).to('cuda', memory_format=torch.channels_last)


def rounded(x):
    return x + ((x + .5).floor() - x).detach()


class Quant(nn.Module):
    # Native stores a single power-of-two divisor per output tensor.
    def __init__(self, conv, first, final):
        super().__init__()
        self.conv = conv
        self.zero = 128 if final else 0
        limit = torch.quantile(conv.weight.detach().abs().flatten(), .9995).item()
        self.shift = min(20, max(0, math.floor(math.log2(63 / max(limit, 1e-8)))))
        self.scale = 1 << self.shift
        self.scale_w = self.scale * (0.5 if first else 1.)

    def integers(self):
        return (rounded(self.conv.weight * self.scale_w).clamp(-64, 64),
                rounded(self.conv.bias * (32 * self.scale)))

    def forward(self, x):
        w, b = self.integers()
        v = F.conv2d(x, w, b, stride=self.conv.stride) / self.scale
        return (rounded(v) + self.zero).clamp(0, 255)


def quantise(net):
    net.eval()
    layers = [Quant(nn.utils.fuse_conv_bn_eval(block[0], block[1]), i == 0, False)
              for i, block in enumerate(net[:-1])]
    return nn.Sequential(*layers, Quant(net[-1], False, True))


def export(net, path):
    record = struct.Struct('<4BI8H')
    data = bytearray(struct.pack('<4sHBBIII', b'NIM1', len(net) + 1, 128, 1, 640, 640, 1))
    data.extend(record.pack(4, 0, 0, 0, 0, 4, 4, 4, 4, 0, 0, 0, 0))
    for layer in net:
        w, b = layer.integers()
        assert w.isfinite().all() and b.isfinite().all() and b.abs().max() < 2**30
        c = layer.conv
        data.extend(record.pack(1, layer.shift, layer.zero, 1, c.out_channels,
                                *c.kernel_size, *c.stride, 0, 0, 0, 0))
        data.extend(b.detach().cpu().numpy().astype('<i4').tobytes())
        data.extend(w.permute(0, 2, 3, 1).detach().cpu().numpy().astype('i1').tobytes())
    Path(path).write_bytes(data)


def batch(images, boxes, ids, axis, grid):
    n = len(ids)
    def rand(*dims):
        return torch.rand((n, *dims), device='cuda')
    # Vary position to avoid learning a centre prior from the crop cache.
    offset = (rand(1, 1, 2) - .5) * 76
    scale = .68 + rand(1, 1, 1) * .8
    flip = torch.where(rand(1, 1, 1) < .5, -1., 1.)
    step = torch.cat((scale * flip, scale), -1)
    sample = ((axis + offset) * step) / 112
    x = F.grid_sample(images[ids, None].float(), sample, align_corners=False, padding_mode='border')
    x = ((x - 128) * (.72 + rand(1, 1, 1) * .56) + (rand(1, 1, 1) - .5) * 42)
    x = x.clamp(-128, 127).round()
    b = boxes[ids, None, None]
    xy = (b[..., :2] - 112) / step.unsqueeze(3) - offset.unsqueeze(3) + 96
    wh = b[..., 2:] / scale.unsqueeze(3)
    diff = xy - grid
    dist = (diff * diff).sum(-1).masked_fill(wh[..., 0] <= 0, 1e9)
    nearest, idx = dist.min(-1)
    take = idx[..., None, None].expand(-1, -1, -1, 1, 2)
    delta = diff.gather(3, take).squeeze(3)
    size = wh.expand_as(diff).gather(3, take).squeeze(3)
    target = torch.cat((delta / 8, (size.clamp(1, 255) - 128) / 32), -1)
    return (F.avg_pool2d(x, 4) + .5).floor(), nearest, target


def train():
    torch.manual_seed(417)
    torch.backends.cudnn.allow_tf32 = False
    torch.set_num_threads(4)
    images = np.memmap('train.y', dtype='u1', mode='c').reshape(-1, 224, 224)
    boxes = np.load('train.npy')
    if Path('compressed.npz').exists():
        with np.load('compressed.npz') as aug:
            images[aug['ids']] = aug['frames']
    images = torch.from_numpy(images).cuda()
    boxes = torch.from_numpy(boxes).cuda()
    assert len(images) == len(boxes)
    def xy(a):
        return torch.stack(torch.meshgrid(a, a, indexing='xy'), -1)
    axis = xy(torch.arange(192, device='cuda') - 95.5)
    grid = xy(torch.arange(6, device='cuda') * 16 + 54).unsqueeze(2)
    net = network()
    start = time.monotonic()
    for qat, epochs, lr in [(False, 52, .003), (True, 12, .00025)]:
        if qat:
            net = quantise(net)
            print('Right shifts', [m.shift for m in net])
        opt = torch.optim.AdamW(net.parameters(), lr=lr, fused=True)
        steps = len(images) // 256
        sched = torch.optim.lr_scheduler.OneCycleLR(opt, lr, epochs=epochs, steps_per_epoch=steps)
        for ep in range(epochs):
            sums = []
            ids = torch.randperm(len(images), device='cuda')[:steps*256].view(steps, 256)
            for indices in ids:
                x, dist, target = batch(images, boxes, indices, axis, grid)
                if qat:
                    y = (net(x) - 128) / 32
                else:
                    with torch.autocast('cuda', dtype=torch.bfloat16):
                        y = net(x / 64).float()
                y = y.permute(0, 2, 3, 1)
                score = y[..., 0] * 2
                pos = (dist < 256).float()
                p = score.sigmoid()
                cls = (pos * F.softplus(-score) * (1-p).square()
                       + (dist > 392) * F.softplus(score) * p.square()).sum() / 512
                reg = (F.smooth_l1_loss(y[..., 1:], target, beta=.15, reduction='none')
                       .sum(-1) * pos).sum() / 512
                loss = cls + .4 * reg
                opt.zero_grad(set_to_none=True)
                loss.backward()
                opt.step()
                sched.step()
                sums.append(torch.stack((cls, reg)).detach())
            print('quant' if qat else 'float', ep+1, torch.stack(sums).mean(0).tolist(),
                  round(time.monotonic()-start, 2), flush=True)
            if qat:
                export(net, 'boxes.nim')
            elif ep + 1 == epochs:
                torch.save(net.state_dict(), 'float.pt')


if __name__ == '__main__':
    train()
