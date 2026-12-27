/*
 * Entropy32 - "The Universe Bifurcator"
 * ---------------------------------------------------------
 * Geiger-pulse based TRNG -> BIP39 seed phrase generator
 *
 * Hardware: see core/entropy32_core.h for the ATmega328P, Geiger input
 * and button pins shared with the other seed generator. This board adds:
 *   - 16x2 LCD via I2C backpack (SDA=A4, SCL=A5)
 *
 * Entropy method: see the description at the top of
 * core/entropy32_core.h. Pulse capture, the health tests, SHA-256
 * conditioning and BIP39 derivation live there; this sketch holds the
 * display, the menu state machine and the wordlist lookup.
 *
 * IMPORTANT / CAVEAT:
 *   This is a hobbyist/prototype entropy source. Before trusting output
 *   from this device for a seed that will secure real funds:
 *     - Log raw inter-arrival times over a long run and evaluate them
 *       with the NIST SP 800-90B non-IID min-entropy estimators (not
 *       just SP 800-22 pass/fail randomness tests) to confirm the raw
 *       pool has genuinely enough min-entropy for what you're claiming.
 *     - Consider mixing this source with a second, independently-
 *       assessed entropy source (e.g. an avalanche-noise TRNG or dice
 *       rolls) before finalizing a seed for anything holding real value.
 *     - Never transcribe a generated phrase for real funds directly off
 *       a device you haven't independently audited end-to-end.
 *
 * Required library:
 *   - LiquidCrystal_I2C (e.g. by johnrickman / Frank de Brabander)
 *     Install via Arduino IDE Library Manager.
 *
 * Required companion files (same sketch folder):
 *   - entropy32_core.h/.cpp, sha256.h/.cpp  (copies of core/, kept
 *     identical by tools/sync_core.py - edit core/, not these)
 *   - bip39_wordlist.h        (generate with this board's tools/generate_wordlist.py)
 */

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ctype.h>
#include "entropy32_core.h"   // pins, entropy capture, health tests, BIP39 derivation
#include "bip39_wordlist.h"

// ---------------- LCD ----------------
// Common addresses are 0x27 or 0x3F - run an I2C scanner sketch once
// if the display doesn't init, and adjust here.
LiquidCrystal_I2C lcd(0x27, 16, 2);

// Halts (power cycle required) if either health test has tripped. Called
// on every pass while collecting, on every pass of the seed-length menu
// (the ISR keeps testing bits after the pool fills, and a run that trips
// there may have started inside the pool), and once more immediately
// before generatePhrase(). Not called once words are on screen: bits
// arriving after generation can't affect a seed that already exists, and
// halting mid-transcription would only cost the user that seed.
void haltIfHealthTestFailed() {
  if (!healthTestFailed) return;
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Health test:");
  lcd.setCursor(0, 1);
  lcd.print("FAIL - HALTED");
  while (true) { delay(1000); } // halt - power cycle to retry
}

// ---------------- App state machine ----------------
enum AppState {
  STATE_COLLECTING,
  STATE_MENU_LENGTH,
  STATE_SHOW_WORD,
  STATE_DONE,
  STATE_WIPE_CONFIRM
};
AppState state = STATE_COLLECTING;

uint8_t  selectedLength  = 12;   // toggled between 12 / 24 in the menu
uint8_t  currentWordPos  = 0;
// wordCount and wordIndices[] (the generated phrase) live in entropy32_core.

// ---------------- SHA-256 boot self-test ----------------
// Runs the KAT and halts on failure (infinite loop, does not return)
// with a FAIL screen. On success, briefly shows PASS + a short hash
// fingerprint before continuing into normal operation.
void runSHA256SelfTest() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("SHA-256 self-");
  lcd.setCursor(0, 1);
  lcd.print("test running...");

  uint8_t digest[32];
  bool pass = sha256SelfTestPasses(digest);

  lcd.clear();
  if (pass) {
    lcd.setCursor(0, 0);
    lcd.print("SHA-256 test:");
    lcd.setCursor(0, 1);
    lcd.print("PASS  ");
    // Show first 4 hex bytes of the digest as a quick visual
    // fingerprint the user can cross-check against the published
    // vector (ba7816bf...) if they want extra confidence.
    for (uint8_t i = 0; i < 4; i++) {
      char hex[3];
      sprintf(hex, "%02x", digest[i]);
      lcd.print(hex);
    }
    delay(1800);
  } else {
    // Do not proceed. A broken conditioning step must never silently
    // feed into seed generation.
    lcd.setCursor(0, 0);
    lcd.print("SHA-256 test:");
    lcd.setCursor(0, 1);
    lcd.print("FAIL - HALTED");
    while (true) {
      // halt indefinitely; user must power-cycle after investigating
      delay(1000);
    }
  }
}

// Verifies every word in BIP39_WORDLIST fits in wordBuf (see drawWordScreen()).
// Halts on boot if a regenerated/modified wordlist ever contains an
// oversized entry, rather than silently overflowing the stack later.
void runWordlistLengthCheck() {
  const uint8_t MAX_WORD_LEN = 9; // must match wordBuf[10] - 1, in drawWordScreen()
  for (uint16_t i = 0; i < 2048; i++) {
    char wordBuf[MAX_WORD_LEN + 2]; // +1 slack so an overlong word still shows as overlong, not corrupts this buffer
    strncpy_P(wordBuf, (PGM_P)pgm_read_word(&(BIP39_WORDLIST[i])), sizeof(wordBuf) - 1);
    wordBuf[sizeof(wordBuf) - 1] = '\0';
    if (strlen(wordBuf) > MAX_WORD_LEN) {
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Wordlist error:");
      lcd.setCursor(0, 1);
      lcd.print("word too long");
      while (true) { delay(1000); } // halt - do not proceed to entropy collection
    }
  }
}

// ---------------- Setup ----------------
void setup() {
  entropyCoreBegin(); // pin modes + Geiger interrupt

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Entropy32");
  lcd.setCursor(0, 1);
  lcd.print("Booting...");
  delay(600);

  runSHA256SelfTest(); // halts here if the SHA-256 implementation is broken
  runWordlistLengthCheck(); // halts here if bip39_wordlist.h has an oversized entry

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Entropy32");
  lcd.setCursor(0, 1);
  lcd.print("Collecting...");

  resetCPMBaseline();
}

// ---------------- Main loop ----------------
void loop() {
  switch (state) {

    case STATE_COLLECTING:
      updateCollectingScreen();
      // Checked here rather than inside the ISR (which only sets the
      // flag) so a failing source halts before its output ever reaches
      // generatePhrase() - see runHealthChecks().
      haltIfHealthTestFailed();
      if (poolBitIndex >= RAW_POOL_BITS) {
        state = STATE_MENU_LENGTH;
        drawMenuScreen();
      }
      break;

    case STATE_MENU_LENGTH: {
      haltIfHealthTestFailed();
      MenuAction action = readMenuAction();

      if (action == MENU_BACK) {
        selectedLength = (selectedLength == 12) ? 24 : 12;
        drawMenuScreen();

      } else if (action == MENU_FWD) {
        selectedLength = (selectedLength == 12) ? 24 : 12;
        drawMenuScreen();

      } else if (action == MENU_SELECT) {
        waitForNavButtonsReleased();
        haltIfHealthTestFailed(); // last check: bits kept arriving while waiting
        generatePhrase(selectedLength);
        state = STATE_SHOW_WORD;
        currentWordPos = 0;
        drawWordScreen();
      }

      break;
    }

    case STATE_SHOW_WORD:
      if (buttonPressed(fwdBtn)) {
        if (currentWordPos < wordCount - 1) {
          currentWordPos++;
          drawWordScreen();
        } else {
          state = STATE_DONE;
          drawDoneScreen();
        }
      }
      if (buttonPressed(backBtn)) {
        if (currentWordPos > 0) {
          currentWordPos--;
          drawWordScreen();
        }
      }
      break;

    case STATE_DONE: {
      MenuAction action = readMenuAction();

      if (action == MENU_BACK) {
        waitForNavButtonsReleased();
        state = STATE_SHOW_WORD;
        currentWordPos = wordCount - 1;
        drawWordScreen();

      } else if (action == MENU_SELECT) {
        state = STATE_WIPE_CONFIRM;
        drawWipeConfirmScreen();
      }

      break;
    }

    case STATE_WIPE_CONFIRM: {
      MenuAction action = readMenuAction();

      if (action == MENU_SELECT) {
        wipeSeed();
        state = STATE_COLLECTING;
        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("Entropy32");
        lcd.setCursor(0, 1);
        lcd.print("Collecting...");

      } else if (action == MENU_BACK || action == MENU_FWD) {
        // Any single-button press cancels back to the done screen
        // rather than the wipe.
        state = STATE_DONE;
        drawDoneScreen();
      }

      break;
    }
  }
}

// ---------------- Screens ----------------
unsigned long lastCollectDraw = 0;

void updateCollectingScreen() {
  updateCPMWindow(); // ticks once per second, independent of the 250ms LCD throttle below

  if (millis() - lastCollectDraw > 250) {
    lastCollectDraw = millis();

    noInterrupts();
    uint16_t idx = poolBitIndex;
    uint8_t byteSnapshot = (idx > 0) ? entropyPool[(idx - 1) >> 3] : 0;
    interrupts();

    char lastBitChar = '-';
    if (idx > 0) {
      lastBitChar = ((byteSnapshot >> ((idx - 1) & 0x07)) & 1) ? '1' : '0';
    }

    char cpmStr[6];
    formatCPM(getCurrentCPM(), cpmStr);

    char lineBuf[17];
    snprintf(lineBuf, sizeof(lineBuf), "LB: %c CPM: %-5.5s", lastBitChar, cpmStr);
    lcd.setCursor(0, 0);
    lcd.print(lineBuf);

    lcd.setCursor(0, 1);
    lcd.print("Bits: ");
    lcd.print(poolBitIndex);
    lcd.print("/");
    lcd.print(RAW_POOL_BITS);
    lcd.print("   ");
  }
}

void drawMenuScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Seed length:");
  lcd.setCursor(0, 1);
  lcd.print(selectedLength);
}

void drawWordScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Word ");
  lcd.print(currentWordPos + 1);
  lcd.print("/");
  lcd.print(wordCount);
  lcd.setCursor(0, 1);
  char wordBuf[10];
  strcpy_P(wordBuf, (PGM_P)pgm_read_word(&(BIP39_WORDLIST[wordIndices[currentWordPos]])));
  // Uppercased for display only (the wordlist itself, and any index
  // lookups against it, stay lowercase/canonical BIP39) since the small
  // LCD font makes lowercase ascenders/descenders easy to misread when
  // transcribing a seed phrase by hand.
  for (uint8_t i = 0; wordBuf[i] != '\0'; i++) {
    wordBuf[i] = toupper((unsigned char)wordBuf[i]);
  }
  lcd.print(wordBuf);
  secureZero(wordBuf, sizeof(wordBuf)); // held a seed word in plain text
}

void drawDoneScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Seed complete.");
  lcd.setCursor(0, 1);
  lcd.print("BACK+FWD=wipe");
}

void drawWipeConfirmScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Wipe seed now?");
  lcd.setCursor(0, 1);
  lcd.print("BACK+FWD=confirm");
}

// Clears the generated seed from RAM (see wipeSeedAndRestart() in
// entropy32_core) and resets this sketch's word position, once the user
// has explicitly confirmed they're done copying it down.
void wipeSeed() {
  wipeSeedAndRestart();
  currentWordPos = 0;
}
