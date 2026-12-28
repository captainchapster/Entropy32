#!/usr/bin/env python3
"""Run every repository check that doesn't need Arduino hardware or the
Arduino toolchain. CI runs this; run it yourself before committing.

    python tools/check_repo.py                    everything
    python tools/check_repo.py --skip-evidence    skip the slow evidence re-verification

Checks, in order:
  1. core/ copies in each seed-generator sketch are identical to core/
  2. core/bip39_english.txt is the official BIP39 English wordlist
  3. each board's bip39_wordlist.h regenerates byte for byte from it
  4. host tests: the real core firmware vs independent references and the
     recorded evidence (tests/run_host_tests.py; needs a C++ compiler)
  5. every evidence package still verifies (recorder/tools/verify_evidence.py)
  6. the evidence tools derive, package and verify a protocol v0.2 package,
     and reject a wrong firmware fingerprint (tests/test_evidence_tools.py)

Compiling the three sketches is done separately (see
.github/workflows/ci.yml, or the Arduino IDE / arduino-cli).
"""

import argparse
import glob
import hashlib
import os
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# SHA-256 of https://github.com/bitcoin/bips/blob/master/bip-0039/english.txt
BIP39_ENGLISH_SHA256 = "2f5eed53a4727b4bf8880d8f3f199efc90e58503646d9ff8eff3a2ed3b24dbda"

SEED_GENERATORS = ["entropy32", "entropy32_plus"]

# The firmware each evidence package's derivation is pinned to. Both seed
# generators now share the derivation in core/; the packages so far were
# recorded against Entropy32 Plus.
EVIDENCE_FIRMWARE_DIR = "entropy32_plus/firmware/entropy32_plus"

results = []


def step(name, ok, detail=""):
    results.append((name, ok))
    print(f"{'PASS' if ok else 'FAIL'}  {name}" + (f" - {detail}" if detail else ""))


def run(cmd, **kw):
    return subprocess.run([sys.executable, *cmd], cwd=REPO, **kw)


def normalized(path):
    with open(path, "rb") as f:
        return f.read().replace(b"\r\n", b"\n")


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--skip-evidence", action="store_true",
                   help="skip re-verifying the evidence packages (the slowest check)")
    args = p.parse_args()

    r = run(["tools/sync_core.py", "--check"], capture_output=True, text=True)
    step("core/ copies in sync", r.returncode == 0, r.stdout.strip().splitlines()[-1] if r.stdout else "")
    if r.returncode:
        print(r.stdout)

    english = os.path.join(REPO, "core", "bip39_english.txt")
    digest = hashlib.sha256(normalized(english)).hexdigest()
    step("core/bip39_english.txt is the official BIP39 list", digest == BIP39_ENGLISH_SHA256, digest[:16])

    with tempfile.TemporaryDirectory(prefix="entropy32_check_") as tmp:
        for board in SEED_GENERATORS:
            out = os.path.join(tmp, f"{board}.h")
            gen = run([f"{board}/tools/generate_wordlist.py", english, out], capture_output=True, text=True)
            committed = os.path.join(REPO, board, "firmware", board, "bip39_wordlist.h")
            same = gen.returncode == 0 and normalized(out) == normalized(committed)
            step(f"{board}: bip39_wordlist.h regenerates identically", same)

    r = run(["tests/run_host_tests.py"])
    step("host tests (tests/run_host_tests.py)", r.returncode == 0)

    if args.skip_evidence:
        print("SKIP  evidence packages (--skip-evidence)")
    else:
        for pkg in sorted(glob.glob(os.path.join(REPO, "evidence", "entropy32_sp80090b_*"))):
            rel = os.path.relpath(pkg, REPO).replace(os.sep, "/")
            r = run(["recorder/tools/verify_evidence.py", rel, "--firmware-dir", EVIDENCE_FIRMWARE_DIR],
                    capture_output=True, text=True)
            verdict = next((l for l in r.stdout.splitlines() if l.startswith("VERIFIED")), "")
            step(f"{rel} verifies", r.returncode == 0 and bool(verdict), verdict.split(" - ")[0])
            if r.returncode:
                print(r.stdout[-3000:])
        r = run(["tests/test_evidence_tools.py"], capture_output=True, text=True)
        step("evidence tools round-trip a protocol v0.2 package (tests/test_evidence_tools.py)",
             r.returncode == 0)
        if r.returncode:
            print(r.stdout[-3000:], r.stderr[-2000:])

    failed = [n for n, ok in results if not ok]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
