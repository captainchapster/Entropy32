// Minimal stand-in for the Arduino AVR core, just enough to compile
// core/entropy32_core.cpp and core/sha256.cpp on a desktop for the host
// tests in tests/run_host_tests.py. Time is driven by the test harness.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>    // the AVR core makes sprintf/snprintf available to sketches

#define PROGMEM
#define pgm_read_byte(p)  (*(const uint8_t*)(p))
#define pgm_read_dword(p) (*(const uint32_t*)(p))
#define memcpy_P memcpy

#define INPUT  0x0
#define LOW    0x0
#define HIGH   0x1
#define RISING 3

extern uint32_t shim_micros;   // set by the harness before each geigerISR() call
extern uint32_t shim_millis;

inline uint32_t micros() { return shim_micros; }
inline uint32_t millis() { return shim_millis; }
inline void delay(unsigned long) {}
inline void pinMode(uint8_t, uint8_t) {}
inline int digitalRead(uint8_t) { return HIGH; }   // buttons released
inline uint8_t digitalPinToInterrupt(uint8_t pin) { return pin == 2 ? 0 : 255; }
inline void attachInterrupt(uint8_t, void (*)(), int) {}
inline void noInterrupts() {}
inline void interrupts() {}
