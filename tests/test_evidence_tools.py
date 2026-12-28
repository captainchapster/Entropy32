#!/usr/bin/env python3
"""Round-trip test of the Recorder's evidence tools under protocol v0.2.

Re-packages the pilot capture's raw edges (and its real, saved NIST output)
into a temporary package with derive_evidence.py and package_evidence.py,
pinned to this checkout's HEAD, and requires:

  1. derivation_report.json lists core/'s derivation sources, and its
     fingerprint equals SHA-256 of the sha256sum-style listing of those
     files at HEAD, computed here independently;
  2. the manifest says protocol 0.2 and agrees with the report;
  3. verify_evidence.py --firmware-dir accepts the package and checks the
     v0.2 fingerprint;
  4. a copy whose fingerprint has been altered (with SHA256SUMS rebuilt so
     only the fingerprint is wrong) is rejected.

    python tests/test_evidence_tools.py
"""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(REPO, "recorder", "tools")
PILOT = os.path.join(REPO, "evidence", "entropy32_sp80090b_2026-09-22a")
SOURCES = ["core/entropy32_core.cpp", "core/entropy32_core.h"]

failures = []


def report(ok, what):
    print(f"  {'PASS' if ok else 'FAIL'}  {what}")
    if not ok:
        failures.append(what)


def tool(script, *args):
    return subprocess.run([sys.executable, os.path.join(TOOLS, script), *args],
                          cwd=REPO, capture_output=True, text=True)


def git_show(path):
    return subprocess.run(["git", "show", f"HEAD:{path}"], cwd=REPO,
                          capture_output=True, check=True).stdout


def rebuild_sha256sums(pkg):
    lines = []
    for root, _dirs, files in os.walk(pkg):
        for name in files:
            rel = os.path.relpath(os.path.join(root, name), pkg).replace(os.sep, "/")
            if rel == "SHA256SUMS":
                continue
            digest = hashlib.sha256(open(os.path.join(root, name), "rb").read()).hexdigest()
            lines.append(f"{digest}  {rel}\n")
    with open(os.path.join(pkg, "SHA256SUMS"), "w", newline="\n") as f:
        f.writelines(sorted(lines, key=lambda l: l.split("  ", 1)[1]))


def main():
    print("Evidence tools, protocol v0.2 round trip")
    with tempfile.TemporaryDirectory(prefix="entropy32_evidence_") as tmp:
        derived = os.path.join(tmp, "derived")
        r = tool("derive_evidence.py", os.path.join(PILOT, "raw", "raw_edges.csv"),
                 "--out-dir", derived, "--source-dir", REPO)
        report(r.returncode == 0, "derive_evidence.py ran")
        if r.returncode:
            print(r.stdout, r.stderr)
            return 1
        rep = json.load(open(os.path.join(derived, "derivation_report.json")))
        listing = "".join(f"{hashlib.sha256(git_show(p)).hexdigest()}  {p}\n" for p in sorted(SOURCES))
        expected = hashlib.sha256(listing.encode()).hexdigest()
        report(rep.get("entropy32_firmware_sources") == sorted(SOURCES),
               f"report lists the derivation sources {rep.get('entropy32_firmware_sources')}")
        report(rep.get("entropy32_firmware_blob_sha") == expected,
               "report fingerprint = SHA-256 of the sha256sum listing of those files at HEAD")

        pkg = os.path.join(tmp, "entropy32_sp80090b_2026-09-22a")
        nist = os.path.join(PILOT, "nist")
        command = open(os.path.join(nist, "comparison_non_iid.command.txt")).read().strip()
        r = tool("package_evidence.py", "--raw", os.path.join(PILOT, "raw", "raw_edges.csv"),
                 "--derived-dir", derived,
                 "--capture-status", os.path.join(PILOT, "capture_status.json"),
                 "--capture-id", "2026-09-22a", "--nist-command", command,
                 "--nist-stdout", os.path.join(nist, "comparison_non_iid.stdout.txt"),
                 "--nist-stderr", os.path.join(nist, "comparison_non_iid.stderr.txt"),
                 "--nist-exit-status", "0",
                 "--nist-compiler-version", "g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0",
                 "--out-dir", pkg)
        report(r.returncode == 0, "package_evidence.py ran")
        if r.returncode:
            print(r.stdout, r.stderr)
            return 1
        manifest = json.load(open(os.path.join(pkg, "manifest.json")))
        report(manifest.get("protocol_version") == "0.2", f"manifest protocol_version {manifest.get('protocol_version')}")
        report(manifest.get("entropy32_firmware_sources") == sorted(SOURCES)
               and manifest.get("entropy32_firmware_blob_sha") == expected,
               "manifest carries the same sources and fingerprint")

        r = tool("verify_evidence.py", pkg, "--firmware-dir", REPO)
        fw_line = next((l for l in r.stdout.splitlines() if " firmware " in l), "")
        report(r.returncode == 0 and "VERIFIED" in r.stdout, "verify_evidence.py accepts the v0.2 package")
        report(fw_line.strip().startswith("PASS") and "core/entropy32_core.cpp" in fw_line,
               f"firmware check used the v0.2 fingerprint: {fw_line.strip()}")
        if r.returncode:
            print(r.stdout[-3000:])

        bad = os.path.join(tmp, "tampered", "entropy32_sp80090b_2026-09-22a")
        shutil.copytree(pkg, bad)
        for rel in ("manifest.json", os.path.join("derived", "derivation_report.json")):
            path = os.path.join(bad, rel)
            data = json.load(open(path))
            data["entropy32_firmware_blob_sha"] = "0" * 64
            with open(path, "w", newline="\n") as f:
                json.dump(data, f, indent=2)
                f.write("\n")
        rebuild_sha256sums(bad)
        r = tool("verify_evidence.py", bad, "--firmware-dir", REPO)
        fw_line = next((l for l in r.stdout.splitlines() if " firmware " in l), "")
        report(r.returncode != 0 and fw_line.strip().startswith("FAIL"),
               f"a wrong fingerprint is rejected: {fw_line.strip()}")

    print()
    if failures:
        print(f"{len(failures)} check(s) FAILED")
        return 1
    print("All evidence tool tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
