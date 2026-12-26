#include "spectrum.h"
#include <math.h>
#include <string.h>

#define FS       80.0f
#define DF       (FS / NFFT)
#define DC_BINS  6                  // +-0.5 MHz around the LO is bridged
#define IMAGE    0.00316f           // the I/Q imbalance leaves a mirror image about 25 dB down

static float window[NFFT], sum[NFFT], work[2 * NFFT] __attribute__((aligned(16)));
static int count;

void spectrum_init(void)
{
    for (int i = 0; i < NFFT; i++)
        window[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / NFFT);
}

void spectrum_clear(void)
{
    memset(sum, 0, sizeof sum);
    count = 0;
}

void spectrum_add(const uint32_t *iq)
{
    for (int part = 0; part < CAPTURE / NFFT; part++, iq += NFFT) {
        int mi = 0, mq = 0;
        for (int i = 0; i < NFFT; i++) {
            int re = (int32_t)(iq[i] << 22) >> 22, im = (int32_t)(iq[i] << 12) >> 22;
            work[2 * i] = re;
            work[2 * i + 1] = im;
            mi += re;
            mq += im;
        }
        float dci = (float)mi / NFFT, dcq = (float)mq / NFFT;
        for (int i = 0; i < NFFT; i++) {
            work[2 * i] = (work[2 * i] - dci) * window[i];
            work[2 * i + 1] = (work[2 * i + 1] - dcq) * window[i];
        }
        fft(work);
        for (int i = 0; i < NFFT; i++)
            sum[i] += work[2 * i] * work[2 * i] + work[2 * i + 1] * work[2 * i + 1];
        count++;
    }
}

// Power at k bins from the LO, without the mirror image. Samples are (I, -Q), so the FFT is
// mirrored: a signal above the LO is in a negative bin.
static float power(int k)
{
    float p = sum[-k & (NFFT - 1)], image = IMAGE * sum[k & (NFFT - 1)];
    return fmaxf(p - image, 0.1f * p) / count;
}

void spectrum_place(int tuning, float *db)
{
    if (!count)
        return;
    float below = power(-DC_BINS - 1), above = power(DC_BINS + 1);
    for (int x = 0; x < PIXELS; x++) {
        float f = F_LO + x * MHZ_PX - LO(tuning);           // left edge of the pixel
        float mid = f + MHZ_PX / 2, spacing = LO(1) - LO(0);
        if ((mid < -spacing / 2 && tuning > 0) || (mid >= spacing / 2 && tuning < TUNINGS - 1))
            continue;                                       // another tuning is nearer
        float best = 0;                                     // strongest bin, so carriers stay visible
        for (int k = ceilf(f / DF); k < (f + MHZ_PX) / DF; k++) {
            float p = k < -DC_BINS || k > DC_BINS ? power(k)
                      : below + (above - below) * (k + DC_BINS + 1) / (2 * DC_BINS + 2);
            best = fmaxf(best, p);
        }
        db[x] = 10 * log10f(best + 1);
    }
}
