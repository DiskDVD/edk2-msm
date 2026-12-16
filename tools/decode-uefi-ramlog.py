#!/usr/bin/env python3
"""Decode a raw ZB633KL UEFI RAM log dumped from physical address 0x9CCF7000."""
import argparse
import pathlib
import struct
import sys

MAGIC = 0x3333425A  # 'ZB33'
HEADER_SIZE = 16
EXPECTED_SIZE = 0x8000
HEADER_XOR = 0xA55A3CC3

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=pathlib.Path, help="uefi-ramlog.bin from recovery")
    parser.add_argument("-o", "--output", type=pathlib.Path, help="write decoded log to this file")
    args = parser.parse_args()

    raw = args.input.read_bytes()
    if len(raw) != EXPECTED_SIZE:
        raise SystemExit(f"Invalid dump size: {len(raw)} bytes; expected {EXPECTED_SIZE}")
    magic, pos, total, check = struct.unpack_from("<4I", raw)
    expected = (~(magic ^ pos ^ total ^ HEADER_XOR)) & 0xFFFFFFFF
    if magic != MAGIC:
        raise SystemExit(f"Invalid magic 0x{magic:08x}; expected 0x{MAGIC:08x}")
    if check != expected:
        raise SystemExit(f"Header checksum mismatch: got 0x{check:08x}, expected 0x{expected:08x}")

    ring = raw[HEADER_SIZE:]
    ring_size = len(ring)
    pos %= ring_size
    length = min(total, ring_size)
    start = (pos - length) % ring_size
    if start + length <= ring_size:
        data = ring[start:start + length]
    else:
        split = ring_size - start
        data = ring[start:] + ring[:length - split]

    # Remove no bytes: retain exact serial stream, including line endings.
    if args.output:
        args.output.write_bytes(data)
        print(f"Decoded {length} bytes to {args.output}")
    else:
        sys.stdout.buffer.write(data)
        if not data.endswith(b"\n"):
            sys.stdout.buffer.write(b"\n")

if __name__ == "__main__":
    main()
