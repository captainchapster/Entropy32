# Entropy32

**Bitcoin seed phrases from radioactive decay.**

Entropy32, aka *The Universe Bifurcator*, listens to a Geiger counter and turns the random timing of atoms falling apart into a 12 or 24-word seed phrase. It works entirely offline, and it's all open source: firmware, circuit boards, case and test data.

![Entropy32 Plus connected to a GMC-320S Geiger counter](images/hero.jpg)

## How it works

1. **Plug in a Geiger counter.** Background radiation is enough. A mildly radioactive source is faster.
2. **Wait.** Each pair of gaps between clicks becomes one random bit. The device collects 512, checking as it goes that they look like real decay.
3. **Write down your words.** They appear only on the device's own screen. Then wipe it.

| Collecting | Your phrase | Make a few |
|:---:|:---:|:---:|
| <img src="images/collecting.jpg" width="250" alt="Collection screen showing 288 of 512 bits"> | <img src="images/words.jpg" width="250" alt="Screen showing the first four words of a phrase"> | <img src="images/collection.jpg" width="250" alt="Five Entropy32 Plus boards in printed cases beside a Geiger counter"> |

## Pick a board

| [**Entropy32**](entropy32/README.md) | [**Entropy32 Plus**](entropy32_plus/README.md) | [**Recorder**](recorder/README.md) |
|:---:|:---:|:---:|
| <img src="entropy32/images/entropy32.png" width="250" alt="Entropy32 through-hole board"> | <img src="entropy32_plus/images/entropy32.png" width="250" alt="Entropy32 Plus surface-mount board"> | <img src="recorder/images/entropy32_recorder.png" width="250" alt="Entropy32 Recorder board"> |
| **Solder it yourself.** Through-hole parts and a 16×2 LCD. | **Have it assembled.** Surface-mount parts, an OLED and a 3D-printed case. | **Test the randomness.** Logs every click for analysis. Doesn't make seeds. |
| [Build](entropy32/README.md#building-it-yourself) · [Manual](entropy32/MANUAL.md) | [Build](entropy32_plus/README.md#building-it-yourself) · [Manual](entropy32_plus/MANUAL.md) | [Build and use](recorder/README.md) |

Both seed generators run the same [core code](core/entropy32_core.h).

## Is it really random?

Don't take our word for it: the raw data is [in this repo](evidence/), and you can check it yourself.

In a 23-day test of one setup, NIST's SP 800-90B tool estimated about **0.83 bits of entropy per raw bit**. At that rate, the 512 bits collected hold about 424 bits of entropy, and a 24-word phrase needs 256.

That's one Geiger counter and one source, not a certification. The sample was also one bit short of the size NIST asks for, and the restart tests haven't been run. See the [full results and limits](entropy32_plus/README.md#health-tests-and-entropy-assessment).

## Before you use it for real money

> [!WARNING]
> This is a hobby project and hasn't been independently audited. Review the code, test your own entropy source, and don't trust significant funds to this or any other seed generator without an independent audit.

## Get involved

Built one, found a bug or want to change something? See [CONTRIBUTING.md](CONTRIBUTING.md). For security problems, see [SECURITY.md](SECURITY.md).

Firmware and software are [MIT](LICENSE) licensed. Hardware is [CERN-OHL-S v2](LICENSE-HARDWARE).
