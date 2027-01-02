"""Hardware H.264 encode, send one frame, time its matching result.
Use an NV12 file or explicitly select Windows desktop capture.
Requires PyAV with h264_nvenc and NumPy on the sender.
"""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from fractions import Fraction
import socket
import struct
import time

import av
import numpy as np
from send import transmit


def encoder(fps, width=640, height=640):
    enc = av.CodecContext.create('h264_nvenc', 'w')
    enc.width, enc.height = width, height
    enc.pix_fmt = 'nv12'
    enc.time_base = Fraction(1, fps)
    enc.framerate = Fraction(fps, 1)
    enc.gop_size = 1
    enc.max_b_frames = 0
    enc.options = dict(tune='ull', profile='baseline', rc='constqp', qp='18',
                       delay='0', zerolatency='1')
    enc.open()
    return enc


def source(args, enc):
    if args.desktop:
        # Pull the whole DXGI output. Keep the capture interval below the
        # decode time. An unchanged desktop can yield repeated pictures.
        graph = av.filter.Graph()
        graph.link_nodes(
            graph.add('ddagrab', 'output_idx=0:framerate=1000:output_fmt=8bit'),
            graph.add('hwdownload'), graph.add('format', 'pix_fmts=bgra'),
            graph.add('scale', 'out_color_matrix=bt709:out_range=tv:flags=fast_bilinear'),
            graph.add('format', 'pix_fmts=nv12'), graph.add('buffersink'))
        graph.configure()
        return lambda i: graph.pull()
    frames = np.memmap(args.file, dtype='u1', mode='r').reshape(-1, enc.height * 3 // 2, enc.width)
    return lambda i: av.VideoFrame.from_ndarray(frames[i % len(frames)], format='nv12')


def encode(enc, read, i, due=0):
    if due:
        delay = due - time.perf_counter_ns()
        if delay > 0:
            time.sleep(delay / 1e9)
    start = time.perf_counter_ns()
    frame = read(i)
    if frame.width != enc.width or frame.height != enc.height:
        raise ValueError('expected a full 1920 x 1080 desktop on DXGI output 0')
    frame.time_base = enc.time_base
    frame.pts = i
    prepared = time.perf_counter_ns()
    packet, = enc.encode(frame)
    data = bytes(packet)
    return data, start, prepared, time.perf_counter_ns()


def run(args, emit):
    # The codec needs a time base even when playback has no rate limit.
    size = (1920, 1080) if args.desktop or args.full_hd else (640, 640)
    enc = encoder(args.fps or 60, *size)
    read = source(args, enc)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock, ThreadPoolExecutor(1) as pool:
        sock.bind(('', 5600))
        sock.connect((args.peer, 5600))
        replies = 0
        ahead = None
        receiver_ns = 0
        start = time.perf_counter_ns()
        for i in range(args.count):
            due = start + i * 1_000_000_000 // args.fps if args.fps else 0
            data, t0, prepared, encoded = ahead.result() if ahead else encode(enc, read, i, due)
            t1 = time.perf_counter_ns()
            transmit(sock, data, i)
            sent = time.perf_counter_ns()
            # Keep one packet ready without overwriting the Dell's single surface.
            if not args.fps and not args.serial and i + 1 < args.count:
                # Receive the current reply independently of NVENC. For live
                # input aim to finish just before the Dell is ready, leaving
                # 0.6 ms for sender jitter. File playback always starts now.
                capture = t1 + receiver_ns - (encoded - t0) - 600_000 if args.desktop else 0
                ahead = pool.submit(encode, enc, read, i + 1, capture)
            try:
                while True:
                    left = .1 - (time.perf_counter_ns() - t1) / 1e9
                    if left <= 0:
                        raise TimeoutError
                    sock.settimeout(left)
                    result = sock.recv(2048)
                    t2 = time.perf_counter_ns()
                    if len(result) == 52 and result[:8] == struct.pack('!4sI', b'NVR1', i):
                        break
            except TimeoutError:
                receiver_ns = 0
                emit([i, len(data)])
                continue
            x, y, w, h, score, hz, *ts = struct.unpack('!5IQ4I', result[8:])
            receiver_ns = ts[-1] * 1_000_000_000 // hz
            replies += 1
            emit([i, len(data), x, y, w, h, score, (encoded-t0)/1e6,
                  *(v*1000/hz for v in ts), (t2-t0)/1e6, (prepared-t0)/1e6,
                  (sent-t1)/1e6, (t2-t1)/1e6-ts[-1]*1000/hz, (t0-due)/1e6 if args.fps else 0,
                  (t1-encoded)/1e6, (t2-start)/1e6])
        elapsed = (time.perf_counter_ns()-start)/1e9
        print(f'{replies}/{args.count} replies in {elapsed:.6f} s, {replies/elapsed:.2f} FPS')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('peer')
    p.add_argument('file', nargs='?', help='limited-range BT.709 NV12 sequence')
    p.add_argument('--desktop', action='store_true',
                   help='send the full 1920 x 1080 Windows desktop over unencrypted UDP')
    p.add_argument('--full-hd', action='store_true', help='use a 1920 x 1080 file instead of 640 x 640')
    p.add_argument('output')
    p.add_argument('--fps', type=int, default=0, help='playback limit, 0 for uncapped (default)')
    p.add_argument('--serial', action='store_true', help='wait for each reply before encoding again')
    p.add_argument('--count', type=int, default=600)
    args = p.parse_intermixed_args()
    if args.desktop == bool(args.file):
        p.error('choose either an NV12 file or --desktop')
    if args.count <= 0 or args.fps < 0:
        p.error('rate must be nonnegative and frame count positive')
    with open(args.output, 'x', newline='') as out:
        write = csv.writer(out).writerow
        write(['sequence', 'bytes', 'x', 'y', 'width', 'height', 'score',
               'encode_ms', 'decode_ms', 'map_ms', 'infer_peak_ms',
               'receiver_ms', 'round_trip_ms', 'prepare_ms', 'send_ms',
               'transport_and_wake_ms', 'start_late_ms', 'ready_wait_ms', 'elapsed_ms'])
        run(args, write)
