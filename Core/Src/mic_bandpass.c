#include "mic_bandpass.h"
#include <string.h>

/* scipy.signal.butter(4, [15000, 18000], fs=48000, btype="bandpass", output="sos")
 * b0, b1, b2, a1, a2 (a0 = 1). Feedback terms are subtracted below. */
static const float sos[4][5] = {
    {0.000933498613f, -0.00186699723f, 0.000933498613f, 0.836605225f, 0.677267165f},
    {1.0f, -2.0f, 1.0f, 1.06958057f, 0.705175557f},
    {1.0f,  2.0f, 1.0f, 0.733528650f, 0.847190741f},
    {1.0f,  2.0f, 1.0f, 1.31235041f, 0.878811349f},
};
static float state[4][2];

void MicBandpass_Reset(void)
{
    memset(state, 0, sizeof(state));
}

void MicBandpass_Process(int16_t *pcm, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        float x = pcm[i];
        /* Transposed direct form II. Keep both delays across DMA and UART boundaries. */
        for (unsigned s = 0; s < 4; ++s) {
            const float *c = sos[s];
            float y = c[0] * x + state[s][0];
            state[s][0] = c[1] * x - c[3] * y + state[s][1];
            state[s][1] = c[2] * x - c[4] * y;
            x = y;
        }
        if (x > 32767.0f) x = 32767.0f;
        if (x < -32768.0f) x = -32768.0f;
        pcm[i] = (int16_t)(x + (x < 0.0f ? -0.5f : 0.5f));
    }
}
