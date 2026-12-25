/* WatchHand, Algorithm 1: https://arxiv.org/abs/2602.21610 */
#include "watchhand_fmcw.h"
#include <math.h>

#define SAMPLE_RATE 48000U
#define CHIRP_FRAMES WATCHHAND_SAMPLES
#define START_HZ 15000U
#define STOP_HZ 18000U
#define EDGE_FRAMES 12U
#define PCM_PEAK 3200

static int16_t chirp[2 * CHIRP_FRAMES];

void WatchHand_CopyReference(int16_t *mono)
{
    for (unsigned i = 0; i < CHIRP_FRAMES; ++i) mono[i] = chirp[2 * i];
}

HAL_StatusTypeDef WatchHand_Start(SAI_HandleTypeDef *tx)
{
    if (!tx || tx->Instance != SAI2_Block_A || !tx->hdmatx) return HAL_ERROR;
    if (tx->State != HAL_SAI_STATE_READY) return HAL_BUSY;
    const DMA_InitTypeDef *d = &tx->hdmatx->Init;
    if (tx->Init.AudioMode != SAI_MODEMASTER_TX ||
        tx->Init.AudioFrequency != SAMPLE_RATE ||
        tx->Init.DataSize != SAI_DATASIZE_16 ||
        tx->Init.MonoStereoMode != SAI_STEREOMODE ||
        tx->FrameInit.FrameLength != 64U || tx->SlotInit.SlotNumber != 2U ||
        tx->SlotInit.SlotSize != SAI_SLOTSIZE_32B ||
        (tx->SlotInit.SlotActive & 3U) != 3U ||
        d->Direction != DMA_MEMORY_TO_PERIPH || d->Mode != DMA_CIRCULAR ||
        d->MemInc != DMA_MINC_ENABLE || d->PeriphInc != DMA_PINC_DISABLE ||
        d->MemDataAlignment != DMA_MDATAALIGN_HALFWORD ||
        d->PeriphDataAlignment != DMA_PDATAALIGN_HALFWORD)
        return HAL_ERROR;

    const double pi = 3.141592653589793;
    const double slope = (STOP_HZ - START_HZ) * (double)SAMPLE_RATE / CHIRP_FRAMES;
    for (unsigned n = 0; n < CHIRP_FRAMES; ++n) {
        const double t = (double)n / SAMPLE_RATE;
        const double cycles = t * (START_HZ + 0.5 * slope * t);
        /* 206.25 cycles per chirp. Taper both ends to avoid a phase-reset click
         * while keeping the exact same 600-sample template every period. */
        unsigned edge = n < CHIRP_FRAMES / 2 ? n : CHIRP_FRAMES - 1 - n;
        double gain = edge < EDGE_FRAMES ? 0.5 - 0.5 * cos(pi * edge / EDGE_FRAMES) : 1.0;
        int16_t sample = (int16_t)lround(PCM_PEAK * gain * sin(2.0 * pi * cycles));
        chirp[2 * n] = chirp[2 * n + 1] = sample;
    }
    return HAL_SAI_Transmit_DMA(tx, (uint8_t *)chirp, 2 * CHIRP_FRAMES);
}
