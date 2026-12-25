#ifndef AUDIO_DSP_H
#define AUDIO_DSP_H

#include <stdint.h>

#define AUDIO_FFT_N 2048U

/* One measurement at a time: uses static FFT workspace (16 KiB).
 * Input: 2048 stereo frames, LEFT then RIGHT, SAI DS=24 right aligned.
 * RMS is DC-removed, before windowing, relative to 24-bit full scale.
 * Returns 2 for a peak, 3 below threshold, -1 for invalid arguments.
 * Finds the strongest spectral component, not the voice fundamental.
 */
int Audio_AnalyzeStereo(const uint32_t *stereo, float sample_rate_hz,
                        float rms_min, float *hz, float *rms);
/* 2048 signed mono samples scaled to int16 full scale. */
int Audio_AnalyzeMono16(const int16_t *samples, float sample_rate_hz,
                        float rms_min, float *hz, float *rms);
int32_t Audio_Decode24(uint32_t word);

#endif
