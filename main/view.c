#include "view.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "font5x7.h"
#include "spectrum.h"

// Top to bottom: channel numbers, spectrum, waterfall, status line
#define SPEC_Y   9
#define SPEC_H   50
#define FALL_Y   (SPEC_Y + SPEC_H + 1)
#define ROWS     (126 - FALL_Y)
#define STATUS_Y 128
#define BASELINE_SWEEPS 20

#define RGB(r, g, b) __builtin_bswap16(((r) >> 3) << 11 | ((g) >> 2) << 5 | (b) >> 3)
#define BLACK  0
#define GREY   RGB(170, 170, 170)
#define YELLOW RGB(255, 210, 60)
#define LIVE   RGB(70, 170, 255)
#define UNDER  RGB(14, 48, 84)

uint16_t fb[W * H] __attribute__((aligned(4)));     // sent by DMA

static uint16_t inferno[256];
static float live[W], peak[W], base[W];
static uint8_t fall[ROWS][W];                   // half dB steps, a ring; `newest` is the top row
static int newest, filled;
static uint8_t collect[BASELINE_SWEEPS][W];
static int collected;
static enum { RAW, COLLECTING, RELATIVE } mode;
static int channels;
static float fall_lo, fall_hi, spec_lo, spec_hi;    // display ranges in dB

static uint8_t to_byte(float db)
{
    return db <= 0 ? 0 : db >= 127 ? 254 : (uint8_t)(db * 2 + 0.5f);
}

void view_reset_peaks(void)
{
    for (int x = 0; x < W; x++)
        peak[x] = -1000;
}

static void restart(void)
{
    view_reset_peaks();
    filled = 0;
}

void view_init(void)
{
    static const uint8_t stops[5][3] = {
        {0, 0, 4}, {87, 16, 110}, {188, 55, 84}, {249, 142, 9}, {252, 255, 164}};
    for (int i = 0; i < 256; i++) {
        int s = i * 4 / 256, t = i * 4 - s * 256, c[3];
        for (int j = 0; j < 3; j++)
            c[j] = stops[s][j] + (stops[s + 1][j] - stops[s][j]) * t / 256;
        inferno[i] = RGB(c[0], c[1], c[2]);
    }
    restart();
}

void view_next_channels(void) { channels = (channels + 1) % 4; }

void view_baseline(void)
{
    if (mode == RELATIVE)
        restart();
    mode = mode == RAW ? COLLECTING : RAW;
    collected = 0;
}

static int by_value(const void *a, const void *b) { return *(const uint8_t *)a - *(const uint8_t *)b; }

static void baseline_sweep(const float *db)
{
    for (int x = 0; x < W; x++)
        collect[collected][x] = to_byte(db[x]);
    if (++collected < BASELINE_SWEEPS)
        return;
    for (int x = 0; x < W; x++) {               // the median ignores passing bursts
        uint8_t v[BASELINE_SWEEPS];
        for (int i = 0; i < BASELINE_SWEEPS; i++)
            v[i] = collect[i][x];
        qsort(v, BASELINE_SWEEPS, 1, by_value);
        base[x] = v[BASELINE_SWEEPS / 2] / 2.0f;
    }
    mode = RELATIVE;
    restart();
}

// The value below which this share of the newest `rows` waterfall rows lies
static float percentile(int rows, float share)
{
    int count[256] = {0}, left = rows * W * share, v = 0;
    for (int r = 0; r < rows; r++)
        for (int x = 0; x < W; x++)
            count[fall[(newest + r) % ROWS][x]]++;
    while (v < 255 && (left -= count[v]) >= 0)
        v++;
    return v / 2.0f;
}

void view_sweep(const float *db)
{
    if (mode == COLLECTING)
        baseline_sweep(db);
    newest = (newest + ROWS - 1) % ROWS;
    for (int x = 0; x < W; x++) {
        live[x] = mode == RELATIVE ? db[x] - base[x] + 40 : db[x];
        peak[x] = fmaxf(peak[x], live[x]);
        fall[newest][x] = to_byte(live[x]);
    }
    bool first = !filled;
    if (filled < ROWS)
        filled++;

    float top = 0;
    for (int x = 0; x < W; x++)
        top = fmaxf(top, peak[x]);
    float lo = percentile(filled, 0.05f), hi = fmaxf(percentile(filled, 0.995f), lo + 12);
    float slo = lo - 3, shi = fmaxf(top + 3, slo + 20);
    float a = first ? 1 : 0.2f;                 // follow smoothly, or the colours flicker
    fall_lo += a * (lo - fall_lo);
    fall_hi += a * (hi - fall_hi);
    spec_lo += a * (slo - spec_lo);
    spec_hi += a * (shi - spec_hi);
}

static int text(int x, int y, uint16_t color, const char *s)
{
    for (; *s; s++, x += 6)
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 7; j++)
                if (font5x7[(*s - ' ') & 63][i] >> j & 1 && x + i >= 0 && x + i < W)
                    fb[(y + j) * W + x + i] = color;
    return x;
}

static void channel(int number, float mhz, uint16_t color, uint16_t line)
{
    char s[12];
    int n = snprintf(s, sizeof s, "%d", number), x = (mhz - F_LO) / MHZ_PX;
    int left = x - (6 * n - 1) / 2;
    text(left < 0 ? 0 : left, 0, color, s);
    for (int y = SPEC_Y; y < SPEC_Y + SPEC_H; y += 2)
        fb[y * W + x] = line;
}

// Neighbouring numbers alternate in brightness: they are only a pixel or two apart.
static void draw_channels(void)
{
    if (channels == 0) {
        for (int c = 1; c <= 14; c++)
            channel(c, c == 14 ? 2484 : 2407 + 5 * c, c % 2 ? RGB(255, 255, 255) : RGB(130, 130, 130),
                    RGB(70, 70, 70));
    } else if (channels == 1) {
        for (int c = 11; c <= 26; c++)
            channel(c, 2405 + 5 * (c - 11), c % 2 ? RGB(150, 255, 170) : RGB(50, 140, 75),
                    RGB(30, 80, 40));
    } else if (channels == 3) {
        for (int f = 2400; f <= 2490; f += 10)
            fb[(SPEC_Y - 1) * W + (int)((f - F_LO) / MHZ_PX)] = GREY;
        for (int f = 2400; f <= 2480; f += 20)
            channel(f, f, GREY, RGB(70, 70, 70));
    } else {
        for (int f = 2402; f <= 2480; f += 2)   // a tick per channel, numbers for advertising
            fb[(SPEC_Y - 1) * W + (int)((f - F_LO) / MHZ_PX)] = LIVE;
        channel(37, 2402, LIVE, RGB(30, 60, 110));
        channel(38, 2426, LIVE, RGB(30, 60, 110));
        channel(39, 2480, LIVE, RGB(30, 60, 110));
    }
}

static int spec_y(float db)
{
    int y = SPEC_Y + SPEC_H - 1 - (int)((db - spec_lo) * (SPEC_H - 1) / (spec_hi - spec_lo));
    return y < SPEC_Y ? SPEC_Y : y > SPEC_Y + SPEC_H - 1 ? SPEC_Y + SPEC_H - 1 : y;
}

static void trace(const float *db, uint16_t color)
{
    for (int x = 0, before = spec_y(db[0]); x < W; x++) {
        int y = spec_y(db[x]), to = before;
        before = y;
        do
            fb[y * W + x] = color;
        while (y != to && (y += to > y ? 1 : -1) != to);
    }
}

void view_draw(const char *right)
{
    memset(fb, 0, sizeof fb);
    if (filled) {
        for (int x = 0; x < W; x++)
            for (int y = spec_y(live[x]); y < SPEC_Y + SPEC_H; y++)
                fb[y * W + x] = UNDER;
        draw_channels();
        trace(peak, YELLOW);
        trace(live, LIVE);

        uint16_t color[256];
        for (int v = 0; v < 256; v++) {
            int i = (v / 2.0f - fall_lo) * 255 / (fall_hi - fall_lo);
            color[v] = inferno[i < 0 ? 0 : i > 255 ? 255 : i];
        }
        for (int r = 0; r < filled; r++)
            for (int x = 0; x < W; x++)
                fb[(FALL_Y + r) * W + x] = color[fall[(newest + r) % ROWS][x]];

        int best = 0;
        for (int x = 1; x < W; x++)
            if (peak[x] > peak[best])
                best = x;
        char s[24];
        snprintf(s, sizeof s, "PEAK %.1f", F_LO + (best + 0.5f) * MHZ_PX);
        int end = text(0, STATUS_Y, YELLOW, s);
        if (mode != RAW)
            end = text(end + 6, STATUS_Y, GREY, mode == COLLECTING ? "WAIT" : "BASE");

        // which channel numbers these are, in the middle of the free space and in their colour
        static const char *const names[] = {"WI-FI", "ZIGBEE", "BLE", "MHZ"};
        static const uint16_t colors[] = {RGB(255, 255, 255), RGB(150, 255, 170), LIVE, GREY};
        int space = W + 1 - 6 * (int)strlen(right) - end;
        text(end + (space - 6 * (int)strlen(names[channels])) / 2, STATUS_Y, colors[channels],
             names[channels]);
    }
    text(W + 1 - 6 * (int)strlen(right), STATUS_Y, GREY, right);
}
