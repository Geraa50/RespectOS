import struct
import sys
import zlib
from pathlib import Path


def pack(load, entry, payload):
    header = struct.pack('<4sIII', b'RSK1', load, entry, len(payload))
    return header + struct.pack('<I', zlib.crc32(header + payload)) + payload


if __name__ == '__main__':
    src, dst, load, entry = sys.argv[1:]
    Path(dst).write_bytes(pack(int(load, 16), int(entry, 16), Path(src).read_bytes()))
