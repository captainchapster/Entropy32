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
     bit as an independent Python replay of SP 800-90B 4.4.1/4.4.2, and
     all three tests (those two plus the spread test) trip at exactly the
     edges an independent replay of the raw timestamps predicts.
  5. Evenly spaced pulses (mains hum, with and without jitter, from the
     start or part-way through a pool) trip the spread test before a pool
     can fill, and simulated decay from 15 to 10,000 CPM does not.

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


def replay_edges(times, c):
    """Independent replay of the ISR and all three health tests over raw
    edge times in us. Returns (edges tripping RCT/APT, edges tripping the
    spread test)."""
    bit_trips, spread_trips = [], []
    last, first = None, None
    run_value, run_length = None, 0
    apt_count, ref, matches = 0, None, 0
    ratios = []
    for edge, t in enumerate(times):
        if last is None:
            last = t
            continue
        interval = t - last
        if interval < c["MIN_INTERVAL_US"]:
            continue
        last = t
        if first is None:
            first = interval
            continue
        a, b, first = first, interval, None
        ratios.append(max(a, b) >= 4 * min(a, b))
        if len(ratios) == c["SPREAD_WINDOW"]:
            if sum(ratios) < c["SPREAD_CUTOFF"]:
                spread_trips.append(edge)
            ratios = []
        if a == b:
            continue
        bit = int(b > a)
        run_length = run_length + 1 if bit == run_value else 1
        run_value = bit
        alarm = run_length >= c["RCT_CUTOFF"]
        if apt_count == 0:
            ref, matches = bit, 1
        elif bit == ref:
            matches += 1
            alarm = alarm or matches >= c["APT_CUTOFF"]
        apt_count = (apt_count + 1) % c["APT_WINDOW"]
        if alarm:
            bit_trips.append(edge)
    return bit_trips, spread_trips


def firmware_trips(result):
    return [] if result["trip_edges"] == "none" else [int(x) for x in result["trip_edges"].split(",")]


def run_edges(exe, tmp, times):
    """Feeds edge times (us) to the firmware ISR at micros()'s 4 us
    resolution. Returns (quantized times, result dict)."""
    times = [int(t) // 4 * 4 for t in times]
    path = os.path.join(tmp, "synthetic.csv")
    with open(path, "w", newline="\n") as f:
        f.write("edge_index,raw_timer_ticks,monotonic_timestamp_us\n")
        f.writelines(f"{i},{t % 2**32},{t}\n" for i, t in enumerate(times))
    out = run(exe, "bits", path, os.path.join(tmp, "synthetic.bits"))
    return times, dict(line.split("=", 1) for line in out.split())


def decay(rng, cpm, edges, dead_us=750, start=1000):
    """Poisson pulse times at an observed rate of cpm, with dead time."""
    t, out = start, []
    for _ in range(edges):
        out.append(t)
        t += dead_us + rng.expovariate(1 / (60e6 / cpm - dead_us))
    return out


def hum(rng, hz, edges, ppm=0, jitter_us=0, start=1000):
    period = 1e6 / hz * (1 + ppm * 1e-6)
    return [start + i * period + (rng.gauss(0, jitter_us) if jitter_us else 0) for i in range(edges)]


def spread_tests(exe, tmp, c):
    print("Spread test: evenly spaced pulses vs decay")
    rng = random.Random(0x5B)
    window_edges = 2 * c["SPREAD_WINDOW"]     # two pulses per pair
    pool_edges = 2 * c["RAW_POOL_BITS"]       # fewest pulses that can fill a pool

    cases = [(hz, ppm, 0) for hz in (50, 60, 100, 120, 1000) for ppm in (0, 37, -81)]
    cases += [(hz, 0, j) for hz in (50, 60) for j in (5, 50, 500, 2000)]
    bad = []
    for hz, ppm, jitter in cases:
        times, result = run_edges(exe, tmp, hum(rng, hz, 3000, ppm, jitter))
        trips = firmware_trips(result)
        if trips != sorted(set().union(*replay_edges(times, c))) or not trips or trips[0] > window_edges:
            bad.append((hz, ppm, jitter))
    report(not bad, f"{len(cases)} hum signals (50 Hz-1 kHz, 0-2 ms jitter) trip within one window"
           + (f" (bad: {bad})" if bad else ""))

    bad = []
    for start in range(0, window_edges, 32):  # every alignment against the window
        good = decay(rng, 61, 300 + start)
        times, result = run_edges(exe, tmp, good + hum(rng, 60, 3000, 37, 0, good[-1] + 16667))
        trips = firmware_trips(result)
        onset = len(good)
        if (trips != sorted(set().union(*replay_edges(times, c))) or not trips
                or not onset <= trips[0] <= onset + 2 * window_edges or trips[0] >= pool_edges + onset):
            bad.append(onset)
    report(not bad, "hum starting part-way through a pool trips within two windows"
           + (f" (bad onsets: {bad})" if bad else ""))

    for cpm in (15, 61, 1000, 3000, 10000):
        times, result = run_edges(exe, tmp, decay(rng, cpm, 40000))
        bit_trips, spread_trips = replay_edges(times, c)
        trips = firmware_trips(result)
        report(trips == bit_trips and not spread_trips,
               f"simulated decay at {cpm:,} CPM: spread test stays quiet over {len(times):,} pulses")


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

        constants = {n: core_define(n) for n in
                     ("MIN_INTERVAL_US", "RAW_POOL_BITS", "RCT_CUTOFF", "APT_WINDOW", "APT_CUTOFF",
                      "SPREAD_WINDOW", "SPREAD_CUTOFF")}
        spread_tests(exe, tmp, constants)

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
            with open(os.path.join(pkg, "raw", "raw_edges.csv"), encoding="utf-8") as f:
                next(f)
                times = [int(line.split(",")[2]) for line in f]
            bit_trips, spread_trips = replay_edges(times, constants)
            report(firmware_trips(result) == sorted(set(bit_trips + spread_trips)),
                   f"{name}: all health-test trips match the replay "
                   f"({len(bit_trips)} RCT/APT, {len(spread_trips)} spread)")
            report(not spread_trips, f"{name}: spread test never trips on recorded decay")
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
