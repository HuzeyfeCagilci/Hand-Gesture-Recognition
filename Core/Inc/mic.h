#ifndef MIC_H
#define MIC_H

#include <stdint.h>

enum {
    AUDIO_IDLE = 0,
    AUDIO_RECORDING = 1,
    AUDIO_PEAK_FOUND = 2,
    AUDIO_QUIET = 3,
    AUDIO_CONFIG_ERROR = -1,
    AUDIO_DMA_START_ERROR = -2,
    AUDIO_TIMEOUT = -3,
    AUDIO_CAPTURE_ERROR = -4,
    AUDIO_STOP_ERROR = -5
};

extern volatile float detected_hz;
extern volatile float audio_rms;
extern volatile int audio_status;
extern volatile float audio_rms_min;
extern volatile float audio_sample_rate_hz;
extern volatile uint32_t audio_sai_error;
extern volatile uint32_t audio_dma_error;

void Audio_MeasureOnce(void);
/* Streaming temporarily switches the existing DMA to circular mode.
 * Poll frequently for errors; analyze=1 snapshots the latest 2048 frames.
 * MIC_RANGE_TEST disables one-shot capture to reserve only the 4096-frame
 * streaming DMA ring in SRAM.
 * The two modes share memory and cannot run concurrently.
 */
void Audio_StreamStart(void);
void Audio_StreamPoll(int analyze);
void Audio_StreamStop(void);

#endif
