"""Optional H.264 augmentation from training crops only."""
from fractions import Fraction

import av
import numpy as np


frames = np.memmap('train.y', mode='r', dtype='u1').reshape(-1, 224, 224)
ids = np.random.default_rng(42).choice(len(frames), len(frames) // 6, replace=False)
enc = av.CodecContext.create('libx264', 'w')
enc.width = enc.height = 224
enc.pix_fmt = 'yuv420p'
enc.time_base = Fraction(1, 60)
enc.gop_size = 1
enc.options = dict(preset='veryfast', tune='zerolatency', profile='baseline', qp='26', threads='1')
enc.open()
dec = av.CodecContext.create('h264', 'r')
data = np.full((336, 224), 128, dtype='u1')
out = np.empty((len(ids), 224, 224), dtype='u1')
for k, i in enumerate(ids):
    data[:224] = (frames[i].astype('i4') * 219 + 127) // 255 + 16
    packet, = enc.encode(av.VideoFrame.from_ndarray(data, format='yuv420p'))
    image, = dec.decode(av.Packet(packet))
    y = image.to_ndarray(format='yuv420p')[:224].astype('i4')
    out[k] = np.clip((298 * (y - 16) + 128) >> 8, 0, 255)
np.savez('compressed.npz', ids=ids, frames=out)
print(len(out), 'compressed training samples')
