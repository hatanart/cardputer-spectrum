// Everything on the screen. No ESP code in here.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define W 240
#define H 135

extern uint16_t fb[W * H];          // RGB565, high byte first as the display wants it

void view_init(void);
void view_sweep(const float *db);   // a new sweep of W pixels
void view_draw(const char *right);  // redraw fb; the text goes to the bottom right
void view_reset_peaks(void);
void view_baseline(void);           // record one, or drop the one in use
void view_next_channels(void);      // Wi-Fi, Zigbee, BLE, MHz
