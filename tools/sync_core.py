#!/usr/bin/env python3
"""Copy the shared firmware files in core/ into each seed generator's sketch.

The Arduino IDE only compiles files that sit inside a sketch's own folder,
so Entropy32 and Entropy32 Plus each carry a copy of the shared code. This
script keeps those copies identical to core/, which is the only place they
should ever be edited.

    python tools/sync_core.py           copy core/ into every sketch
    python tools/sync_core.py --check   exit 1 if any copy differs (CI)

Line endings are ignored when comparing, so a Windows checkout with
core.autocrlf=true and a Linux CI runner agree on what "identical" means.
"""

import argparse
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

CORE_FILES = [
    "entropy32_core.h",
    "entropy32_core.cpp",
    "sha256.h",
    "sha256.cpp",
]

SKETCHES = [
    "entropy32/firmware/entropy32",
    "entropy32_plus/firmware/entropy32_plus",
]


def read_normalized(path):
    with open(path, "rb") as f:
        return f.read().replace(b"\r\n", b"\n")


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--check", action="store_true",
                   help="don't copy; exit 1 if any sketch copy differs from core/")
    args = p.parse_args()

    stale = []
    for name in CORE_FILES:
        source = read_normalized(os.path.join(REPO, "core", name))
        for sketch in SKETCHES:
            target = os.path.join(REPO, sketch, name)
            current = read_normalized(target) if os.path.exists(target) else None
            if current == source:
                continue
            rel = os.path.relpath(target, REPO).replace(os.sep, "/")
            if args.check:
                stale.append(rel)
            else:
                with open(target, "wb") as f:
                    f.write(source)
                print(f"updated {rel}")

    if args.check:
        if stale:
            print("These sketch copies differ from core/ - edit core/, then run "
                  "`python tools/sync_core.py` and commit the result:")
            for rel in stale:
                print(f"  {rel}")
            return 1
        print(f"OK: {len(CORE_FILES)} core files identical in {len(SKETCHES)} sketches")
    return 0


if __name__ == "__main__":
    sys.exit(main())
