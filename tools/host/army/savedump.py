#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare or list saved games, account by account, unpacked.

  tools/host/army/savedump.py <a.sav> [<b.sav>]
"""
import struct
import sys


def unsquash(data: bytes) -> bytes:
    out = b""
    magic, _, kind, coded, packed, size, _ = struct.unpack_from("<4sBBBIII", data)
    if magic != b"SQSH" or kind != 1:
        raise SystemExit(f"not LZ77 data: {magic} {kind}")
    body = data[19:19 + packed]
    if coded:
        body = bytes(((b - i) & 255) ^ (i & 255) for i, b in enumerate(body))
    window, at, pos, res = bytearray(4096), 1, 0, bytearray()
    while True:
        tag = body[pos]
        pos += 1
        for bit in range(8):
            if not tag >> bit & 1:
                res.append(body[pos])
                window[at] = body[pos]
                at = at + 1 & 4095
                pos += 1
            else:
                word = body[pos] | body[pos + 1] << 8
                pos += 2
                src = word >> 4
                if src == 0:
                    if len(res) != size:
                        raise SystemExit(f"unpacked {len(res)} of {size} bytes")
                    return bytes(res)
                for _ in range((word & 15) + 2):
                    c = window[src]
                    res.append(c)
                    window[at] = c
                    src, at = src + 1 & 4095, at + 1 & 4095


def read(path: str) -> list:
    data = open(path, "rb").read()
    magic, name, pool_at, head, version, packed = struct.unpack_from("<8siiiib", data)
    if magic != b"HAPIBANK":
        raise SystemExit(f"{path}: not a saved game")
    pool = data[pool_at:]
    pool = unsquash(pool) if packed else pool
    text = lambda at: pool[at:pool.index(b"\0", at)].decode("latin-1")
    accounts, at = [], head
    while at < pool_at:
        size, label, ints, reals, strings, boxes, packed, _ = struct.unpack_from("<8i", data, at)
        raw = data[at + 32:at + size]
        raw = unsquash(raw) if packed == 1 else raw
        items, p = {}, 0
        for _ in range(ints):
            n, v = struct.unpack_from("<ii", raw, p)
            items[text(n)] = v
            p += 8
        for _ in range(reals):
            n, v = struct.unpack_from("<id", raw, p)
            items[text(n)] = v
            p += 12
        for _ in range(strings):
            n, v = struct.unpack_from("<ii", raw, p)
            items[text(n)] = text(v)
            p += 8
        held = {}
        for _ in range(boxes):
            n, number, off, length = struct.unpack_from("<4i", raw, p)
            held[number if n < 0 else text(n)] = raw[off - at - 32:off - at - 32 + length] if off >= at else None
            p += 16
        accounts.append((text(label), items, held, len(raw), size, packed))
        at += size
    return accounts


def main() -> None:
    banks = [read(p) for p in sys.argv[1:]]
    if len(banks) == 1:
        for name, items, held, raw, size, packed in banks[0]:
            print(f"{name}: {len(items)} items, {len(held)} boxes, {raw} bytes, {size} in the file, {'packed' if packed else 'not packed'}")
        return
    same = [a[0] for a in banks[0]] == [b[0] for b in banks[1]]
    if not same:
        print("other accounts:", [a[0] for a in banks[0]], [b[0] for b in banks[1]])
    for a, b in zip(*banks):
        items = [k for k in a[1].keys() | b[1].keys() if a[1].get(k) != b[1].get(k)]
        boxes = [k for k in a[2].keys() | b[2].keys() if a[2].get(k) != b[2].get(k)]
        if items or boxes or a[3] != b[3]:
            same = False
            counts = [sum(x != y for x, y in zip(a[2].get(k) or b"", b[2].get(k) or b"")) for k in boxes]
            print(f"{a[0]}: items {[(k, a[1].get(k), b[1].get(k)) for k in items]}, {len(boxes)} boxes {boxes[:8]}, bytes that differ {sum(counts)}")
    print("SAME" if same else "NOT THE SAME")


if __name__ == "__main__":
    main()
