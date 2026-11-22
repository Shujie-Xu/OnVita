"""Generate the fixture's one-pixel Windows cursor and bitmap."""
from pathlib import Path
import struct
import sys

dib = struct.pack("<IiiHH6I", 40, 1, 2, 1, 1, 0, 8, 0, 0, 2, 0)
dib += struct.pack("<4I", 0, 0xFFFFFF, 0, 0)
directory = struct.pack("<3H4B2H2I", 0, 2, 1, 1, 1, 2, 0, 0, 0, len(dib), 22)
fixtures = Path(sys.argv[1])
(fixtures / "xp_test.cur").write_bytes(directory + dib)

dib = struct.pack("<IiiHH6I", 40, 1, 1, 1, 24, 0, 4, 0, 0, 0, 0)
dib += bytes((0, 128, 255, 0))
header = struct.pack("<2sIHHI", b"BM", 14 + len(dib), 0, 0, 54)
(fixtures / "xp_test.bmp").write_bytes(header + dib)
