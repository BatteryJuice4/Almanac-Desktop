#!/usr/bin/env python3
"""Makes the app's icon files from assets/icon.svg: assets/icon.png (256), icon.ico (Windows)
and icon.icns (macOS). Needs rsvg-convert. Run it after changing the drawing."""
import struct
import subprocess
from pathlib import Path

A = Path(__file__).resolve().parent.parent / "assets"


def png(size):
    return subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), A / "icon.svg"],
                          check=True, capture_output=True).stdout


sizes = {s: png(s) for s in (16, 32, 48, 64, 128, 256, 512, 1024)}
(A / "icon.png").write_bytes(sizes[256])

ico = [s for s in sizes if s <= 256]
head, data, at = struct.pack("<HHH", 0, 1, len(ico)), b"", 6 + 16 * len(ico)
for s in ico:
    head += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(sizes[s]), at + len(data))
    data += sizes[s]
(A / "icon.ico").write_bytes(head + data)

kinds = {b"ic11": 32, b"ic12": 64, b"ic07": 128, b"ic08": 256, b"ic09": 512, b"ic10": 1024}
body = b"".join(k + struct.pack(">I", 8 + len(sizes[s])) + sizes[s] for k, s in kinds.items())
(A / "icon.icns").write_bytes(b"icns" + struct.pack(">I", 8 + len(body)) + body)
