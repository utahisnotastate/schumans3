#include "svc_omni.h"
#include <M5Unified.h>
#include <math.h>
#include "watch_state.h"

static int16_t g_raw[OMNI_FFT_N];
static float g_re[OMNI_FFT_N];
static float g_im[OMNI_FFT_N];
static float g_win[OMNI_FFT_N];
static bool g_winReady = false;
static int g_bandLo[OMNI_BANDS];
static int g_bandHi[OMNI_BANDS];

static void buildTables() {
    if (g_winReady) return;
    for (int i = 0; i < OMNI_FFT_N; i++) {
        g_win[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * i / (OMNI_FFT_N - 1)));
    }
    // Log-spaced display bands across bins 1 .. N/2-1.
    const int maxBin = OMNI_FFT_N / 2 - 1;
    for (int b = 0; b < OMNI_BANDS; b++) {
        float f0 = powf((float)maxBin, (float)b / OMNI_BANDS);
        float f1 = powf((float)maxBin, (float)(b + 1) / OMNI_BANDS);
        int lo = (int)f0;
        int hi = (int)f1;
        if (lo < 1) lo = 1;
        if (hi <= lo) hi = lo + 1;
        if (hi > maxBin) hi = maxBin;
        g_bandLo[b] = lo;
        g_bandHi[b] = hi;
    }
    g_winReady = true;
}

// In-place radix-2 Cooley-Tukey. N must be a power of two.
static void fft(float *re, float *im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -2.0f * (float)M_PI / len;
        float wr = cosf(ang), wi = sinf(ang);
        for (int i = 0; i < n; i += len) {
            float cr = 1.0f, ci = 0.0f;
            for (int k = 0; k < len / 2; k++) {
                int a = i + k, b = i + k + len / 2;
                float xr = re[b] * cr - im[b] * ci;
                float xi = re[b] * ci + im[b] * cr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
                float ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

bool omniBegin() {
    buildTables();
    M5.Speaker.end();          // CoreS3 shares the I2S bus with the speaker
    if (!M5.Mic.begin()) {
        g_omni.micOk = false;
        g_omni.active = false;
        return false;
    }
    g_omni.micOk = true;
    g_omni.active = true;
    return true;
}

void omniEnd() {
    if (!g_omni.active) return;
    M5.Mic.end();
    g_omni.active = false;
    for (int b = 0; b < OMNI_BANDS; b++) g_omni.bands[b] = 0.0f;
}

bool omniActive() { return g_omni.active; }

void omniPoll(uint32_t nowMs) {
    (void)nowMs;
    if (!g_omni.active) return;
    if (!M5.Mic.record(g_raw, OMNI_FFT_N, OMNI_RATE_HZ)) return;
    while (M5.Mic.isRecording()) delay(1);

    double sumSq = 0.0;
    for (int i = 0; i < OMNI_FFT_N; i++) {
        float s = g_raw[i] / 32768.0f;
        sumSq += (double)s * s;
        g_re[i] = s * g_win[i];
        g_im[i] = 0.0f;
    }
    float rms = sqrtf((float)(sumSq / OMNI_FFT_N));
    g_omni.rmsDb = 20.0f * log10f(fmaxf(rms, 1e-6f));

    fft(g_re, g_im, OMNI_FFT_N);

    const float binHz = (float)OMNI_RATE_HZ / OMNI_FFT_N;
    float peakMag = 0.0f;
    int peakBin = 0;
    for (int i = 1; i < OMNI_FFT_N / 2; i++) {
        float m = sqrtf(g_re[i] * g_re[i] + g_im[i] * g_im[i]);
        g_re[i] = m;                 // reuse re[] as the magnitude spectrum
        if (m > peakMag) { peakMag = m; peakBin = i; }
    }
    g_omni.peakHz = peakBin * binHz;
    g_omni.peakMag = peakMag;

    // Mains hum: energy in the 45-65 Hz window (covers 50 Hz and 60 Hz grids).
    int loHum = (int)(45.0f / binHz);
    int hiHum = (int)(65.0f / binHz) + 1;
    if (loHum < 1) loHum = 1;
    float hum = 0.0f;
    for (int i = loHum; i <= hiHum && i < OMNI_FFT_N / 2; i++) hum += g_re[i];
    g_omni.hum60 = hum;

    for (int b = 0; b < OMNI_BANDS; b++) {
        float acc = 0.0f;
        int n = 0;
        for (int i = g_bandLo[b]; i <= g_bandHi[b]; i++) { acc += g_re[i]; n++; }
        float avg = n ? acc / n : 0.0f;
        float db = 20.0f * log10f(fmaxf(avg, 1e-6f));
        float norm = (db + 80.0f) / 80.0f;      // -80 dB .. 0 dB -> 0 .. 1
        if (norm < 0) norm = 0;
        if (norm > 1) norm = 1;
        // Fast attack, slow release, so the display reads like a real analyser.
        float prev = g_omni.bands[b];
        g_omni.bands[b] = norm > prev ? norm : prev + (norm - prev) * 0.25f;
    }
    g_omni.frames++;
}
