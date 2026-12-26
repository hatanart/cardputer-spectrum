#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GAIN_MAX 82

void radio_init(void);
// Tunes the receiver and sets the gain. False if the gain did not take (hardware AGC is on then).
bool radio_tune(unsigned mhz, unsigned gain);
// Captures n samples at 80 MS/s: I in bits 0-9, -Q in bits 10-19. NULL on failure.
const uint32_t *radio_capture(unsigned n);
// Call after the last capture of a tuning. False if the PHY recalibrated itself meanwhile.
bool radio_done(void);
