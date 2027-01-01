"""Build the RV64 + x86-64 TinyCC package and its recovery block."""
import hashlib
import json
from pathlib import Path
import sys


def pack(data):
    # Index previous four-byte prefixes across both images. The decoder
    # stays tiny. Spend the effort choosing token boundaries on the host.
    n = len(data)
    recent, previous = {}, [-1] * n
    for pos in range(n - 3):
        key = data[pos:pos + 4]
        previous[pos] = recent.get(key, -1)
        recent[key] = pos

    # price[i] includes the rest of the stream, so a short cheap reference
    # can beat a long one. A literal ending at j costs 1 + j - i + price[j].
    price, literal, choice = [0] * (n + 1), [n] * (n + 1), [None] * n
    for pos in reversed(range(n)):
        end = min(range(pos + 1, min(n, pos + 64) + 1), key=literal.__getitem__)
        price[pos], choice[pos] = 1 + literal[end] - pos, (end, 0)
        ref, start = previous[pos], pos + 4
        for _ in range(32):
            if ref < 0:
                break
            back = pos - ref
            width = (back.bit_length() + 7) // 8
            end = pos + 4
            while end < n and end < pos + 67 and data[end] == data[end - back]:
                end += 1
            # Older matches cost at least as many bytes. Only new lengths matter.
            for j in range(start, end + 1):
                if 1 + width + price[j] < price[pos]:
                    price[pos], choice[pos] = 1 + width + price[j], (j, back)
            if end == n or end == pos + 67:
                break
            ref, start = previous[ref], max(start, end + 1)
        literal[pos] = pos + price[pos]

    packed = bytearray()
    pos = 0
    while pos < n:
        end, back = choice[pos]
        width = (back.bit_length() + 7) // 8
        packed.append((width << 6) | (end - pos - (4 if back else 1)))
        packed.extend(back.to_bytes(width, 'little') if back else data[pos:end])
        pos = end
    return packed


def array(out, name, data):
    print(f'static const unsigned char {name}[{len(data)}]={{', file=out)
    for i in range(0, len(data), 24):
        print(','.join(map(str, data[i:i + 24])) + ',', file=out)
    print('};', file=out)


def build(dest, rv, x64):
    if not (0 < len(rv) < 0xc0000 - 4096 and 0 < len(x64) < 0xc0000 - 4096):
        raise ValueError('Invalid TinyCC guest size')
    raw = rv + x64
    seed = pack(raw)
    (dest / 'tinycc.pkg').write_bytes(raw)
    with (dest / 'tiny.h').open('w', encoding='ascii', newline='\n') as out:
        print('#ifndef NATIVE_TINY_IMAGES_H\n#define NATIVE_TINY_IMAGES_H', file=out)
        print(f'enum {{ TINY_RV_BYTES={len(rv)}, TINY_X64_BYTES={len(x64)}, '
              'TINY_PACKAGE_BYTES=TINY_RV_BYTES+TINY_X64_BYTES };', file=out)
        array(out, 'tiny_digest', hashlib.sha256(raw).digest())
        array(out, 'tiny_rv_digest', hashlib.sha256(rv).digest())
        array(out, 'tiny_x64_digest', hashlib.sha256(x64).digest())
        array(out, 'tiny_seed', seed)
        print('#ifdef NATIVE_X64_HOST', file=out)
        examples = Path(__file__).resolve().parent.parent / 'examples'
        for name in ('window', 'edu', 'pch', 'sata', 'pci'):
            symbol = 'tiny_window_demo' if name == 'window' else 'tiny_driver_' + name
            demo = (examples / (name + '.c')).read_text(encoding='ascii')
            print(f'static const char {symbol}[]={json.dumps(demo)};', file=out)
        print('#endif\n#endif', file=out)
    print(f'TinyCC package {len(raw)} bytes, recovery block {len(seed)} bytes')


if __name__ == '__main__':
    dest, rv, x64 = map(Path, sys.argv[1:])
    build(dest, rv.read_bytes(), x64.read_bytes())
