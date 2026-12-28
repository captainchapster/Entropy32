# Entropy32

**Entropy32** (aka *The Universe Bifurcator*) is a family of open-source boards for generating Bitcoin seed phrases from radioactive decay, and for checking that the entropy source behind them holds up. Everything here — firmware, schematics, PCB layouts, fabrication files and the test evidence — is meant to be simple, auditable and buildable by anyone.

## Which board?

| | Board | Build it if… |
|---|---|---|
| <img src="entropy32/images/entropy32.png" width="220" alt="Entropy32 DIP board"> | **[Entropy32](entropy32/README.md)** — through-hole (DIP) seed generator with a 16×2 LCD | you're soldering by hand and want parts you can place with an iron |
| <img src="entropy32_plus/images/entropy32.png" width="220" alt="Entropy32 Plus SMD board"> | **[Entropy32 Plus](entropy32_plus/README.md)** — surface-mount (SMD) seed generator with a 0.91″ OLED, 3D-printed case and [user manual](entropy32_plus/MANUAL.md) | you're ordering boards assembled by a fab (JLCPCB, PCBWay…) |
| <img src="recorder/images/entropy32_recorder.png" width="220" alt="Entropy32 Recorder board"> | **[Entropy32 Recorder](recorder/README.md)** — test and audit board. It never generates seeds; it timestamps every Geiger pulse so the source can be assessed with NIST SP 800-90B | you want to check an entropy source yourself rather than take anyone's word for it |

Both seed generators run the **same entropy code** from [`core/`](core/): only their displays differ. Each takes the timing between Geiger pulses, turns pairs of intervals into bits, runs NIST SP 800-90B health tests on every bit, checks that the pulse spacing looks like decay rather than electrical hum, conditions a 512-bit pool with SHA-256 and derives a standard BIP39 phrase — entirely offline, with no wireless, no storage and no host computer. The full method is described at the top of [`core/entropy32_core.h`](core/entropy32_core.h).

## What has and hasn't been shown

One reference setup has been assessed: an Entropy32 Recorder on a GMC-320S Geiger counter beside thoriated tungsten, 2,000,000 edges over 23 days. The bits the firmware derives from that capture assessed at **H ≈ 0.828 bits of min-entropy per bit** with NIST's `ea_non_iid`. Read that number with its limits, all set out in the [Entropy32 Plus README](entropy32_plus/README.md#health-tests-and-entropy-assessment):

- `verify_evidence.py` classes the package as a **pilot**: it is one bit short of the 1,000,000-sample gate.
- The SP 800-90B restart tests have not been run.
- It covers one detector, one source and one environment, not your build.
- It is an assessment, not NIST certification or formal validation.

The evidence packages are in [`evidence/`](evidence/). Anyone can re-check them: `python recorder/tools/verify_evidence.py evidence/<package> --firmware-dir entropy32_plus/firmware/entropy32_plus`.

## Repository layout

```
entropy32/         DIP board: firmware/entropy32/, KiCad/, images/, tools/
entropy32_plus/    SMD board: firmware/entropy32_plus/, KiCad/, enclosures/, MANUAL.md
recorder/          Recorder board: firmware/entropy32_recorder/, KiCad/, tools/, evidence protocol
core/              the only copy of the shared seed-generator firmware, and the BIP39 wordlist source
evidence/          SP 800-90B capture packages (immutable once committed)
tests/             host tests that run the real core firmware against the evidence
tools/             sync_core.py, check_repo.py
```

## Building the firmware

Open the sketch for your board in the Arduino IDE and flash it as described in that board's README:

| Board | Sketch | Library |
|---|---|---|
| Entropy32 | `entropy32/firmware/entropy32/entropy32.ino` | LiquidCrystal I2C (Frank de Brabander) |
| Entropy32 Plus | `entropy32_plus/firmware/entropy32_plus/entropy32_plus.ino` | U8g2 (olikraus) |
| Entropy32 Recorder | `recorder/firmware/entropy32_recorder/entropy32_recorder.ino` | — |

Each sketch folder is self-contained, so it builds straight from the IDE. CI builds all three with arduino-cli 1.6.0, Arduino AVR core 1.8.7, U8g2 2.36.19 and LiquidCrystal I2C 1.1.2, for an ATmega328P with the old Nano bootloader profile (`arduino:avr:nano:cpu=atmega328old`).

## Changing the code

- **Shared firmware:** edit `core/`, never the copies inside the sketch folders, then run `python tools/sync_core.py` and commit the updated copies. (The Arduino IDE only compiles files in a sketch's own folder, so each sketch carries a copy; CI fails if any copy differs from `core/`.)
- **Before committing:** run `python tools/check_repo.py`. It checks the copies are in sync, the wordlist is the official BIP39 list and regenerates identically, runs the host tests (they need `g++` or `clang++`) and re-verifies every evidence package. The host tests feed each package's recorded pulse timestamps through the firmware's own `geigerISR()` and require exactly the bits in the package.
- **CI** ([`.github/workflows/ci.yml`](.github/workflows/ci.yml)) runs those checks and compiles all three sketches on every push and pull request. A sketch that no longer fits in flash fails the build.

## History

This repository brings together what used to be three separate repositories: [Entropy32](https://github.com/captainchapster/Entropy32-DIP-archive), Entropy32 Plus (this repository, formerly `Entropy32-Plus`) and [Entropy32-Recorder](https://github.com/captainchapster/Entropy32-Recorder). The old ones are archived, read-only, so existing links into them keep working. All three histories were imported intact: every commit keeps its original hash, so a commit referenced anywhere (including the hashes pinned in the evidence packages) still resolves here.

## Acknowledgements

- **Cosmographer / BHRIGU** — [bhrigu.io](https://www.bhrigu.io) — identified that the original entropy logic compared each inter-arrival time to the one before it (an overlapping comparison), which correlates adjacent output bits even when the underlying intervals are IID. The firmware now uses non-overlapping interval pairs instead. Thank you for the detailed writeup.

## Disclaimer

This is a hobbyist/educational project. If you use it to generate a real Bitcoin seed phrase, understand the risks: verify the entropy quality yourself, review the code, and never trust a seed-generating device (this one included) with significant funds without independent auditing.

## Licenses

- Firmware and software: [MIT](LICENSE).
- Hardware: [CERN-OHL-S v2](LICENSE-HARDWARE).
