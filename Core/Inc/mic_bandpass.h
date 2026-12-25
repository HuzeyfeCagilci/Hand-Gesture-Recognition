#ifndef MIC_BANDPASS_H
#define MIC_BANDPASS_H

#include <stdint.h>

void MicBandpass_Reset(void);
void MicBandpass_Process(int16_t *pcm, uint32_t count);

#endif
