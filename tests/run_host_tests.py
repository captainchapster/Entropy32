#!/usr/bin/env python3
"""Host tests for the shared seed-generator firmware in core/.

Compiles the real core/entropy32_core.cpp and core/sha256.cpp with a
desktop C++ compiler (tests/host/shim stands in for the Arduino core) and
checks them against independent Python references:

  1. SHA-256 self-test (KAT) passes, and SHA-256 matches hashlib.
  2. generatePhrase() produces the same BIP39 word indices as a reference
     encoder (itself checked against official BIP39 test vectors), and
     wipes the raw pool.
  3. For every evidence package in evidence/, feeding the recorded edge
     timestamps through the real geigerISR() reproduces the package's
     derived/comparison_bits.bin byte for byte. This ties the Recorder's
     Python derivation (which produced those bits) to the firmware's C
     code, including micros() wraparound.
  4. On those same bits, the firmware's health tests first trip at the same
     bit as an independent Python replay of SP 800-90B 4.4.1/4.4.2.

    python tests/run_host_tests.py          (set CXX to pick a compiler)

Exit status 0 if everything passes, 1 otherwise.
"""

import glob
import hashlib
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CORE = os.path.join(REPO, "core")
HOST = os.path.join(REPO, "tests", "host")

failures = []


def report(ok, what):
    print(f"  {'PASS' if ok else 'FAIL'}  {what}")
    if not ok:
        failures.append(what)


def build(tmp):
    cxx = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")
    if not cxx:
        sys.exit("no C++ compiler found (install g++ or set CXX)")
    exe = os.path.join(tmp, "core_harness" + (".exe" if os.name == "nt" else ""))
    cmd = [cxx, "-std=gnu++11", "-O1", "-Wall", "-Wextra",
           "-I", os.path.join(HOST, "shim"), "-I", CORE,
           os.path.join(CORE, "entropy32_core.cpp"), os.path.join(CORE, "sha256.cpp"),
           os.path.join(HOST, "core_harness.cpp"), "-o", exe]
    subprocess.run(cmd, check=True)
    return exe


def run(exe, *args):
    return subprocess.run([exe, *args], capture_output=True, text=True, check=True).stdout


def core_define(name):
    text = open(os.path.join(CORE, "entropy32_core.h"), encoding="utf-8").read()
    m = re.search(rf"^#define {name}\s+(\d+)", text, re.M)
    return int(m.group(1))


def bip39_reference(entropy):
    """BIP39 word indices for raw entropy bytes (16 or 32)."""
    bits = "".join(f"{b:08b}" for b in entropy)
    checksum = "".join(f"{b:08b}" for b in hashlib.sha256(entropy).digest())
    bits += checksum[: len(entropy) * 8 // 32]
    return [int(bits[i:i + 11], 2) for i in range(0, len(bits), 11)]


def health_replay(bits, rct_cutoff, apt_window, apt_cutoff):
    """Index of the first bit at which SP 800-90B RCT or APT alarms, or None."""
    run_value, run_length = None, 0
    window_count, ref, matches = 0, None, 0
    for i, b in enumerate(bits):
        if b == run_value:
            run_length += 1
        else:
            run_value, run_length = b, 1
        alarm = run_length >= rct_cutoff
        if window_count == 0:
            ref, matches = b, 1
        elif b == ref:
            matches += 1
            alarm = alarm or matches >= apt_cutoff
        window_count = (window_count + 1) % apt_window
        if alarm:
            return i
    return None


def main():
    words = open(os.path.join(CORE, "bip39_english.txt"), encoding="utf-8").read().split()
    with tempfile.TemporaryDirectory(prefix="entropy32_host_") as tmp:
        exe = build(tmp)

        print("SHA-256")
        report(run(exe, "kat").strip() == "PASS", "boot self-test (SHA-256(\"abc\")) passes")
        rng = random.Random(0xE32)
        lengths = list(range(0, 130)) + [255, 256, 511, 512, 1000]
        bad = [n for n in lengths
               if run(exe, "sha", (m := rng.randbytes(n)).hex()).strip() != hashlib.sha256(m).hexdigest()]
        report(not bad, f"matches hashlib for {len(lengths)} message lengths" + (f" (bad: {bad})" if bad else ""))

        print("BIP39")
        vectors = [(bytes(16), "abandon " * 11 + "about"),
                   (bytes(32), "abandon " * 23 + "art"),
                   (bytes([0x7f] * 16), "legal winner thank year wave sausage worth useful legal winner thank yellow")]
        report(all(" ".join(words[i] for i in bip39_reference(e)) == m for e, m in vectors),
               "reference encoder reproduces official BIP39 test vectors")
        bad, unwiped = 0, 0
        for t in range(400):
            pool = rng.randbytes(64)
            n = 12 if t % 2 else 24
            out = run(exe, "bip39", pool.hex(), str(n)).split("\n")
            conditioned = hashlib.sha256(pool).digest()[: 16 if n == 12 else 32]
            if [int(x) for x in out[0].split()] != bip39_reference(conditioned):
                bad += 1
            if out[1].strip() != "pool_wiped=1":
                unwiped += 1
        report(bad == 0, f"generatePhrase() matches the reference on 400 random pools ({bad} mismatches)")
        report(unwiped == 0, "generatePhrase() zeroes the raw pool after use")

        print("Evidence packages: firmware ISR vs recorded derivation")
        cutoffs = (core_define("RCT_CUTOFF"), core_define("APT_WINDOW"), core_define("APT_CUTOFF"))
        packages = sorted(glob.glob(os.path.join(REPO, "evidence", "entropy32_sp80090b_*")))
        report(bool(packages), f"found {len(packages)} evidence package(s)")
        for pkg in packages:
            name = os.path.basename(pkg)
            out_bin = os.path.join(tmp, name + ".bits")
            result = dict(line.split("=", 1) for line in
                          run(exe, "bits", os.path.join(pkg, "raw", "raw_edges.csv"), out_bin).split())
            firmware_bits = open(out_bin, "rb").read()
            recorded_bits = open(os.path.join(pkg, "derived", "comparison_bits.bin"), "rb").read()
            report(firmware_bits == recorded_bits,
                   f"{name}: geigerISR() reproduces derived/comparison_bits.bin "
                   f"({len(firmware_bits):,} firmware bits, {len(recorded_bits):,} recorded)")
            expected = health_replay(recorded_bits, *cutoffs)
            got = None if result["first_health_trip"] == "none" else int(result["first_health_trip"])
            report(got == expected,
                   f"{name}: firmware health tests first trip at bit {got}, independent replay at {expected}")

    print()
    if failures:
        print(f"{len(failures)} check(s) FAILED")
        return 1
    print("All host tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
