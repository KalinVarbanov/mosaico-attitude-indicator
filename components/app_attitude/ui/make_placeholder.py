"""Write the opaque 480x480 Canvas placeholder PNG (standard library only)."""
import struct
import sys
import zlib
from pathlib import Path

SIZE = 480
COLOR = (0x16, 0x16, 0x16)


def chunk(kind: bytes, data: bytes) -> bytes:
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def main() -> None:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("instrument_placeholder.png")
    row = b"\x00" + bytes(COLOR) * SIZE
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(row * SIZE, 9))
    png += chunk(b"IEND", b"")
    out.write_bytes(png)


if __name__ == "__main__":
    main()
