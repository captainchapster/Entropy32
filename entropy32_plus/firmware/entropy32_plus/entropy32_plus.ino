/*
 * Entropy32 Plus - "The Universe Bifurcator"
 * ---------------------------------------------------------
 * Geiger-pulse based TRNG -> BIP39 seed phrase generator
 *
 * Hardware: see core/entropy32_core.h for the ATmega328P, Geiger input
 * and button pins shared with the other seed generator. This board adds:
 *   - 0.91" 128x32 OLED (SSD1306) via I2C (SDA=A4, SCL=A5)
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
 * Required libraries:
 *   - U8g2 (olikraus) - only the U8x8 text-mode API is used. U8x8 talks
 *     directly to the display a character cell at a time with no RAM
 *     framebuffer and a compact built-in font, unlike Adafruit_GFX +
 *     Adafruit_SSD1306 (which pull in a full graphics stack - shape
 *     drawing, a 512-byte framebuffer, and unrelated SPI-TFT code paths
 *     the linker can't strip because of virtual dispatch). That combo
 *     alone doesn't fit in the ATmega328P's 32KB flash next to the rest
 *     of this sketch. Install "U8g2" via the Arduino IDE Library Manager.
 *
 * Required companion files (same sketch folder):
 *   - entropy32_core.h/.cpp, sha256.h/.cpp  (copies of core/, kept
 *     identical by tools/sync_core.py - edit core/, not these)
 *   - bip39_wordlist.h        (generate with this board's tools/generate_wordlist.py)
 */

#include <Wire.h>
#include <U8x8lib.h>
#include <ctype.h>
#include "entropy32_core.h"   // pins, entropy capture, health tests, BIP39 derivation
#include "bip39_wordlist.h"
#include "logo_bitmap.h"

// ---------------- OLED ----------------
// 0.91" SSD1306 modules are almost always 128x32 pixels, giving a 16
// column x 4 row text grid with U8x8's 8px-wide font tiles. Common I2C
// addresses are 0x3C or 0x3D - run an I2C scanner sketch once if the
// display doesn't init, and adjust OLED_ADDR below.
#define OLED_ADDR    0x3C
#define OLED_COLS    16
#define OLED_ROWS    4

U8X8_SSD1306_128X32_UNIVISION_HW_I2C lcd(U8X8_PIN_NONE);

// Halts (power cycle required) if either health test has tripped. Called
// on every pass while collecting, on every pass of the seed-length menu
// (the ISR keeps testing bits after the pool fills, and a run that trips
// there may have started inside the pool), and once more immediately
// before generatePhrase(). Not called once words are on screen: bits
// arriving after generation can't affect a seed that already exists, and
// halting mid-transcription would only cost the user that seed.
void haltIfHealthTestFailed() {
  if (!healthTestFailed) return;
  drawStatusLine("HEALTH TEST FAIL");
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
// wordCount and wordIndices[] (the generated phrase) live in entropy32_core.

// Seed words are shown WORDS_PER_PAGE at a time (one page fills the whole
// screen) instead of one word per screen, so a 24-word seed takes 6
// button presses to read instead of 24.
#define WORDS_PER_PAGE 4
uint8_t currentPage = 0;

uint8_t totalPages() {
  return (wordCount + WORDS_PER_PAGE - 1) / WORDS_PER_PAGE;
}

// Looks up word `index` (0-2047) from the packed BIP39_WORDLIST_BLOB and
// copies it (plain ASCII, null-terminated) into `out`. The blob has no
// index -> offset table (that alone would cost 4KB of flash we don't
// have), so this walks null-terminated words from the start of the blob.
// Called at most WORDS_PER_PAGE times per screen draw and 24 times per
// generated phrase, so the O(index) scan cost is negligible.
void getWordAtIndex(uint16_t index, char* out, uint8_t outSize) {
  const char* p = BIP39_WORDLIST_BLOB;
  while (index > 0) {
    while (pgm_read_byte(p) != 0) p++;
    p++;
    index--;
  }
  uint8_t i = 0;
  uint8_t c;
  while ((c = pgm_read_byte(p)) != 0 && i < outSize - 1) {
    out[i++] = c;
    p++;
  }
  out[i] = '\0';
}

// Runs the KAT and halts on failure (infinite loop, does not return)
// with a FAIL screen. On success, briefly shows PASS + a short hash
// fingerprint before continuing into normal operation.
void runSHA256SelfTest() {
  drawStatusLine("TESTING SHA-256");
  delay(1000);

  uint8_t digest[32];
  if (sha256SelfTestPasses(digest)) {
    // Show first 4 hex bytes of the digest as a quick visual
    // fingerprint the user can cross-check against the published
    // vector (ba7816bf...) if they want extra confidence.
    char line[15];
    strcpy(line, "PASS  ");
    for (uint8_t i = 0; i < 4; i++) {
      char hex[3];
      const char* hexDigits = "0123456789ABCDEF";
      hex[0] = hexDigits[(digest[i] >> 4) & 0x0F];
      hex[1] = hexDigits[digest[i] & 0x0F];
      hex[2] = '\0';
      strcat(line, hex);
    }
    drawStatusLine(line);
    delay(1800);
  } else {
    // Do not proceed. A broken conditioning step must never silently
    // feed into seed generation.
    drawStatusLine("FAIL - HALTED");
    while (true) {
      // halt indefinitely; user must power-cycle after investigating
      delay(1000);
    }
  }
}

// Verifies every word in BIP39_WORDLIST_BLOB fits in wordBuf (see
// drawWordScreen()). Halts on boot if a regenerated/modified wordlist
// ever contains an oversized entry, rather than silently overflowing
// the stack later.
void runWordlistLengthCheck() {
  drawStatusLine("CHECK WORDLIST");
  delay(1000);
  const char* p = BIP39_WORDLIST_BLOB;
  for (uint16_t i = 0; i < BIP39_WORD_COUNT; i++) {
    uint8_t len = 0;
    uint8_t c;
    while ((c = pgm_read_byte(p++)) != 0) len++;
    if (len > BIP39_MAX_WORD_LEN) {
      drawStatusLine("WORDLIST ERROR!");
      while (true) { delay(1000); } // halt - do not proceed to entropy collection
    }
  }
  drawStatusLine("PASS");
  delay(1800);
}

// Blits LOGO_BITMAP (128x24, SSD1306 page-column format - the top 3 of
// the display's 4 text rows) straight to the panel via drawTile(),
// bypassing the font system entirely. drawTile() reads its source from
// RAM (it just memcpy's into the I2C send buffer), so each 16-tile page
// row is staged through rowBuf rather than handing it a PROGMEM pointer
// directly, which on AVR would copy raw flash addresses instead of the
// flash contents. Row 3 is left untouched for drawStatusLine().
void drawLogoScreen() {
  uint8_t rowBuf[16 * 8]; // one page row: 16 tiles wide x 8 bytes/tile
  for (uint8_t page = 0; page < 3; page++) {
    memcpy_P(rowBuf, &LOGO_BITMAP[page * sizeof(rowBuf)], sizeof(rowBuf));
    lcd.drawTile(0, page, 16, rowBuf);
  }
}

// Draws one line of boot status text in the row beneath the logo,
// space-padded to the full column width so a shorter message can't
// leave stale characters from a longer previous one.
void drawStatusLine(const char* text) {
  char line[OLED_COLS + 1];
  uint8_t i = 0;
  for (; i < OLED_COLS && text[i] != '\0'; i++) line[i] = text[i];
  for (; i < OLED_COLS; i++) line[i] = ' ';
  line[OLED_COLS] = '\0';
  lcd.drawString(0, 3, line);
}

// ---------------- Setup ----------------
void setup() {
  entropyCoreBegin(); // pin modes + Geiger interrupt

  // Confirm the display actually acks on the bus before handing off to
  // U8x8 (whose begin() has no failure path of its own) - a seed device
  // that silently can't show its output is worse than one that halts.
  Wire.begin();
  Wire.beginTransmission(OLED_ADDR);
  if (Wire.endTransmission() != 0) {
    while (true) { delay(1000); }
  }

  lcd.setI2CAddress(OLED_ADDR << 1);
  lcd.begin();
  // begin() powers the panel on with whatever was left in GDDRAM, and the
  // draw below is a second full-frame write on top of that - back to
  // back, that's the double flash on boot. Hold the panel off until the
  // first real frame is drawn, then power on once.
  lcd.setPowerSave(1);
  lcd.setFlipMode(1); // display is mounted upside-down in the enclosure
  lcd.setFont(u8x8_font_5x7_r);
  drawLogoScreen();
  drawStatusLine("BOOTING...");
  lcd.setPowerSave(0);
  delay(600);

  runSHA256SelfTest(); // halts here if the SHA-256 implementation is broken
  runWordlistLengthCheck(); // halts here if bip39_wordlist.h has an oversized entry

  lcd.clear();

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
        currentPage = 0;
        drawWordScreen();
      }

      break;
    }

    case STATE_SHOW_WORD:
      if (buttonPressed(fwdBtn)) {
        if (currentPage < totalPages() - 1) {
          currentPage++;
          drawWordScreen();
        } else {
          state = STATE_DONE;
          drawDoneScreen();
        }
      }
      if (buttonPressed(backBtn)) {
        if (currentPage > 0) {
          currentPage--;
          drawWordScreen();
        }
      }
      break;

    case STATE_DONE: {
      MenuAction action = readMenuAction();

      if (action == MENU_BACK) {
        waitForNavButtonsReleased();
        state = STATE_SHOW_WORD;
        currentPage = totalPages() - 1;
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
        lcd.drawString(0, 0, "ENTROPY32");
        lcd.drawString(0, 2, "COLLECTING...");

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

// Renders an ASCII progress bar exactly OLED_COLS wide, e.g.
// "[#######-------]", by filling PROGRESS_BAR_WIDTH segments in
// proportion to current/maxVal. `out` must be at least OLED_COLS+1 bytes.
#define PROGRESS_BAR_WIDTH (OLED_COLS - 2) // 2 cols spent on the brackets
void buildProgressBar(uint16_t current, uint16_t maxVal, char* out) {
  uint8_t filled = (uint8_t)(((uint32_t)current * PROGRESS_BAR_WIDTH) / maxVal);
  if (filled > PROGRESS_BAR_WIDTH) filled = PROGRESS_BAR_WIDTH;

  out[0] = '[';
  uint8_t i;
  for (i = 0; i < filled; i++) out[1 + i] = '#';
  for (; i < PROGRESS_BAR_WIDTH; i++) out[1 + i] = '-';
  out[1 + PROGRESS_BAR_WIDTH] = ']';
  out[2 + PROGRESS_BAR_WIDTH] = '\0';
}

// Formats a duration for the "time left" estimate. Caps at "99H+" rather
// than letting an absurdly weak/absent source (near-zero CPM) overflow
// the field with a multi-day estimate.
void formatDuration(uint32_t totalSeconds, char* out, size_t outSize) {
  if (totalSeconds >= 359999UL) { // >= 99h59m59s
    snprintf(out, outSize, "99H+");
    return;
  }
  uint32_t h = totalSeconds / 3600;
  uint32_t m = (totalSeconds % 3600) / 60;
  uint32_t s = totalSeconds % 60;
  if (h > 0)      snprintf(out, outSize, "%luH%02luM", h, m);
  else if (m > 0) snprintf(out, outSize, "%luM%02luS", m, s);
  else            snprintf(out, outSize, "%luS", s);
}

void updateCollectingScreen() {
  updateCPMWindow(); // ticks once per second, independent of the 250ms display throttle below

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

    uint32_t cpm = getCurrentCPM();
    char cpmStr[6];
    formatCPM(cpm, cpmStr);

    char lineBuf[OLED_COLS + 1];
    snprintf(lineBuf, sizeof(lineBuf), "LB: %c CPM: %-5.5s", lastBitChar, cpmStr);
    lcd.drawString(0, 0, lineBuf);

    buildProgressBar(idx, RAW_POOL_BITS, lineBuf);
    lcd.drawString(0, 1, lineBuf);

    snprintf(lineBuf, sizeof(lineBuf), "BITS: %u/%u   ", idx, RAW_POOL_BITS);
    lcd.drawString(0, 2, lineBuf);

    // ETA assumes accepted-bit rate roughly tracks half the pulse rate
    // (CPM), since geigerISR() now spends two intervals (~two pulses) per
    // output bit under non-overlapping pairing - see the "Entropy method"
    // note at the top of this file. Shown as "--" until the CPM window
    // has any data yet, or if CPM is genuinely zero (no pulses -> no
    // progress possible).
    char etaLine[OLED_COLS + 1];
    if (cpm == 0) {
      snprintf(etaLine, sizeof(etaLine), "EST: %-10s", "--");
    } else {
      uint16_t remainingBits = RAW_POOL_BITS - idx;
      uint32_t etaSeconds = ((uint32_t)remainingBits * 2UL * 60UL) / cpm;
      char durBuf[12];
      formatDuration(etaSeconds, durBuf, sizeof(durBuf));
      snprintf(etaLine, sizeof(etaLine), "EST: %-10s", durBuf);
    }
    lcd.drawString(0, 3, etaLine);
  }
}

void drawMenuScreen() {
  lcd.clear();
  lcd.drawString(0, 0, "SEED LENGTH:");
  char lineBuf[OLED_COLS + 1];
  snprintf(lineBuf, sizeof(lineBuf), "%u", selectedLength);
  lcd.drawString(0, 2, lineBuf);
}

// Shows up to WORDS_PER_PAGE words per screen, each prefixed with its
// 1-based position in the phrase (e.g. "01 ABANDON") so the current
// page/position is always legible without a separate header line.
// Words are uppercased for display only (the wordlist itself, and any
// index lookups against it, stay lowercase/canonical BIP39) since the
// 0.91" panel's small font makes lowercase ascenders/descenders easy to
// misread when transcribing a seed phrase by hand.
void drawWordScreen() {
  lcd.clear();
  char wordBuf[BIP39_MAX_WORD_LEN + 1];
  char lineBuf[OLED_COLS + 1];

  for (uint8_t row = 0; row < WORDS_PER_PAGE; row++) {
    uint8_t pos = currentPage * WORDS_PER_PAGE + row;
    if (pos >= wordCount) break;

    getWordAtIndex(wordIndices[pos], wordBuf, sizeof(wordBuf));
    for (uint8_t i = 0; wordBuf[i] != '\0'; i++) {
      wordBuf[i] = toupper((unsigned char)wordBuf[i]);
    }
    snprintf(lineBuf, sizeof(lineBuf), "%2u %s", pos + 1, wordBuf);
    lcd.drawString(0, row, lineBuf);
  }

  // Both buffers held seed words in plain text.
  secureZero(wordBuf, sizeof(wordBuf));
  secureZero(lineBuf, sizeof(lineBuf));
}

void drawDoneScreen() {
  lcd.clear();
  lcd.drawString(0, 0, "SEED COMPLETE.");
  lcd.drawString(0, 2, "BACK+FWD=WIPE");
}

void drawWipeConfirmScreen() {
  lcd.clear();
  lcd.drawString(0, 0, "WIPE SEED NOW?");
  lcd.drawString(0, 2, "BACK+FWD=CONFIRM");
}

// Clears the generated seed from RAM (see wipeSeedAndRestart() in
// entropy32_core) and resets this sketch's page position, once the user
// has explicitly confirmed they're done copying it down.
void wipeSeed() {
  wipeSeedAndRestart();
  currentPage = 0;
}
