/*
 * entropy32_core.cpp - see entropy32_core.h. THE ONLY COPY TO EDIT IS
 * core/entropy32_core.cpp in the repository root; tools/sync_core.py
 * copies it into each seed generator's firmware folder.
 *
 * Everything below the "moved verbatim" markers was moved unchanged from
 * the Entropy32 and Entropy32 Plus sketches, where it had been duplicated
 * line for line. The only edits are generatePhrase() taking the seed
 * length as a parameter instead of reading the sketch's selectedLength,
 * and comments reworded to fit both boards.
 */
#include "entropy32_core.h"

// ===== CPM globals (moved verbatim from the sketches) =====
// ---------------- CPM tracking ----------------
volatile uint32_t totalPulseCount = 0; // all raw pulses seen by the ISR, unfiltered by MIN_INTERVAL_US

uint16_t cpmSecondBuckets[CPM_WINDOW_SECONDS] = {0};
uint8_t  cpmBucketIdx        = 0;
uint32_t cpmRollingSum       = 0;  // sum of the last <=60 one-second buckets
uint32_t cpmLastPulseSnapshot = 0;
unsigned long cpmLastTickMs  = 0;
uint8_t  cpmSecondsElapsed   = 0;  // caps at CPM_WINDOW_SECONDS; used to scale early readings


// ===== entropy globals + health tests (moved verbatim from the sketches) =====
// ---------------- Entropy collection ----------------

volatile uint8_t  entropyPool[RAW_POOL_BITS / 8]; // bit-packed raw pool
volatile uint16_t poolBitIndex   = 0;
volatile uint32_t lastPulseMicros = 0;   // micros() is 32-bit; uint32_t keeps host tests exact
// Non-overlapping pairing state: each interval feeds exactly one
// comparison, so the first interval of a pair is held here until the
// second arrives, then both are discarded (tie or not) before the next
// pair starts. This is what keeps adjacent output bits from sharing an
// input interval - see the "Entropy method" note at the top of this file.
volatile uint32_t firstInterval = 0;
volatile bool haveFirstInterval = false;

// ---------------- Entropy health tests ----------------
// The two continuous minimal health tests from NIST SP 800-90B 4.4.1
// (Repetition Count Test) and 4.4.2 (Adaptive Proportion Test), run on
// every raw comparison bit before it reaches entropyPool. They exist to
// catch a stuck/degraded noise source (dead sensor, jammed comparator,
// stuck-high/low input) at runtime, not to certify entropy quality - that
// still requires the offline SP 800-90B estimation described under
// "Health tests and entropy assessment" in the README.
//
// Cutoffs assume a claimed per-bit min-entropy H = 1 (i.e. "does this
// still look like a fair coin flip") and a false-positive probability
// alpha = 2^-20, the NIST-recommended default. H = 1 is stricter than the
// ~0.828 assessed for the reference build (see the Entropy32 Plus README),
// so both tests trip earlier, not later, than cutoffs derived from the
// assessed value would.
//   RCT cutoff  C = 1 + ceil(-log2(alpha) / H) = 1 + 20 = 21
//   APT cutoff, window W = 512: the smallest C for which
//   P(Binomial(W-1, 1/2) >= C-1) <= 2^-20, computed exactly from the
//   binomial tail, is C = 311 (actual false-alarm rate ~2^-20.2 per
//   window). An earlier revision used 328 from a normal approximation
//   with the wrong z (6.36 instead of ~4.76), which made the test less
//   sensitive (false-alarm rate ~2^-33) than this comment claimed.
//   SP 800-90B suggests W = 1024 for binary sources, but the raw pool is
//   only 512 bits: a 1024-bit window could never reach its cutoff (~589)
//   before the first seed is generated. W = 512 keeps the test able to
//   fire within a single pool.

volatile uint8_t  lastBitValue     = 0;
volatile uint8_t  rctRunLength     = 0;
volatile uint8_t  aptReferenceBit  = 0;
volatile uint16_t aptMatchCount    = 0;
volatile uint16_t aptWindowCount   = 0;
volatile bool     healthTestFailed = false;

// Updates both health tests with one raw comparison bit. Called from
// geigerISR() for every bit, independent of whether entropyPool is full,
// so the source is monitored continuously rather than only while
// collecting. Sets healthTestFailed and never clears it - loop() halts
// the device on the next check, matching the existing boot-time KAT /
// wordlist halt behavior; a power cycle is required to resume.
void runHealthChecks(uint8_t bit) {
  // Repetition Count Test: too many identical bits in a row.
  if (bit == lastBitValue) {
    rctRunLength++;
    if (rctRunLength >= RCT_CUTOFF) healthTestFailed = true;
  } else {
    rctRunLength = 1;
    lastBitValue = bit;
  }

  // Adaptive Proportion Test: one value recurring too often within a
  // window of APT_WINDOW consecutive bits.
  if (aptWindowCount == 0) {
    aptReferenceBit = bit;
    aptMatchCount = 1;
  } else if (bit == aptReferenceBit) {
    aptMatchCount++;
    if (aptMatchCount >= APT_CUTOFF) healthTestFailed = true;
  }
  aptWindowCount++;
  if (aptWindowCount >= APT_WINDOW) aptWindowCount = 0; // start next window
}

// Spread test: are the intervals irregular enough to be radioactive decay?
// The RCT and APT only see output bits, and evenly spaced pulses (mains
// hum, an oscillating comparator) can give perfectly balanced ones: an
// ideal 60 Hz input yields 101010... from micros() rounding alone. This is
// an additional, source-specific test of the kind SP 800-90B 4.3 asks for.
//
// A pair is "wide" if one interval is at least 4x the other. For decay
// that has probability 2/5 at any count rate; detector dead time d lowers
// it to 2/5 * exp(-3d/m), m being the mean interval minus d. For evenly
// spaced pulses it is ~0. Fewer than SPREAD_CUTOFF wide pairs in a window
// of SPREAD_WINDOW pairs fails.
//
// The cutoff is the largest C with P(Binomial(128, p) < C) <= 2^-20 at
// p = 0.261, i.e. 10,000 CPM with a 750 us dead time. At lower rates false
// alarms are far rarer still (~1e-15 per window at 61 CPM). Well above
// 10,000 CPM dead time really does even out the pulses, and the test may
// halt a genuine source: move the source further away.
//
// Called for every pair, including ties, so windows fill even when the
// input is too regular to emit bits. A 512-bit pool needs at least 512
// pairs, so at least three whole windows are always judged within it.
// Not a tamper test: an irregular artificial signal passes.
void runSpreadCheck(uint32_t a, uint32_t b) {
  static uint8_t pairs = 0; // touched only from geigerISR()
  static uint8_t wide  = 0;
  if ((a >> 2) >= b || (b >> 2) >= a) wide++; // shift, not 4*x: can't overflow
  if (++pairs >= SPREAD_WINDOW) {
    if (wide < SPREAD_CUTOFF) healthTestFailed = true;
    pairs = 0;
    wide  = 0;
  }
}

// ===== geigerISR (moved verbatim from the sketches) =====
void geigerISR() {
  totalPulseCount++;
  uint32_t now = micros();
  if (lastPulseMicros != 0) {
    uint32_t interval = now - lastPulseMicros; // wraps correctly across micros() overflow
    if (interval >= MIN_INTERVAL_US) {
      if (!haveFirstInterval) {
        firstInterval = interval;
        haveFirstInterval = true;
      } else {
        runSpreadCheck(firstInterval, interval);
        if (interval != firstInterval) {
          uint8_t bit = (interval > firstInterval) ? 1 : 0;
          runHealthChecks(bit);
          if (poolBitIndex < RAW_POOL_BITS) {
            uint16_t byteIdx   = poolBitIndex >> 3;
            uint8_t  bitOffset = poolBitIndex & 0x07;
            if (bit) entropyPool[byteIdx] |=  (1 << bitOffset);
            else     entropyPool[byteIdx] &= ~(1 << bitOffset);
            poolBitIndex++;
          }
        }
        // Whether or not a bit was emitted, both intervals of this pair
        // are now spent - start the next pair fresh rather than sliding
        // forward by one interval (that sliding is the overlap this
        // scheme exists to avoid).
        haveFirstInterval = false;
      }
      lastPulseMicros = now;
    }
  } else {
    lastPulseMicros = now;
  }
}

// ===== buttons + menu input (moved verbatim from the sketches) =====
// ---------------- Buttons (polled, debounced) ----------------
Button backBtn = { BACK_PIN, HIGH, 0 };
Button fwdBtn  = { FWD_PIN,  HIGH, 0 };

bool buttonPressed(Button &b) {
  bool reading = digitalRead(b.pin);
  bool pressed = false;

  if (reading != b.lastState &&
      (millis() - b.lastChange) > DEBOUNCE_MS) {

    b.lastChange = millis();

    if (reading == LOW)
      pressed = true;

    b.lastState = reading;
  }

  return pressed;
}

// Blocks until both nav buttons are physically released (plus one
// debounce interval to let contact bounce settle) before the caller
// switches into STATE_SHOW_WORD. That state's page navigation is
// driven by buttonPressed()/fwdBtn/backBtn, which is separate debounce
// state from the raw digitalRead() combo-detection in readMenuAction().
// Without this wait, a button still held down at the exact moment of
// the state switch (very common right after a BACK+FWD combo press, or
// a held BACK press) looks to buttonPressed() like a brand-new press,
// silently skipping the first word (or page of words) of the seed.
void waitForNavButtonsReleased() {
  while (digitalRead(BACK_PIN) == LOW || digitalRead(FWD_PIN) == LOW) {
    delay(5);
  }
  delay(DEBOUNCE_MS);
}

// ---------------- Menu buttons ----------------
//
// BACK alone   = previous
// FWD alone    = next
// BACK + FWD   = select




bool menuComboPending = false;
bool menuComboHandled = false;
bool menuNavHandled = false;
bool menuFirstWasBack = false;
unsigned long menuFirstPressMs = 0;

MenuAction readMenuAction() {

  bool backDown = (digitalRead(BACK_PIN) == LOW);
  bool fwdDown  = (digitalRead(FWD_PIN)  == LOW);

  // Both buttons pressed = SELECT
  if (backDown && fwdDown) {
    if (!menuComboHandled) {
      menuComboHandled = true;
      return MENU_SELECT;
    }
    return MENU_NONE;
  }

  // Wait for both buttons to be released after SELECT
  if (menuComboHandled) {
    if (!backDown && !fwdDown) {
      menuComboHandled = false;
    }
    return MENU_NONE;
  }

  // A button is currently held down.
  // Don't generate another action until it is released.
  if (backDown || fwdDown) {
    if (!menuComboPending && !menuNavHandled) {
      menuComboPending = true;
      menuFirstWasBack = backDown;
      menuFirstPressMs = millis();
    }

    // Single button held long enough = one navigation action.
    if (menuComboPending && millis() - menuFirstPressMs >= COMBO_WINDOW_MS) {
      menuComboPending = false;
      menuNavHandled = true;
      return menuFirstWasBack ? MENU_BACK : MENU_FWD;
    }

    return MENU_NONE;
  }

  // Both released.
  menuComboPending = false;
  menuNavHandled = false;

  return MENU_NONE;
}

// ===== KAT vectors (moved verbatim from the sketches) =====
// ---------------- SHA-256 boot self-test ----------------
// Known-answer test vector: SHA-256("abc")
// Independently verifiable, e.g.:
//   echo -n "abc" | openssl dgst -sha256
//   python3 -c "import hashlib; print(hashlib.sha256(b'abc').hexdigest())"
const uint8_t KAT_INPUT[3] PROGMEM = { 'a', 'b', 'c' };
const uint8_t KAT_EXPECTED[32] PROGMEM = {
  0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
  0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
  0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
  0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad
};

// ===== CPM window functions (moved verbatim from the sketches) =====
// Rolls the pulse count into a 60-second sliding window, called once per
// second. During the first 60s after boot the window isn't full yet, so
// we scale the observed rate up proportionally rather than under-report
// (e.g. 5 counts in the first 5 seconds reads as ~60 CPM, not ~5 CPM).
void updateCPMWindow() {
  if (millis() - cpmLastTickMs < 1000) return;
  cpmLastTickMs += 1000;

  noInterrupts();
  uint32_t currentTotal = totalPulseCount;
  interrupts();

  uint32_t deltaThisSecond = currentTotal - cpmLastPulseSnapshot;
  cpmLastPulseSnapshot = currentTotal;

  cpmRollingSum -= cpmSecondBuckets[cpmBucketIdx];
  cpmSecondBuckets[cpmBucketIdx] = (deltaThisSecond > 65535UL) ? 65535 : (uint16_t)deltaThisSecond;
  cpmRollingSum += cpmSecondBuckets[cpmBucketIdx];

  cpmBucketIdx = (cpmBucketIdx + 1) % CPM_WINDOW_SECONDS;

  if (cpmSecondsElapsed < CPM_WINDOW_SECONDS) cpmSecondsElapsed++;
}

uint32_t getCurrentCPM() {
  if (cpmSecondsElapsed == 0) return 0;
  if (cpmSecondsElapsed < CPM_WINDOW_SECONDS) {
    return (cpmRollingSum * CPM_WINDOW_SECONDS) / cpmSecondsElapsed; // extrapolate partial window
  }
  return cpmRollingSum; // full 60s of data = directly CPM
}

// Formats CPM with K/M/G suffixes so the value can never overrun a fixed-
// width display field, regardless of count rate. Max output is 6 chars + null
// (e.g. "12.3K", "4.2G") — uint32_t itself tops out around 4.29 billion,
// so the G tier alone covers the entire representable range.
void formatCPM(uint32_t cpm, char* out) {
  const char* suffix = "";
  uint32_t divisor = 1;
  if (cpm >= 1000000000UL)      { suffix = "G"; divisor = 1000000000UL; }
  else if (cpm >= 1000000UL)    { suffix = "M"; divisor = 1000000UL; }
  else if (cpm >= 1000UL)       { suffix = "K"; divisor = 1000UL; }

  if (divisor == 1) {
    sprintf(out, "%lu", (unsigned long)cpm); // 0-999, no suffix, max 3 chars
    return;
  }

  uint32_t whole = cpm / divisor;
  if (whole >= 100) {
    // 3-digit whole + suffix = 4 chars; adding a decimal here would hit 6, so we drop it.
    sprintf(out, "%lu%s", (unsigned long)whole, suffix);
  } else {
    // Up to "99.9K" = 5 chars, exactly fits the field.
    uint32_t frac = ((cpm % divisor) * 10) / divisor;
    sprintf(out, "%lu.%lu%s", (unsigned long)whole, (unsigned long)frac, suffix);
  }
}

// ===== generatePhrase (moved verbatim from the sketches) =====
// ---------------- Entropy conditioning + BIP39 generation ----------------
void generatePhrase(uint8_t seedWords) {
  // Snapshot the pool with interrupts disabled so the ISR can't
  // modify it mid-copy.
  noInterrupts();
  uint8_t poolCopy[RAW_POOL_BITS / 8];
  memcpy(poolCopy, (const void*)entropyPool, sizeof(poolCopy));
  memset((void*)entropyPool, 0, sizeof(entropyPool));
  interrupts();

  // Step 1: whiten/condition the raw pool via SHA-256.
  SHA256 sha;
  sha.update(poolCopy, sizeof(poolCopy));
  uint8_t conditioned[32];
  sha.finalize(conditioned);

  uint8_t entropyLenBytes = (seedWords == 24) ? 32 : 16; // 256 or 128 bits
  uint8_t entropyBytes[32];
  memcpy(entropyBytes, conditioned, entropyLenBytes);

  // Step 2: BIP39 checksum = first (ENT/32) bits of SHA256(entropy).
  SHA256 sha2;
  sha2.update(entropyBytes, entropyLenBytes);
  uint8_t checksumHash[32];
  sha2.finalize(checksumHash);

  uint8_t checksumBits = (entropyLenBytes * 8) / 32; // 4 bits (12w) or 8 bits (24w)

  // Step 3: concat entropy bits + checksum bits, split into 11-bit
  // word indices per the BIP39 spec.
  wordCount = (entropyLenBytes * 8 + checksumBits) / 11;

  for (uint8_t w = 0; w < wordCount; w++) {
    uint16_t idx = 0;
    for (uint8_t b = 0; b < 11; b++) {
      uint16_t bitPos = (uint16_t)w * 11 + b;
      bool bitVal;
      if (bitPos < (uint16_t)entropyLenBytes * 8) {
        bitVal = (entropyBytes[bitPos / 8] >> (7 - (bitPos % 8))) & 1;
      } else {
        uint16_t cbit = bitPos - (uint16_t)entropyLenBytes * 8;
        bitVal = (checksumHash[cbit / 8] >> (7 - (cbit % 8))) & 1;
      }
      idx = (idx << 1) | (bitVal ? 1 : 0);
    }
    wordIndices[w] = idx;
  }

  // Wipe sensitive buffers we no longer need in RAM. secureZero() rather
  // than memset(): these locals are never read again, so the compiler
  // treats a memset() of them as a dead store and deletes it (confirmed in
  // the avr-gcc 7.3 -Os -flto build). The two SHA256 objects wipe their
  // own state and buffered input in finalize().
  secureZero(entropyBytes, sizeof(entropyBytes));
  secureZero(checksumHash, sizeof(checksumHash));
  secureZero(poolCopy, sizeof(poolCopy));
  secureZero(conditioned, sizeof(conditioned));
}
// ===== Lifecycle helpers (previously inline in each sketch) =====
uint8_t  wordCount = 0;
uint16_t wordIndices[24];

void entropyCoreBegin() {
  pinMode(GEIGER_PIN, INPUT);
  pinMode(BACK_PIN, INPUT);  // external 10k pull-up on both boards
  pinMode(FWD_PIN, INPUT);
  attachInterrupt(digitalPinToInterrupt(GEIGER_PIN), geigerISR, RISING);
}

// Starts a fresh CPM window from "now". The sketches used to read
// totalPulseCount here without masking interrupts; a 32-bit read is four
// separate loads on AVR, so it is now taken the same way updateCPMWindow()
// takes it.
void resetCPMBaseline() {
  cpmLastTickMs = millis();
  noInterrupts();
  cpmLastPulseSnapshot = totalPulseCount;
  interrupts();
}

bool sha256SelfTestPasses(uint8_t digest[32]) {
  uint8_t katInputRam[3];
  memcpy_P(katInputRam, KAT_INPUT, sizeof(katInputRam));

  SHA256 sha;
  sha.update(katInputRam, sizeof(katInputRam));
  sha.finalize(digest);

  for (uint8_t i = 0; i < 32; i++) {
    if (digest[i] != pgm_read_byte(&KAT_EXPECTED[i])) return false;
  }
  return true;
}

// Clears the generated seed from RAM once the user has explicitly
// confirmed they're done copying it down, and restarts entropy collection
// so the device is ready to generate a fresh seed. The sketch resets its
// own display position (page / word counter).
void wipeSeedAndRestart() {
  secureZero(wordIndices, sizeof(wordIndices));
  wordCount    = 0;
  poolBitIndex = 0;
  resetCPMBaseline();
}
