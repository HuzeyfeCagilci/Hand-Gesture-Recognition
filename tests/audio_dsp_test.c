#include "audio_dsp.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static uint32_t stereo[2U * AUDIO_FFT_N];
static const double fs = 344000000.0 / (7.0 * 12.0 * 256.0);

static uint32_t encode(double value)
{
    /* Deliberately dirty unused top byte: must not affect DS=24 decoding. */
    return ((uint32_t)(int32_t)lround(value * 8388608.0) & 0x00ffffffU) |
           0xa5000000U;
}

static void signal(double frequency, double amplitude, double dc,
                   double overtone_amplitude)
{
    for (unsigned i = 0; i < AUDIO_FFT_N; ++i) {
        double phase = 6.2831853071795864769 * (double)i / fs;
        stereo[2U * i] = encode(dc + amplitude * sin(phase * frequency) +
                               overtone_amplitude * sin(phase * 3000.0));
        /* A louder, unrelated RIGHT tone must be ignored. */
        stereo[2U * i + 1U] = encode(0.7 * sin(phase * 2100.0));
    }
}

int main(void)
{
    assert(Audio_Decode24(0x00000000U) == 0);
    assert(Audio_Decode24(0xff7fffffU) == 8388607);
    assert(Audio_Decode24(0x00800000U) == -8388608);
    assert(Audio_Decode24(0x00ffffffU) == -1);
    assert(Audio_Decode24(0x00c00000U) == -4194304);
    assert(Audio_Decode24(0x00400000U) == 4194304);
    const double tones[] = {440.0, 1000.0, 3000.0};
    float hz, rms;
    for (unsigned i = 0; i < 3; ++i) {
        signal(tones[i], 0.1, 0.2, 0.0);
        int status = Audio_AnalyzeStereo(stereo, (float)fs, 0.0002f, &hz, &rms);
        printf("tone %.0f Hz -> %.4f Hz, RMS %.7f, status %d\n",
               tones[i], (double)hz, (double)rms, status);
        assert(status == 2);
        assert(fabs((double)hz - tones[i]) < 0.25);
        assert(fabs((double)rms - 0.1 / sqrt(2.0)) < 0.001);
    }
    signal(440.0, 0.03, -0.2, 0.15);
    assert(Audio_AnalyzeStereo(stereo, (float)fs, 0.0002f, &hz, &rms) == 2);
    assert(fabsf(hz - 3000.0f) < 0.25f); /* strongest component, not f0 */
    signal(440.0, 0.00001, 0.2, 0.0);
    assert(Audio_AnalyzeStereo(stereo, (float)fs, 0.0002f, &hz, &rms) == 3);
    assert(hz == 0.0f && rms < 0.0002f);
    signal(0.0, 0.0, 0.2, 0.0);
    assert(Audio_AnalyzeStereo(stereo, (float)fs, 0.0002f, &hz, &rms) == 3);
    assert(hz == 0.0f && rms < 0.000001f);
    signal(0.0, 0.0, 0.0, 0.0);
    assert(Audio_AnalyzeStereo(stereo, (float)fs, 0.0f, &hz, &rms) == 3);
    assert(hz == 0.0f && rms == 0.0f);
    assert(Audio_AnalyzeStereo(stereo, NAN, 0.0f, &hz, &rms) == -1);
    assert(Audio_AnalyzeStereo(stereo, (float)fs, -1.0f, &hz, &rms) == -1);
    puts("PASS: signed24, stereo isolation, DC, Hann/FFT, strongest tone, quiet, silence, invalid config");
    return 0;
}
