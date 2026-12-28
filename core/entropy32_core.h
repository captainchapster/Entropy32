/*
 * entropy32_core.h - shared entropy capture, health tests, input handling
 * and BIP39 derivation for the Entropy32 seed generators.
 * ---------------------------------------------------------------------
 * THE ONLY COPY TO EDIT IS core/entropy32_core.h in the repository root.
 * The Arduino IDE only compiles files inside a sketch's own folder, so
 * tools/sync_core.py copies the core/ files into each seed generator's
 * firmware folder (entropy32/firmware/entropy32/ and
 * entropy32_plus/firmware/entropy32_plus/). Edit core/, run
 * `python tools/sync_core.py`, and commit the copies. CI fails if any
 * copy differs from core/.
 *
 * Used by both seed generators, which share pins and this logic and
 * differ only in their display code:
 *   - Entropy32       (DIP board, 16x2 LCD)
 *   - Entropy32 Plus  (SMD board, 0.91" OLED)
 *
 * Hardware (both boards):
 *   - ATmega328P, 16 MHz external crystal
 *   - Processed Geiger pulses (post-LM393) on D2 (INT0)
 *   - Back button  -> D4 (active LOW, external 10k pull-up R3)
 *   - Forward button -> D5 (active LOW, external 10k pull-up R6)
 *
 * Entropy method:
 *   1. Capture inter-arrival time between successive Geiger pulses.
 *   2. Compare intervals in non-overlapping pairs (T1,T2) -> bit,
 *      (T3,T4) -> bit, (T5,T6) -> bit, etc:
 *        second longer  -> bit 1
 *        second shorter -> bit 0
 *        equal          -> pair discarded (extremely rare at microsecond
 *                           resolution)
 *      Each interval feeds exactly one comparison. An earlier revision
 *      compared every interval to the one before it (T2 vs T1, then T3
 *      vs T2, ...), which reuses each interval in two consecutive
 *      comparisons and correlates adjacent output bits even when the
 *      underlying intervals are IID (credit: Cosmographer / BHRIGU,
 *      https://www.bhrigu.io, for identifying this). Non-overlapping
 *      pairing costs half the raw bit rate but removes that artifact.
 *   3. Run each comparison-bit through two continuous online health
 *      tests (NIST SP 800-90B 4.4.1/4.4.2 minimal tests, see
 *      runHealthChecks()) before it's added to the pool. A third test,
 *      runSpreadCheck(), looks at the interval pairs themselves and trips
 *      if they are too evenly spaced to be radioactive decay (mains hum,
 *      an oscillating input). Each sketch's haltIfHealthTestFailed()
 *      halts rather than generate a seed if any of them trips at any
 *      point before generation.
 *   4. Collect a raw pool of comparison-bits (RAW_POOL_BITS).
 *   5. Whiten/condition the raw pool with SHA-256 to remove any
 *      residual structure (dead-time correlation, count-rate drift, etc).
 *   6. Follow the standard BIP39 process on the conditioned entropy:
 *      compute checksum = first ENT/32 bits of SHA256(entropy),
 *      append it, split into 11-bit chunks, and store the 11-bit word
 *      indices in wordIndices[] for the sketch to look up and display.
 */
#ifndef ENTROPY32_CORE_H
#define ENTROPY32_CORE_H

#include <Arduino.h>
#include "sha256.h"

// ---------------- Pin assignments ----------------
#define GEIGER_PIN 2   // INT0 - processed pulse edge from LM393
#define BACK_PIN   4
#define FWD_PIN    5

// ---------------- CPM tracking ----------------
#define CPM_WINDOW_SECONDS 60

// ---------------- Entropy collection ----------------
#define RAW_POOL_BITS    512     // raw comparison-bits collected before offering the menu
#define MIN_INTERVAL_US  200     // reject intervals shorter than this (debounce/glitch guard)

// ---------------- Entropy health tests ----------------
// Cutoffs and their derivation are documented next to runHealthChecks()
// and runSpreadCheck() in entropy32_core.cpp.
#define RCT_CUTOFF   21
#define APT_WINDOW   512
#define APT_CUTOFF   311
#define SPREAD_WINDOW 128   // interval pairs per window
#define SPREAD_CUTOFF 12    // fewer "wide" pairs than this in a window = fail

// ---------------- Buttons and menu input ----------------
#define DEBOUNCE_MS 30
#define COMBO_WINDOW_MS 150

struct Button {
  uint8_t pin;
  bool lastState;
  unsigned long lastChange;
};

enum MenuAction {
  MENU_NONE,
  MENU_BACK,
  MENU_FWD,
  MENU_SELECT
};

// ---------------- State shared with the sketches ----------------
extern volatile uint32_t totalPulseCount;
extern volatile uint8_t  entropyPool[RAW_POOL_BITS / 8];
extern volatile uint16_t poolBitIndex;
extern volatile bool     healthTestFailed;

extern Button backBtn;
extern Button fwdBtn;

extern uint8_t  wordCount;        // 12 or 24 after generatePhrase(), 0 otherwise
extern uint16_t wordIndices[24];  // BIP39 word indices (0-2047), in phrase order

// ---------------- Functions ----------------
// Pin modes and the Geiger interrupt. Call first thing in setup().
void entropyCoreBegin();

// Interrupt handler and the health tests it runs on every bit / every pair.
void geigerISR();
void runHealthChecks(uint8_t bit);
void runSpreadCheck(uint32_t a, uint32_t b);

// Rolling 60-second CPM window.
void resetCPMBaseline();
void updateCPMWindow();
uint32_t getCurrentCPM();
void formatCPM(uint32_t cpm, char* out);

// Buttons: debounced single presses, and BACK / FWD / BACK+FWD menu actions.
bool buttonPressed(Button &b);
void waitForNavButtonsReleased();
MenuAction readMenuAction();

// SHA-256 known-answer test (SHA-256("abc")). Writes the digest computed by
// this build so the sketch can show a fingerprint; returns true if it matches.
bool sha256SelfTestPasses(uint8_t digest[32]);

// Conditions the full raw pool and fills wordIndices[]/wordCount with a
// seedWords-word (12 or 24) BIP39 phrase. Wipes its working buffers.
void generatePhrase(uint8_t seedWords);

// Wipes the phrase from RAM and restarts entropy collection.
void wipeSeedAndRestart();

#endif
