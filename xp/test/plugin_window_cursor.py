"""Generate the fixture's one-pixel monochrome Windows cursor."""
from pathlib import Path
import struct
import sys

dib = struct.pack("<IiiHH6I", 40, 1, 2, 1, 1, 0, 8, 0, 0, 2, 0)
dib += struct.pack("<4I", 0, 0xFFFFFF, 0, 0)
directory = struct.pack("<3H4B2H2I", 0, 2, 1, 1, 1, 2, 0, 0, 0, len(dib), 22)
Path(sys.argv[1]).write_bytes(directory + dib)
