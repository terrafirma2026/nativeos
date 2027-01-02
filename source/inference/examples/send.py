"""Play tightly packed raw frames from a file over a private wired link."""
import argparse
import socket
import struct
import time


def transmit(sock, data, sequence):
    for index, start in enumerate(range(0, len(data), 1400)):
        header = struct.pack('!4sIII', b'NVF1', sequence & 0xffffffff, len(data), index)
        sock.send(header + data[start:start + 1400])


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('peer')
    cli.add_argument('file')
    cli.add_argument('--bytes', type=int, default=640 * 640 * 3 // 2)
    cli.add_argument('--fps', type=int, default=60)
    cli.add_argument('--count', type=int, default=60)
    args = cli.parse_args()
    if not 0 < args.bytes <= 16 << 20 or args.fps <= 0 or args.count <= 0:
        cli.error('invalid frame size, rate or count')
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock, open(args.file, 'rb') as src:
        sock.bind(('', 5600))
        sock.connect((args.peer, 5600))
        start = time.perf_counter()
        for seq in range(args.count):
            frame = src.read(args.bytes)
            if not frame:
                src.seek(0)
                frame = src.read(args.bytes)
            if len(frame) != args.bytes:
                cli.error('incomplete input frame')
            delay = start + seq / args.fps - time.perf_counter()
            if delay > 0:
                time.sleep(delay)
            transmit(sock, frame, seq)
        print(args.count, 'sent in', round(time.perf_counter() - start, 4), 's')


if __name__ == '__main__':
    main()
