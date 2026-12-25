#ifndef MAX98357_TONES_H
#define MAX98357_TONES_H
#include "stm32l4xx_hal.h"

/* Requires a separately initialized SAI2 Block A, 48 kHz nominal,
 * I2S 16-bit extended (16-bit data in 32-bit slots), stereo,
 * asynchronous master TX; circular halfword DMA. Does not initialize
 * peripherals, change clocks or touch the microphone's SAI1 Block A.
 * Default builds use mic_range_tones.c: repeated 20 Hz..20 kHz pure-tone sweep.
 * max98357_tones.c is retained as the separate, inactive anthem implementation. */
enum { TONE_IDLE = 0, TONE_PLAYING = 1, TONE_DONE = 2, TONE_ERROR = -1 };
extern volatile int tone_state;
extern volatile unsigned tone_current_hz;
extern volatile float tone_sample_rate_hz;

HAL_StatusTypeDef Tone_Start(SAI_HandleTypeDef *tx);
void Tone_TxHalfCallback(SAI_HandleTypeDef *h);
void Tone_TxCompleteCallback(SAI_HandleTypeDef *h);
void Tone_SAIError(SAI_HandleTypeDef *h);
#endif
