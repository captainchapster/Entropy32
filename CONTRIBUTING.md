# Contributing

Bug reports, build reports and pull requests are welcome. For anything that could weaken a seed, follow [SECURITY.md](SECURITY.md) instead of opening a public issue.

## Repository layout

```
entropy32/         DIP board: firmware/entropy32/, KiCad/, images/, tools/, MANUAL.md
entropy32_plus/    SMD board: firmware/entropy32_plus/, KiCad/, enclosures/, MANUAL.md
recorder/          Recorder board: firmware/entropy32_recorder/, KiCad/, tools/, evidence protocol
core/              the only copy of the shared seed-generator firmware, and the BIP39 wordlist source
evidence/          SP 800-90B capture packages (immutable once committed)
tests/             host tests that run the real core firmware against the evidence
images/            photos for the main README
tools/             sync_core.py, check_repo.py
```

## Build versions

CI builds all three sketches with arduino-cli 1.6.0, Arduino AVR core 1.8.7, U8g2 2.36.19 and LiquidCrystal I2C 1.1.2, for an ATmega328P with the old Nano bootloader profile (`arduino:avr:nano:cpu=atmega328old`).

## Changing the code

- **Shared firmware:** edit `core/`, never the copies inside the sketch folders, then run `python tools/sync_core.py` and commit the updated copies. (The Arduino IDE only compiles files in a sketch's own folder, so each sketch carries a copy; CI fails if any copy differs from `core/`.)
- **Before committing:** run `python tools/check_repo.py`. It checks the copies are in sync, the wordlist is the official BIP39 list and regenerates identically, runs the host tests (they need `g++` or `clang++`) and re-verifies every evidence package. The host tests feed each package's recorded pulse timestamps through the firmware's own `geigerISR()` and require exactly the bits in the package.
- **CI** ([`.github/workflows/ci.yml`](.github/workflows/ci.yml)) runs those checks and compiles all three sketches on every push and pull request. A sketch that no longer fits in flash fails the build.

## History

This repository brings together what used to be three separate repositories: [Entropy32](https://github.com/captainchapster/Entropy32-DIP-archive), Entropy32 Plus (this repository, formerly `Entropy32-Plus`) and [Entropy32-Recorder](https://github.com/captainchapster/Entropy32-Recorder). The old ones are archived, read-only, so existing links into them keep working. All three histories were imported intact: every commit keeps its original hash, so a commit referenced anywhere (including the hashes pinned in the evidence packages) still resolves here.
