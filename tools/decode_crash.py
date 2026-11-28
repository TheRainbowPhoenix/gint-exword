#!/usr/bin/env python3
"""Decode a GCR1 crash QR from an image (pip install zxing-cpp pillow)."""
import argparse
import json
import struct
from pathlib import Path

REGISTERS = [f"r{i}" for i in range(16)] + [
    "gbr", "pr", "mach", "macl", "spc", "ssr", "tea", "tra"]
DMA = ["sar0", "dar0", "tcr0", "chcr0", "sar1", "dar1", "tcr1", "chcr1", "dmaor"]


def decode(data):
    if len(data) < 24 or data[:4] != b"GCR1":
        raise ValueError("Not a GCR1 crash report")
    flags, build, model, mpu, code = struct.unpack_from(">5I", data, 4)
    if flags & ~7 or (flags & 2 and not flags & 1):
        raise ValueError("Invalid GCR1 flags")
    expected = 24 + (96 if flags & 1 else 0) + (36 if flags & 4 else 0)
    if len(data) != expected:
        raise ValueError("Invalid GCR1 length")
    hx = lambda v: f"0x{v:08x}"
    result = {"gint_hash": f"{build:07x}", "model": model, "mpu": mpu,
              "exception": hx(code), "registers": None}
    pos = 24
    if flags & 1:
        values = struct.unpack_from(">24I", data, pos)
        result["registers"] = {
            name: (None if i < 8 and not flags & 2 else hx(value))
            for i, (name, value) in enumerate(zip(REGISTERS, values))}
        pos += 96
    if flags & 4:
        result["dma"] = dict(zip(DMA, map(hx, struct.unpack_from(">9I", data, pos))))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("--raw", action="store_true", help="Input is a raw binary payload")
    args = parser.parse_args()
    if args.raw:
        data = args.path.read_bytes()
    else:
        import zxingcpp
        from PIL import Image
        codes = zxingcpp.read_barcodes(Image.open(args.path))
        data = next((bytes(c.bytes) for c in codes if bytes(c.bytes).startswith(b"GCR1")), None)
        if data is None:
            parser.error("No GCR1 QR found")
    try:
        print(json.dumps(decode(data), indent=2))
    except ValueError as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
