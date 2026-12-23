#!/usr/bin/env python3
"""Validate and extract the two populated storage VM sectors on the host."""

from pathlib import Path
import sys


def main() -> int:
    build = Path(__file__).resolve().parent.parent / "build"
    sector_size = 4096
    try:
        data = (build / "storage-vm-banks.bin").read_bytes()
        if len(data) != 32768:
            raise ValueError(f"expected 32768 bytes, got {len(data)}")
        sectors = [data[i:i + sector_size] for i in range(0, len(data), sector_size)]
        populated = {i for i, sector in enumerate(sectors)
                     if sector != b"\xff" * sector_size}
        if populated != {0, 4}:
            raise ValueError(f"expected populated sectors [0, 4], got {sorted(populated)}")
        (build / "t09-calc.bin").write_bytes(sectors[0])
        (build / "t09-snake.bin").write_bytes(sectors[4])
    except (OSError, ValueError) as error:
        print(f"t09_sectors: {error}", file=sys.stderr)
        return 1
    print("OK: sectors 0 and 4 extracted to build/t09-calc.bin and build/t09-snake.bin (4096 bytes each)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
