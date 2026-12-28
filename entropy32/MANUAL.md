# Entropy32 (DIP) — User Manual

How to use an assembled, flashed Entropy32 board. To build or program one, see the [README](README.md#building-it-yourself).

## 1. Safety

- **Don't trust any seed-generating device, this one included, with significant funds** without independently auditing its hardware and firmware.
- **Keep the phrase offline.** Write it on paper or stamp it in metal. Don't photograph it, type it into a phone or computer, or read it aloud near a smart speaker.
- **Handle radioactive sources safely and legally.** The device doesn't shield or contain a source.
- **If the device halts on a health test, don't bypass it.** See [Troubleshooting](#6-troubleshooting).

## 2. What you need

- The assembled and flashed board, with its LCD connected
- A DC supply with a centre-positive barrel plug. 9 V is a good choice; the 5 V regulator needs at least about 7 V, and higher voltages make it run hotter. **The input has no reverse-polarity protection**, so check the plug first.
- A Geiger counter with a 3.5 mm pulse output. The board is designed around the GQ Electronics GMC-320S.
- An entropy source. Background radiation works but is slow.
- Pen and paper

## 3. Controls

| Action | What it does |
|---|---|
| **BACK** | Previous word, or change the menu option |
| **FORWARD** | Next word, or change the menu option |
| **BACK + FORWARD together** | Select or confirm |
| **RESET** | Restarts the device. Any collected entropy or phrase on screen is lost |

The green LED shows power. The yellow LED is on the programming clock line and only matters while flashing.

## 4. Generating a phrase

1. **Connect and power on.** Connect the Geiger counter first, then the power supply.
2. **Wait for the self-tests.** The screen shows `Booting...`, then `SHA-256 test:` / `PASS  ba7816bf`. A wordlist check follows; it shows nothing unless it fails.
3. **Collect entropy.** Leave the device alone until it has 512 bits:

   ```
   LB: 1 CPM: 61
   Bits: 312/512
   ```

   `LB` is the last bit collected. `CPM` is counts per minute over the last 60 seconds, and should roughly match your Geiger counter after the first minute. A full pool takes about 1024 ÷ CPM minutes: around 17 minutes at 61 CPM, or about an hour on background radiation.
4. **Choose the length.** At `Seed length:`, press BACK or FORWARD to switch between 12 and 24 words, then press both together to confirm.
5. **Write down the words.** They appear one at a time, numbered (`Word 1/12`) and in capitals. FORWARD shows the next word and BACK the previous one. There is no time limit.
6. **Check what you wrote.** After the last word the screen shows `Seed complete.` Press BACK to go through the words again.
7. **Wipe.** At `Seed complete.`, press both buttons, then press both again at `Wipe seed now?`. Pressing either button alone cancels. The device clears the phrase from memory and starts collecting for a new one. To be thorough, unplug it afterwards.

Before sending funds to a wallet made from the phrase, restore the wallet from your written copy and check that it shows the same addresses.

## 5. Entropy sources

See the [table of typical count rates](../entropy32_plus/README.md#how-long-does-it-take-to-generate-a-seed) in the Entropy32 Plus README; both boards collect entropy the same way. Keep the rate below about 10,000 CPM. Well above that, the Geiger counter's dead time evens out the pulses and the device may halt.

## 6. Troubleshooting

After any halt, press RESET or power cycle to try again.

| What you see | Likely cause | What to do |
|---|---|---|
| No green LED | No power | Check the supply's voltage and polarity |
| Backlight on, but no text or only solid blocks | LCD contrast, wiring or I2C address | Adjust the contrast trimmer on the LCD's I2C backpack, check the four wires, then see [First power-up](README.md#first-power-up) |
| `SHA-256 test:` / `FAIL - HALTED` | Corrupted firmware | Flash the firmware again |
| `Wordlist error:` / `word too long` | Damaged wordlist in the build | Regenerate `bip39_wordlist.h` and flash again |
| `Health test:` / `FAIL - HALTED` | The source looked stuck or biased, or the pulses were too evenly spaced to be decay (electrical hum or interference) | Check the cable, the source and the CPM, then try again. A healthy source trips this only rarely. If it happens again soon after, find the cause before using the device |
| `CPM: 0` | No pulses arriving | Check the 3.5 mm cable and that the Geiger counter is on and counting |
