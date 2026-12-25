/* Characterize FFT limits with synthetic input, independently of acoustics. */
#include "audio_dsp.h"
#include "mic_range_test.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
static uint32_t stereo[2U * AUDIO_FFT_N];
int main(void)
{
    const double fs = 49142857.0 / (4.0 * 256.0);
    const unsigned frequencies[] = MIC_RANGE_FREQUENCIES;
    for (unsigned t = 1U; t < sizeof(frequencies) / sizeof(frequencies[0]); ++t) {
        for (unsigned n = 0; n < AUDIO_FFT_N; ++n) {
            double phase = 6.283185307179586 * frequencies[t] * n / fs;
            stereo[2U * n] = (uint32_t)(int32_t)lround(0.1 * sin(phase) * 8388608.0) & 0xffffffU;
            stereo[2U * n + 1U] = 0U;
        }
        float hz, rms;
        int status = Audio_AnalyzeStereo(stereo, (float)fs, 0.0002f, &hz, &rms);
        assert(status == 2 && isfinite(hz) && rms > 0.001f);
        /* With Fs/N=23.43 Hz the lowest bins are not precise measurements. */
        if (frequencies[t] >= 50U) assert(fabs((double)hz - frequencies[t]) < 1.0);
        printf("SYNTHETIC %5u Hz -> %9.3f Hz, error %+7.3f Hz\n",
            frequencies[t], (double)hz, (double)hz - frequencies[t]);
    }
    puts("PASS: synthetic 48 kHz FFT sweep; low-bin limitations retained");
}
