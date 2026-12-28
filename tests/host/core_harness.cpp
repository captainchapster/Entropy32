// Drives the real core/entropy32_core.cpp and core/sha256.cpp on a desktop.
// Built and run by tests/run_host_tests.py; not part of any firmware.
//
//   core_harness kat
//       prints PASS if sha256SelfTestPasses(), else FAIL
//   core_harness sha <hex>
//       prints SHA-256(<hex bytes>) using core SHA256 with split updates
//   core_harness bip39 <128 hex chars = 64-byte raw pool> <12|24>
//       loads the pool, calls generatePhrase(), prints the word indices,
//       then "pool_wiped=1" if generatePhrase() zeroed entropyPool
//   core_harness bits <raw_edges.csv> <out.bin>
//       feeds every raw_timer_ticks value to geigerISR() as micros(),
//       draining the pool whenever it fills, and writes every comparison
//       bit the firmware produced to out.bin (one 0x00/0x01 byte per bit).
//       Prints "bits=<n>", "first_health_trip=<bit index|none>" (-1 if it
//       tripped before any bit was produced) and "trip_edges=<list|none>":
//       every edge index at which a health test tripped. The harness clears
//       the firmware's latched flag after each trip so later ones show too.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "entropy32_core.h"

uint32_t shim_micros = 0;
uint32_t shim_millis = 0;

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static size_t parse_hex(const char* hex, uint8_t* out, size_t cap) {
  size_t n = strlen(hex);
  if (n % 2 || n / 2 > cap) { fprintf(stderr, "bad hex length\n"); exit(2); }
  for (size_t i = 0; i < n / 2; i++) {
    int hi = hexval(hex[2 * i]), lo = hexval(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) { fprintf(stderr, "bad hex digit\n"); exit(2); }
    out[i] = (uint8_t)(hi * 16 + lo);
  }
  return n / 2;
}

static int cmd_kat() {
  uint8_t digest[32];
  puts(sha256SelfTestPasses(digest) ? "PASS" : "FAIL");
  return 0;
}

static int cmd_sha(const char* hex) {
  static uint8_t buf[4096];
  size_t n = parse_hex(hex, buf, sizeof(buf));
  SHA256 sha;                      // split the input to exercise buffering
  size_t cut = n / 3;
  sha.update(buf, cut);
  sha.update(buf + cut, n - cut);
  uint8_t d[32];
  sha.finalize(d);
  for (int i = 0; i < 32; i++) printf("%02x", d[i]);
  printf("\n");
  return 0;
}

static int cmd_bip39(const char* hex, int words) {
  uint8_t pool[RAW_POOL_BITS / 8];
  if (parse_hex(hex, pool, sizeof(pool)) != sizeof(pool)) {
    fprintf(stderr, "pool must be %u bytes\n", (unsigned)sizeof(pool));
    return 2;
  }
  memcpy((void*)entropyPool, pool, sizeof(pool));
  poolBitIndex = RAW_POOL_BITS;
  generatePhrase((uint8_t)words);
  for (uint8_t i = 0; i < wordCount; i++) printf("%u ", wordIndices[i]);
  printf("\n");
  bool wiped = true;
  for (size_t i = 0; i < sizeof(pool); i++) if (entropyPool[i]) wiped = false;
  printf("pool_wiped=%d\n", wiped ? 1 : 0);
  return 0;
}

static int cmd_bits(const char* csv_path, const char* out_path) {
  FILE* in = fopen(csv_path, "r");
  FILE* out = fopen(out_path, "wb");
  if (!in || !out) { perror("open"); return 2; }

  char line[256];
  if (!fgets(line, sizeof(line), in)) { fprintf(stderr, "empty csv\n"); return 2; }
  if (!strstr(line, "raw_timer_ticks")) { fprintf(stderr, "unexpected header\n"); return 2; }

  unsigned long long total_bits = 0;
  long long first_trip = 0;
  bool tripped = false;
  unsigned long long edge = 0;
  FILE* trips = tmpfile();
  if (!trips) { perror("tmpfile"); return 2; }
  while (fgets(line, sizeof(line), in)) {
    // edge_index,raw_timer_ticks,monotonic_timestamp_us
    char* comma = strchr(line, ',');
    if (!comma) continue;
    shim_micros = (uint32_t)strtoul(comma + 1, NULL, 10);
    geigerISR();

    if (healthTestFailed) {
      if (!tripped) first_trip = (long long)(total_bits + poolBitIndex) - 1;  // the bit that tripped it
      fprintf(trips, "%s%llu", tripped ? "," : "", edge);
      tripped = true;
      healthTestFailed = false;
    }
    edge++;
    if (poolBitIndex >= RAW_POOL_BITS) {   // drain before the next edge
      for (uint16_t i = 0; i < RAW_POOL_BITS; i++) fputc((entropyPool[i >> 3] >> (i & 7)) & 1, out);
      total_bits += RAW_POOL_BITS;
      poolBitIndex = 0;
    }
  }
  for (uint16_t i = 0; i < poolBitIndex; i++) fputc((entropyPool[i >> 3] >> (i & 7)) & 1, out);
  total_bits += poolBitIndex;

  fclose(in);
  fclose(out);
  printf("bits=%llu\n", total_bits);
  if (!tripped) {
    printf("first_health_trip=none\ntrip_edges=none\n");
  } else {
    printf("first_health_trip=%lld\ntrip_edges=", first_trip);
    rewind(trips);
    for (int c; (c = fgetc(trips)) != EOF; ) putchar(c);
    printf("\n");
  }
  fclose(trips);
  return 0;
}

int main(int argc, char** argv) {
  if (argc >= 2 && !strcmp(argv[1], "kat")) return cmd_kat();
  if (argc == 3 && !strcmp(argv[1], "sha")) return cmd_sha(argv[2]);
  if (argc == 4 && !strcmp(argv[1], "bip39")) return cmd_bip39(argv[2], atoi(argv[3]));
  if (argc == 4 && !strcmp(argv[1], "bits")) return cmd_bits(argv[2], argv[3]);
  fprintf(stderr, "usage: see the comment at the top of core_harness.cpp\n");
  return 2;
}
