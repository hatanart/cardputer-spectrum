// The band, and turning captures at a few tunings into one row of pixels. No ESP code in here.
#pragma once
#include <stdint.h>

#define PIXELS   240
#define F_LO     2399.0f            // left edge of the screen, MHz
#define MHZ_PX   0.4f               // so the right edge is 2495 MHz
#define TUNINGS  5
#define LO(t)    (2413 + 17 * (t))

#define NFFT     1024
#define CAPTURE  (4 * NFFT)         // samples per capture

void spectrum_init(void);
void spectrum_clear(void);                          // start a tuning
void spectrum_add(const uint32_t *iq);              // one capture of it
void spectrum_place(int tuning, float *db);         // fill in the pixels nearest to its LO

// In-place FFT of NFFT complex values, natural order. The caller of this module provides it.
void fft(float *iq);
