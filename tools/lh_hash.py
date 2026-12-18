#!/usr/bin/env python3
"""
LibreHaptics canonical FNV-1a 32-bit hash calculator (UTF-8, ASCII lowercase).
Matches LH_EffectHash.cs 1:1 (ABI v1.1+ / LHFX v1.1).
License: MIT OR Apache-2.0
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

SDK_DIR = Path(__file__).resolve().parent.parent / "sdk" / "python"
sys.path.insert(0, str(SDK_DIR))

from lh_client import fnv1a_32  # noqa: E402

PARITY_VECTORS = [
    ("", 0x00000000),
    ("Flashlight", 0xE7060113),
    ("flashlight", 0xE7060113),
    ("FLASHLIGHT", 0xE7060113),
    ("Shotgun2x", 0x850757E7),
    ("shotgun2x", 0x850757E7),
]


def verify() -> int:
    for text, expected in PARITY_VECTORS:
        got = fnv1a_32(text)
        if got != expected:
            print(f"[FAIL] fnv1a_32({text!r}) = 0x{got:08X}, expected 0x{expected:08X}", file=sys.stderr)
            return 1
    print(f"[OK] FNV-1a parity vectors PASSED ({len(PARITY_VECTORS)}/{len(PARITY_VECTORS)})")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Canonical FNV-1a 32-bit hash calculator for LibreHaptics effect_hash.")
    ap.add_argument("names", nargs="*", help="Effect names (metadata.id)")
    ap.add_argument("--verify", action="store_true", help="Verify canonical ABI test vectors")
    args = ap.parse_args()

    if args.verify:
        rc = verify()
        if not args.names or rc != 0:
            return rc

    if not args.names:
        ap.print_help()
        return 0

    for name in args.names:
        h = fnv1a_32(name)
        print(f"{name:<24} 0x{h:08X}  ({h})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
