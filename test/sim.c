// Runs the spectrum and screen code on a PC with made-up signals, checks that they land on the
// right pixels, and writes screenshots:
//   cc -O2 -Wall -Imain -o /tmp/sim test/sim.c main/spectrum.c main/view.c -lm && /tmp/sim /tmp
#include <complex.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "spectrum.h"
#include "view.h"

void fft(float *iq)
{
    static float complex a[NFFT], tw[NFFT / 2];
    if (!crealf(tw[0]))
        for (int i = 0; i < NFFT / 2; i++) tw[i] = cexpf(-2 * (float)M_PI * I * i / NFFT);
    for (int i = 0; i < NFFT; i++) {
        int r = 0;
        for (int b = 1, t = NFFT / 2; t; b *= 2, t /= 2) if (i & b) r |= t;
        a[r] = iq[2 * i] + I * iq[2 * i + 1];
    }
    for (int n = 2; n <= NFFT; n *= 2)
        for (int i = 0; i < NFFT; i += n)
            for (int k = 0; k < n / 2; k++) {
                float complex t = a[i + k + n / 2] * tw[k * (NFFT / n)];
                a[i + k + n / 2] = a[i + k] - t;
                a[i + k] += t;
            }
    for (int i = 0; i < NFFT; i++) { iq[2 * i] = crealf(a[i]); iq[2 * i + 1] = cimagf(a[i]); }
}

static float rnd(void) { return (rand() / (float)RAND_MAX + rand() / (float)RAND_MAX - 1) * 2.4f; }

typedef struct { float mhz, level; } tone_t;

// Wi-Fi: 52 carriers with new data every 4 us, not equally strong (reflections). Bluetooth: one
// carrier, 1 Mbit/s frequency shift keying.
typedef struct { float mhz, level; bool wifi; } burst_t;

static float complex burst(const burst_t *b, float lo, int i)
{
    static float phase[52];
    static double turn;
    static float shift;
    double t = i / 80.0;
    if (!b->wifi) {
        if (i % 80 == 0) shift = rand() % 2 ? 0.25f : -0.25f;
        turn += (b->mhz - lo + shift) / 80;
        return b->level * cexp(2 * M_PI * I * fmod(turn, 1));
    }
    if (i % 320 == 0)
        for (int s = 0; s < 52; s++) phase[s] = rand() % 4 * M_PI / 2;
    float complex z = 0;
    for (int s = 0; s < 52; s++) {
        float fade = 0.75f + 0.35f * sinf(s * 0.16f + b->mhz);
        z += fade * cexpf(I * (float)(2 * M_PI * fmod((b->mhz - lo + (s - 25.5) * 0.3125) * t, 1) + phase[s]));
    }
    return b->level / 7 * z;
}

// What the chip delivers: 10-bit (I, -Q), here with noise, DC and an I/Q image 25 dB down
static void capture(uint32_t *out, float lo, const tone_t *tones, int n, const burst_t *b)
{
    for (int i = 0; i < CAPTURE; i++) {
        double t = i / 80.0;
        float complex z = 0;
        for (int k = 0; k < n; k++)
            if (fabsf(tones[k].mhz - lo) < 22) z += tones[k].level * cexp(2 * M_PI * I * fmod((tones[k].mhz - lo) * t, 1));
        if (b && fabsf(b->mhz - lo) < 30) z += burst(b, lo, i);
        z += 0.056f * conjf(z) + 6 + 4 * I + 2 * (rnd() + I * rnd());
        int re = lrintf(crealf(z)), im = lrintf(-cimagf(z));
        out[i] = (re & 1023) | (im & 1023) << 10 | 62u << 20;
    }
}

static void sweep(float *db, const tone_t *tones, int n)
{
    static uint32_t iq[CAPTURE];
    for (int t = 0; t < TUNINGS; t++) {
        spectrum_clear();
        for (int c = 0; c < 2; c++) { capture(iq, LO(t), tones, n, NULL); spectrum_add(iq); }
        spectrum_place(t, db);
    }
}

// An ordinary home: networks on channels 1, 6 and 11, Bluetooth, and the crystal's own lines
static void home(float *db)
{
    static uint32_t iq[CAPTURE];
    static const tone_t crystal[] = {{2440, 0.5f}, {2480, 0.7f}};
    static const burst_t nets[] = {{2412, 30, true}, {2437, 11, true}, {2462, 5, true}};
    static const int busy[] = {60, 35, 25}, advertising[] = {2402, 2426, 2480};
    for (int t = 0; t < TUNINGS; t++) {
        spectrum_clear();
        for (int c = 0; c < 4; c++) {
            burst_t b = {0};
            int k = rand() % 3;
            if (rand() % 100 < busy[k]) {
                b = nets[k];
                b.level *= 0.6f + 0.4f * rand() / RAND_MAX;
            } else if (rand() % 100 < 12) {
                b.mhz = rand() % 3 ? 2402 + rand() % 79 : advertising[rand() % 3];
                b.level = 1 + 4.0f * rand() / RAND_MAX;
            }
            capture(iq, LO(t), crystal, 2, b.level ? &b : NULL);
            spectrum_add(iq);
        }
        spectrum_place(t, db);
    }
}

static void save(const char *dir, const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = __builtin_bswap16(fb[i]);
        uint8_t p[3] = {(c >> 11) << 3, (c >> 5 & 63) << 2, (c & 31) << 3};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    float db[PIXELS];
    int bad = 0;
    spectrum_init();
    view_init();

    // A tone anywhere (except next to an LO, where it is bridged) must be the strongest pixel,
    // and every other pixel at least 15 dB lower: no image, no DC spike, no gap in the band.
    for (float f = 2399.6f; f < 2494.8f; f += 1.3f) {
        bool hidden = false;
        for (int t = 0; t < TUNINGS; t++) hidden |= fabsf(f - LO(t)) < 0.8f;
        if (hidden) continue;
        tone_t tone = {f, 40};
        for (int x = 0; x < W; x++) db[x] = NAN;
        sweep(db, &tone, 1);
        int best = 0, want = (f - F_LO) / MHZ_PX;
        float other = -100;
        for (int x = 0; x < W; x++) if (db[x] > db[best]) best = x;
        for (int x = 0; x < W; x++) {
            if (isnan(db[x])) { printf("pixel %d empty\n", x); bad++; }
            if (abs(x - want) > 2) other = fmaxf(other, db[x]);
        }
        if (abs(best - want) > 1 || db[best] - other < 15) {
            printf("%.1f MHz: pixel %d, expected %d, others %.1f dB below\n", f, best, want, db[best] - other);
            bad++;
        }
    }

    for (int i = 0; i < 80; i++) {
        home(db);
        view_sweep(db);
    }
    view_draw("GAIN 62  4.1/S"); save(dir, "wifi");
    view_next_channels(); view_draw("GAIN 62  4.1/S"); save(dir, "zigbee");
    view_next_channels(); view_draw("GAIN 62  4.1/S"); save(dir, "ble");
    view_next_channels(); view_draw("GAIN 62  4.1/S"); save(dir, "mhz");

    // With a baseline, a constant spur must vanish and a new signal must stay.
    tone_t spur[] = {{2440, 5}, {2455.3f, 5}};
    view_next_channels();
    view_baseline();
    for (int i = 0; i < 60; i++) { sweep(db, spur, i < 30 ? 1 : 2); view_sweep(db); view_draw("GAIN 62  4.1/S"); }
    save(dir, "baseline");
    view_next_channels(); view_draw("GAIN AUTO  10.1/S"); save(dir, "tight");      // least free space
    printf(bad ? "%d FAILED\n" : "ok\n", bad);
    return bad != 0;
}
