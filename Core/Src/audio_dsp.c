#include "audio_dsp.h"
#include <math.h>
#include <stddef.h>

#define TWO_PI 6.2831853071795864769f

static float real[AUDIO_FFT_N];
static float imag[AUDIO_FFT_N];

int32_t Audio_Decode24(uint32_t word)
{
    /* RM0351: received data are right aligned in SAI_xDR.
     * DS=24 uses bits 23:0, regardless of the 32-bit SLOT size.
     * Ignore bits 31:24; extend bit 23 without signed shifts or overflow.
     */
    uint32_t u = word & 0x00ffffffU;
    return (int32_t)(u ^ 0x00800000U) - 0x00800000;
}

/* In-place complex radix-2 FFT. This is the production implementation,
 * also compiled unchanged by the host tests; no CMSIS-DSP dependency.
 */
static void fft(void)
{
    for (uint32_t i = 1, j = 0; i < AUDIO_FFT_N; ++i) {
        uint32_t bit = AUDIO_FFT_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tmp = real[i]; real[i] = real[j]; real[j] = tmp;
            tmp = imag[i]; imag[i] = imag[j]; imag[j] = tmp;
        }
    }
    for (uint32_t length = 2; length <= AUDIO_FFT_N; length <<= 1) {
        uint32_t half = length / 2;
        for (uint32_t j = 0; j < half; ++j) {
            /* Evaluate each twiddle directly to avoid accumulated rotation
             * error. Single-shot capture does not require a real-time FFT.
             */
            float angle = -TWO_PI * (float)j / (float)length;
            float wr = cosf(angle), wi = sinf(angle);
            for (uint32_t i = j; i < AUDIO_FFT_N; i += length) {
                uint32_t k = i + half;
                float tr = wr * real[k] - wi * imag[k];
                float ti = wr * imag[k] + wi * real[k];
                real[k] = real[i] - tr;
                imag[k] = imag[i] - ti;
                real[i] += tr;
                imag[i] += ti;
            }
        }
    }
}

static float power(uint32_t k)
{
    return real[k] * real[k] + imag[k] * imag[k];
}

static int analyze_loaded(float mean, float sample_rate_hz, float rms_min,
                          float *hz, float *rms)
{
    float sumsq = 0.0f;
    for (uint32_t i = 0; i < AUDIO_FFT_N; ++i) {
        float value = real[i] - mean;
        sumsq += value * value;
        float hann = 0.5f - 0.5f * cosf(TWO_PI * (float)i /
                                      (float)(AUDIO_FFT_N - 1U));
        real[i] = value * hann;
        imag[i] = 0.0f;
    }
    *rms = sqrtf(sumsq / (float)AUDIO_FFT_N);
    if (*rms <= rms_min) return 3;

    fft();
    float best_power = 0.0f;
    uint32_t best = 0;
    /* Omit DC and Nyquist. No other frequency band restriction. */
    for (uint32_t k = 1; k < AUDIO_FFT_N / 2; ++k) {
        float p = power(k);
        if (p > best_power) { best_power = p; best = k; }
    }
    if (best == 0) return 3;

    /* Three-bin log-power interpolation reduces off-bin Hann bias.
     * At the search boundaries keep the bin center; resolution is Fs/N.
     */
    float offset = 0.0f;
    if (best > 1 && best < AUDIO_FFT_N / 2 - 1) {
        float left = power(best - 1), right = power(best + 1);
        if (left > 0.0f && right > 0.0f) {
            float a = logf(left), b = logf(best_power), c = logf(right);
            float denominator = a - 2.0f * b + c;
            if (denominator < -1.0e-12f) {
                offset = 0.5f * (a - c) / denominator;
                if (offset < -0.5f) offset = -0.5f;
                if (offset > 0.5f) offset = 0.5f;
            }
        }
    }
    *hz = ((float)best + offset) * sample_rate_hz / (float)AUDIO_FFT_N;
    return 2;
}

int Audio_AnalyzeStereo(const uint32_t *stereo, float sample_rate_hz,
                        float rms_min, float *hz, float *rms)
{
    if (hz == NULL || rms == NULL) return -1;
    *hz = 0.0f;
    *rms = 0.0f;
    if (stereo == NULL || !isfinite(sample_rate_hz) || sample_rate_hz <= 0.0f ||
        !isfinite(rms_min) || rms_min < 0.0f) return -1;

    int64_t sum = 0;
    for (uint32_t i = 0; i < AUDIO_FFT_N; ++i) {
        int32_t sample = Audio_Decode24(stereo[2U * i]);
        real[i] = (float)sample / 8388608.0f;
        sum += sample;
    }
    /* Exact integer accumulation avoids a false residual for constant DC. */
    float mean = (float)sum / (8388608.0f * (float)AUDIO_FFT_N);
    return analyze_loaded(mean, sample_rate_hz, rms_min, hz, rms);
}

int Audio_AnalyzeMono16(const int16_t *samples, float sample_rate_hz,
                        float rms_min, float *hz, float *rms)
{
    if (hz == NULL || rms == NULL) return -1;
    *hz = 0.0f;
    *rms = 0.0f;
    if (samples == NULL || !isfinite(sample_rate_hz) || sample_rate_hz <= 0.0f ||
        !isfinite(rms_min) || rms_min < 0.0f) return -1;

    int64_t sum = 0;
    for (uint32_t i = 0; i < AUDIO_FFT_N; ++i) {
        int32_t sample = samples[i];
        real[i] = (float)sample / 32768.0f;
        sum += sample;
    }
    float mean = (float)sum / (32768.0f * (float)AUDIO_FFT_N);
    return analyze_loaded(mean, sample_rate_hz, rms_min, hz, rms);
}
