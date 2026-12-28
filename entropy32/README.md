# Entropy32

![Assembled PCB](images/entropy32.png)

**Entropy32** (aka *The Universe Bifurcator*) is a dedicated Bitcoin seed phrase generator that uses radioactive decay as its entropy source. It's completely open source and designed to be simple, auditable, and buildable by anyone with readily available components.

## Why radioactive decay?

Pseudo-random number generators are deterministic — given the same seed, they always produce the same output. True randomness for something as consequential as a Bitcoin wallet's seed phrase should come from a physical process nobody can predict or manipulate. Radioactive decay is quantum-mechanically random: the timing of individual decay events is fundamentally unpredictable, making it an ideal entropy source for generating cryptographic secrets.

## How it works

1. A Geiger counter detects decay events from a radioactive source (or background) and outputs a pulse via a 3.5mm audio jack.
![GMC-320S Geiger Pulse](images/raw0.png)
2. An LM393 comparator IC then takes the 0-1.5V pulse and compares it to a bias of ~0.5V via a voltage divider such that if V>0.5V we get HIGH else LOW.
![GMC-320S Geiger Pulse](images/lm3930.png)
3. The timing between events is captured and compared in non-overlapping pairs (each inter-arrival time feeds exactly one comparison, so adjacent output bits never share an input interval). Each resulting bit passes two continuous NIST SP 800-90B health tests (Repetition Count Test and Adaptive Proportion Test), and a third test checks that the pulse spacing looks like decay rather than electrical hum, before it's fed through SHA-256 conditioning to whiten the raw entropy and remove any bias — if any test trips, the device halts rather than generating a seed from a degraded source.
4. The conditioned entropy is mapped to words from the standard BIP39 English wordlist.
5. A simple button-driven, state-machine UI walks you through generating and displaying your seed phrase — entirely offline, with no wireless connectivity, no persistent storage of the seed, and no software dependencies beyond the device itself.

## Hardware

- Custom PCB built around an [ATmega328P microcontroller](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf), designed in [KiCad](https://www.kicad.org/)
- Geiger counter module as the entropy source (currently designed to take the 3.5mm output of the [GQ Electronics GMC-320S](https://www.gqelectronicsllc.com/comersus/store/comersus_viewItem.asp?idProduct=5787))
- [LM393 comparator IC](https://www.ti.com/product/LM393)
- Push-button interface for on-device operation
- Serveral common passives i.e. resistors, capacitors, and LEDs
- 7805 voltage regulator 
- 16MHZ crystal oscillator
- 16x2 LCD display with I2C adaptor
- PJ320E 3.5mm audio jack
- DC barrel jack
- header pins

<p align="center">
  <img src="images/atmega328p.png" alt="ATmega328P" height="200">
  <img src="images/GMC-320S_350.png" alt="GMC-320S Geiger counter" height="200">
</p>

## Repository contents

This board lives in the `entropy32/` folder of the [Entropy32 repository](../README.md), alongside the SMD board (Entropy32 Plus) and the Recorder. Paths below are relative to `entropy32/`.

| File | Purpose |
|---|---|
| `firmware/entropy32/entropy32.ino` | Main firmware — LCD screens, menu state machine and wordlist lookup |
| `firmware/entropy32/entropy32_core.h` / `.cpp` | Entropy capture, health tests, button input and BIP39 derivation, shared with Entropy32 Plus. A copy of [`core/`](../core/) — edit `core/`, not this copy |
| `firmware/entropy32/sha256.h` / `.cpp` | SHA-256 used to condition raw entropy (also a copy of `core/`) |
| `firmware/entropy32/bip39_wordlist.h` | BIP39 English wordlist, compiled into firmware |
| `tools/generate_wordlist.py` | Regenerates `bip39_wordlist.h` from [`core/bip39_english.txt`](../core/bip39_english.txt) |
| `MANUAL.md` | [User manual](MANUAL.md): controls, screens and troubleshooting |
| `KiCad/...` | Schematics, PCB and fabrication files |

## Building it yourself

![Entropy32 schematic](images/schematic.svg)

Open `firmware/entropy32/entropy32.ino` in the Arduino IDE, install the **LiquidCrystal I2C** library (Frank de Brabander), and program the chip as described below. Everything the sketch needs is in that folder: the Arduino IDE only compiles files in the sketch's own folder, which is why it carries copies of the shared `core/` files.

### Connecting the LCD

The LCD needs an I2C backpack, wired to the 4-pin header J2. The LCD's own 16 pads on the PCB aren't connected to anything.

| J2 pin | Signal |
|---|---|
| 1 | SCL |
| 2 | SDA |
| 3 | 5V |
| 4 | GND |

Match the signals by name, not by position: many backpacks use the opposite order (GND, VCC, SDA, SCL).

### First power-up

Do these checks before fitting U1 and U2 if they are in sockets. Use a centre-positive supply of about 9 V. **The input has no reverse-polarity protection.**

1. With the power off, check there is no short between 5V and GND (J2 pins 3 and 4).
2. Power on. The green LED should light, and J2 pin 3 should read about 5 V.
3. U1 pin 2, the comparator threshold, should read about 0.45 V.
4. Power off, fit the chips, and connect a Geiger counter that is switched on. Power on again: U1 pin 1 (the same signal as U2 pin 4) should sit near 0 V and pulse to about 5 V on each count. The pulses are short, so use an oscilloscope or logic probe if you have one. Otherwise, check the CPM on the screen after flashing.

If the firmware runs but the LCD shows no text, adjust the contrast trimmer on the backpack. If that doesn't help, the backpack may use address `0x3F`: change `0x27` in `entropy32.ino` and flash again.

### Programming a bare ATmega328P

The board has no USB-to-serial chip, so it is programmed through the ICSP header, J6. You need an ISP programmer with 5 V logic, such as a USBasp, or a second Arduino running the `ArduinoISP` example.

| J6 pin | Signal | J6 pin | Signal |
|---|---|---|---|
| 1 | MISO | 2 | Not connected |
| 3 | SCK | 4 | MOSI |
| 5 | RESET | 6 | GND |

**Pin 2 is not connected, unlike on a standard ICSP header, so the programmer can't power the board.** Power it from the barrel jack while programming.

1. Connect the programmer and power the board.
2. In the Arduino IDE, select **Arduino Nano** with **ATmega328P (Old Bootloader)**, the profile CI builds with, and pick your programmer under **Tools → Programmer**.
3. Run **Tools → Burn Bootloader**, once per new chip. This sets the fuses for the external 16 MHz crystal (low `0xFF`, high `0xDA`, extended `0xFD`). A chip still on its factory fuses runs from its internal 1 MHz clock, so the display and timing won't work properly.
4. Open `firmware/entropy32/entropy32.ino` and choose **Sketch → Upload Using Programmer**. This replaces the bootloader, which is fine because the board has no serial port to use it.
5. Disconnect the programmer and press RESET. The LCD should show `Entropy32` / `Booting...`, then `PASS  ba7816bf`. The [manual](MANUAL.md) takes over from there.

## Health tests and entropy assessment

The firmware runs the two minimal continuous health tests [NIST SP 800-90B](https://csrc.nist.gov/publications/detail/sp/800-90b/final) requires of a noise source — a Repetition Count Test (cutoff 21) and an Adaptive Proportion Test (512-bit window, cutoff 311), both set for a false-alarm rate of 2⁻²⁰ assuming 1 bit of min-entropy per bit (see `runHealthChecks()` in [`core/entropy32_core.cpp`](../core/entropy32_core.cpp)). If any health test trips at any point before the seed is generated, including while the seed-length menu is open, the device halts instead of generating a seed. Runtime health tests only catch a stuck or badly degraded source. They do not show that the source has enough entropy.

A third test, the **spread test**, covers what those two can't see. Evenly spaced pulses such as mains hum can produce perfectly balanced bits: an ideal 60 Hz input gives `101010…` with no randomness in it. So the firmware also counts interval pairs in which one interval is at least 4× the other. Radioactive decay gives about 40% (39.9% in the 2,000,000-edge capture) and hum gives about 0%. Fewer than 12 in a window of 128 pairs halts the device. The cutoff keeps false alarms below 2⁻²⁰ per window up to 10,000 CPM with a 750 µs dead time. Well above that rate, dead time evens out the pulses and a genuine source may be halted, so move it further away. The test catches regular interference, not a deliberately irregular artificial signal.

The APT cutoff was 328 in an earlier revision. That value came from a normal approximation with the wrong z-score: it gave a false-alarm rate of about 2⁻³³, not the 2⁻²⁰ stated, and so a less sensitive test. 311 is the exact binomial cutoff.

**No SP 800-90B entropy assessment has been run on this board.** The [Entropy32 Plus README](../entropy32_plus/README.md#health-tests-and-entropy-assessment) has one for the same bit derivation (this board now runs the identical code from `core/`), captured with the Entropy32 Recorder from one GMC-320S and source. Its results describe that setup and may not carry over to this board, your tube or your source.

## Disclaimer

This is a hobbyist/educational project. If you use it to generate a real Bitcoin seed phrase, understand the risks: verify the entropy quality yourself, review the code, and never trust a seed-generating device (this one included) with significant funds without independent auditing.

## Licenses

- For firmware/software, see [`MIT LICENSE`](../LICENSE).
- For hardware, see [`CERN-OHL-S v2 LICENSE`](../LICENSE-HARDWARE).