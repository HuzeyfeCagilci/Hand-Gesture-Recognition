/* Test-only replacement for max98357_tones.c; normal playback is unchanged. */
#include "max98357_tones.h"
#include "mic_range_test.h"
#include <math.h>

#define HALF_FRAMES 256U
#define LUT_SIZE 1024U
#define PCM_PEAK 3200
static int16_t lut[LUT_SIZE], audio[4U * HALF_FRAMES];
static uint32_t increment, phase, played_frame;
static SAI_HandleTypeDef *speaker;
static uint8_t started;

volatile int tone_state = TONE_IDLE;
volatile unsigned tone_current_hz;
volatile float tone_sample_rate_hz;
volatile uint32_t tone_range_position;

static void fill_half(uint32_t offset)
{
    for (uint32_t i = 0; i < HALF_FRAMES; ++i) {
        int32_t value = lut[phase >> 22U];
        phase += increment;
        audio[offset + 2U * i] = (int16_t)value;
        audio[offset + 2U * i + 1U] = (int16_t)value;
    }
    __DMB();
}

static int configuration_ok(const SAI_HandleTypeDef *h)
{
    if (h == NULL || h->Instance != SAI2_Block_A || h->hdmatx == NULL) return 0;
    const DMA_InitTypeDef *d = &h->hdmatx->Init;
    return h->State == HAL_SAI_STATE_READY &&
        h->Init.AudioMode == SAI_MODEMASTER_TX &&
        h->Init.Synchro == SAI_ASYNCHRONOUS &&
        h->Init.SynchroExt == SAI_SYNCEXT_DISABLE &&
        h->Init.Protocol == SAI_FREE_PROTOCOL &&
        h->Init.DataSize == SAI_DATASIZE_16 &&
        h->Init.FirstBit == SAI_FIRSTBIT_MSB &&
        h->Init.ClockStrobing == SAI_CLOCKSTROBING_FALLINGEDGE &&
        h->Init.NoDivider == SAI_MASTERDIVIDER_ENABLE && h->Init.Mckdiv <= 15U &&
        h->Init.MonoStereoMode == SAI_STEREOMODE &&
        h->Init.CompandingMode == SAI_NOCOMPANDING &&
        h->FrameInit.FrameLength == 64U && h->FrameInit.ActiveFrameLength == 32U &&
        h->FrameInit.FSDefinition == SAI_FS_CHANNEL_IDENTIFICATION &&
        h->FrameInit.FSPolarity == SAI_FS_ACTIVE_LOW &&
        h->FrameInit.FSOffset == SAI_FS_BEFOREFIRSTBIT &&
        h->SlotInit.FirstBitOffset == 0U && h->SlotInit.SlotNumber == 2U &&
        h->SlotInit.SlotSize == SAI_SLOTSIZE_32B &&
        (h->SlotInit.SlotActive & 3U) == 3U &&
        d->Direction == DMA_MEMORY_TO_PERIPH && d->Mode == DMA_CIRCULAR &&
        d->MemInc == DMA_MINC_ENABLE && d->PeriphInc == DMA_PINC_DISABLE &&
        d->MemDataAlignment == DMA_MDATAALIGN_HALFWORD &&
        d->PeriphDataAlignment == DMA_PDATAALIGN_HALFWORD;
}

HAL_StatusTypeDef Tone_Start(SAI_HandleTypeDef *tx)
{
    if (started) return HAL_BUSY;
    if (!configuration_ok(tx)) { tone_state = TONE_ERROR; return HAL_ERROR; }
    uint32_t kernel = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SAI2);
    uint32_t div = tx->Init.Mckdiv ? 2U * tx->Init.Mckdiv : 1U;
    double fs = (double)kernel / ((double)div * 256.0);
    if (fs < 45000.0 || fs > 51000.0) { tone_state = TONE_ERROR; return HAL_ERROR; }
    speaker = tx;
    tone_sample_rate_hz = (float)fs;
    played_frame = phase = 0U;
    tone_current_hz = MIC_RANGE_FIXED_HZ;
    tone_range_position = MIC_RANGE_FIXED_STEP << 24U;
    increment = (uint32_t)((double)tone_current_hz * 4294967296.0 / fs + 0.5);
    for (uint32_t i = 0; i < LUT_SIZE; ++i)
        lut[i] = (int16_t)(PCM_PEAK * sin(6.283185307179586 * i / LUT_SIZE));
    fill_half(0U);
    fill_half(2U * HALF_FRAMES);
    started = 1U;
    tone_state = TONE_PLAYING;
    HAL_StatusTypeDef status = HAL_SAI_Transmit_DMA(tx, (uint8_t *)audio, 4U * HALF_FRAMES);
    if (status != HAL_OK) { started = 0U; tone_state = TONE_ERROR; }
    return status;
}

static void consumed(SAI_HandleTypeDef *h, uint32_t offset)
{
    if (h != speaker || !started || tone_state != TONE_PLAYING) return;
    if (played_frame < 0x00ffffffU - HALF_FRAMES)
        played_frame += HALF_FRAMES;
    else
        played_frame = 0x00ffffffU;
    tone_range_position = (MIC_RANGE_FIXED_STEP << 24U) | played_frame;
    fill_half(offset);
}

void Tone_TxHalfCallback(SAI_HandleTypeDef *h) { consumed(h, 0U); }
void Tone_TxCompleteCallback(SAI_HandleTypeDef *h) { consumed(h, 2U * HALF_FRAMES); }
void Tone_SAIError(SAI_HandleTypeDef *h)
{
    if (h == speaker) { tone_state = TONE_ERROR; tone_current_hz = 0U; }
}
void ToneRange_GetErrors(uint32_t *sai, uint32_t *dma)
{
    *sai = *dma = 0U;
    if (speaker == NULL) return;
    *sai = speaker->ErrorCode | (speaker->Instance->SR &
        (SAI_FLAG_OVRUDR | SAI_FLAG_WCKCFG | SAI_FLAG_AFSDET | SAI_FLAG_LFSDET));
    *dma = speaker->hdmatx->ErrorCode;
    if (*sai || *dma) Tone_SAIError(speaker);
}
