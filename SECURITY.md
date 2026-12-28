# Security policy

Entropy32 generates Bitcoin seed phrases, so a flaw here could cost someone their funds.

## Reporting a vulnerability

**Please don't open a public issue.** Use GitHub's private reporting: open this repository's **Security** tab and choose **Report a vulnerability**.

Include the board, the commit, what goes wrong, and how to reproduce it. **Never include a seed phrase that holds real funds.**

This is a hobby project with no guaranteed response time and no bug bounty.

## What to report

- Predictable, biased or repeated phrases, or an entropy source the health tests should reject but don't
- Errors in the SHA-256 or BIP39 code
- A phrase that stays in memory after a wipe, beyond the limits described in the manuals
- Hardware faults that weaken the entropy or expose the phrase
- An evidence package that `verify_evidence.py` accepts but shouldn't

Known limits, such as the health tests not detecting a deliberately irregular fake signal, are described in the board READMEs. Ordinary bugs can go in a public issue.

## Supported versions

Only the latest commit on `main` is supported.
