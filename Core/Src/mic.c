/* INMP441 acquisition; board/clock/DMA details: docs/inmp441.md. */
#include "main.h"
#include "mic.h"
#include "audio_dsp.h"

#define SKIP_FRAMES 4224U /* > 2^18 SCK startup cycles / 64 SCK per frame */
#define STREAM_WORDS (4U * AUDIO_FFT_N)
#ifndef MIC_RANGE_TEST
#define DMA_WORDS (2U * (SKIP_FRAMES + AUDIO_FFT_N))
#endif
#define CAPTURE_TIMEOUT_MS 1500U

extern SAI_HandleTypeDef hsai_BlockA1;
#ifdef MIC_RANGE_TEST
/* Sweep-only build needs only the 4096-frame (85 ms) stream ring. */
static uint32_t rx[STREAM_WORDS];
#else
/* Single capture keeps startup discard plus its FFT window: 50176 bytes. */
static uint32_t rx[DMA_WORDS];
#endif
#ifndef MIC_RANGE_TEST
_Static_assert(DMA_WORDS <= UINT16_MAX, "HAL SAI DMA transfer count overflow");
#endif
static volatile uint8_t rx_done, rx_failed;
/* Reuse rx for a 4096-frame circular ring. Snapshot the latest FFT window
 * before analysis so DMA and the FFT never access the same data concurrently.
 */
#ifdef MIC_RANGE_TEST
static int16_t snapshot[AUDIO_FFT_N];
#else
static uint32_t snapshot[2U * AUDIO_FFT_N];
#endif
static volatile uint8_t stream_active, stream_wraps;
static volatile uint32_t stream_irq_tick;
#ifndef MIC_RANGE_TEST
_Static_assert(STREAM_WORDS <= DMA_WORDS, "stream ring exceeds rx");
#endif
_Static_assert((STREAM_WORDS & (STREAM_WORDS - 1U)) == 0U, "ring must be power of 2");

volatile float detected_hz = 0.0f;
volatile float audio_rms = 0.0f;
volatile int audio_status = AUDIO_IDLE;
volatile float audio_rms_min = 0.0002f; /* normalized full scale; tune in debugger */
volatile float audio_sample_rate_hz = 0.0f;
volatile uint32_t audio_sai_error = 0;
volatile uint32_t audio_dma_error = 0;

void HAL_SAI_RxCpltCallback(SAI_HandleTypeDef *h)
{
    if (h == &hsai_BlockA1) {
        if (stream_active) {
            if (stream_wraps < 2U) ++stream_wraps;
            stream_irq_tick = HAL_GetTick();
        } else {
            rx_done = 1U;
        }
    }
}

void HAL_SAI_ErrorCallback(SAI_HandleTypeDef *h)
{
    if (h == &hsai_BlockA1) {
        audio_sai_error |= h->ErrorCode;
        if (h->hdmarx != NULL) audio_dma_error |= h->hdmarx->ErrorCode;
        rx_failed = 1U;
    }
}

static int capture_config_valid(void)
{
    SAI_HandleTypeDef *h = &hsai_BlockA1;
    DMA_HandleTypeDef *dma = h->hdmarx;
    /* Fail visibly if CubeMX regeneration changes the data layout.
     * HAL_SAI_InitProtocol(I2S, 24BIT, 2) supplies these frame/slot fields.
     */
    return h->Instance == SAI1_Block_A &&
        h->Init.AudioMode == SAI_MODEMASTER_RX &&
        h->Init.Synchro == SAI_ASYNCHRONOUS &&
        h->Init.NoDivider == SAI_MASTERDIVIDER_ENABLE &&
        h->Init.DataSize == SAI_DATASIZE_24 &&
        h->Init.MonoStereoMode == SAI_STEREOMODE &&
        h->FrameInit.FrameLength == 64U &&
        h->FrameInit.ActiveFrameLength == 32U &&
        h->FrameInit.FSPolarity == SAI_FS_ACTIVE_LOW &&
        h->FrameInit.FSOffset == SAI_FS_BEFOREFIRSTBIT &&
        h->SlotInit.SlotSize == SAI_SLOTSIZE_32B &&
        h->SlotInit.FirstBitOffset == 0U &&
        h->SlotInit.SlotNumber == 2U &&
        (h->SlotInit.SlotActive & 3U) == 3U &&
        dma != NULL && dma->Parent == h &&
        dma->Instance == DMA2_Channel1 && dma->Init.Request == DMA_REQUEST_1 &&
        dma->Init.Direction == DMA_PERIPH_TO_MEMORY &&
        dma->Init.Mode == DMA_NORMAL && dma->Init.MemInc == DMA_MINC_ENABLE &&
        dma->Init.PeriphInc == DMA_PINC_DISABLE &&
        dma->Init.PeriphDataAlignment == DMA_PDATAALIGN_WORD &&
        dma->Init.MemDataAlignment == DMA_MDATAALIGN_WORD;
}

static HAL_StatusTypeDef stop_capture(void)
{
    HAL_StatusTypeDef status = HAL_SAI_DMAStop(&hsai_BlockA1);
    /* HAL DMAStop flushes FIFO, but does not mask error IRQs on timeout.
     * This application exclusively owns Block A. Leave it fully quiescent.
     */
    hsai_BlockA1.Instance->IMR = 0U;
    __HAL_SAI_CLEAR_FLAG(&hsai_BlockA1, SAI_FLAG_OVRUDR | SAI_FLAG_AFSDET |
                        SAI_FLAG_LFSDET | SAI_FLAG_WCKCFG | SAI_FLAG_MUTEDET);
    return status;
}

static int prepare_capture(void)
{
    detected_hz = 0.0f;
    audio_rms = 0.0f;
    audio_sample_rate_hz = 0.0f;
    audio_sai_error = audio_dma_error = 0U;
    audio_status = AUDIO_CONFIG_ERROR;
    if (!capture_config_valid()) return 0;

    /* RM0351 (L476, not L4R/L4S): NODIV=0, MCKDIV=0 bypasses;
     * otherwise MCLK = SAI kernel / (2*MCKDIV), FS = MCLK/256.
     * No MCLK GPIO is needed by INMP441; the INTERNAL divider is required.
     * HAL_RCCEx_GetPeriphCLKFreq uses nominal HSI_VALUE (16 MHz), not a
     * physical clock measurement. Measure WS to calibrate HSI error.
     */
    uint32_t div = (hsai_BlockA1.Instance->CR1 & SAI_xCR1_MCKDIV) >>
                   SAI_xCR1_MCKDIV_Pos;
    uint32_t kernel_hz = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SAI1);
    if (kernel_hz == 0U) return 0;
    audio_sample_rate_hz = (float)kernel_hz /
                          (256.0f * (div == 0U ? 1.0f : 2.0f * (float)div));
#ifdef MIC_RANGE_TEST
    if (audio_sample_rate_hz < 45000.0f || audio_sample_rate_hz > 51000.0f)
#else
    if (audio_sample_rate_hz < 15000.0f || audio_sample_rate_hz > 17000.0f)
#endif
        return 0;
    return 1;
}

void Audio_MeasureOnce(void)
{
#ifdef MIC_RANGE_TEST
    /* The sweep profile intentionally reserves only the streaming ring. */
    detected_hz = audio_rms = 0.0f;
    audio_sample_rate_hz = 0.0f;
    audio_status = AUDIO_CONFIG_ERROR;
    return;
#else
    if (hsai_BlockA1.hdmarx != NULL &&
        hsai_BlockA1.hdmarx->Init.Mode == DMA_CIRCULAR) {
        Audio_StreamStop();
        if (audio_status == AUDIO_STOP_ERROR) return;
    }
    if (!prepare_capture()) return;

    /* Disable/flush before starting, including when measuring again. */
    if (stop_capture() != HAL_OK) { audio_status = AUDIO_STOP_ERROR; return; }
    rx_done = rx_failed = 0U;
    audio_status = AUDIO_RECORDING;
    /* Size counts 32-bit transfers, NOT bytes. Start DMA before SAI clocks;
     * one uninterrupted transfer clocks startup plus the valid capture.
     */
    if (HAL_SAI_Receive_DMA(&hsai_BlockA1, (uint8_t *)rx,
                          (uint16_t)DMA_WORDS) != HAL_OK) {
        audio_sai_error |= hsai_BlockA1.ErrorCode;
        audio_dma_error |= hsai_BlockA1.hdmarx->ErrorCode;
        (void)stop_capture();
        audio_status = AUDIO_DMA_START_ERROR;
        return;
    }
    uint32_t start = HAL_GetTick();
    while (!rx_done && !rx_failed &&
           (uint32_t)(HAL_GetTick() - start) < CAPTURE_TIMEOUT_MS) { }
    HAL_StatusTypeDef stopped = stop_capture();
    audio_sai_error |= hsai_BlockA1.ErrorCode;
    audio_dma_error |= hsai_BlockA1.hdmarx->ErrorCode;
    if (rx_failed || audio_sai_error || audio_dma_error) {
        audio_status = AUDIO_CAPTURE_ERROR;
        return;
    }
    if (!rx_done) { audio_status = AUDIO_TIMEOUT; return; }
    if (stopped != HAL_OK) { audio_status = AUDIO_STOP_ERROR; return; }

    float hz, rms;
    int status = Audio_AnalyzeStereo(&rx[2U * SKIP_FRAMES],
                                    audio_sample_rate_hz, audio_rms_min,
                                    &hz, &rms);
    detected_hz = hz;
    audio_rms = rms;
    audio_status = status; /* Publish final status after publishing results. */
#endif
}

void Audio_StreamStop(void)
{
    HAL_StatusTypeDef stopped = stop_capture();
    stream_active = 0U;
    DMA_HandleTypeDef *dma = hsai_BlockA1.hdmarx;
    HAL_StatusTypeDef configured = HAL_ERROR;
    if (dma != NULL) {
        dma->Init.Mode = DMA_NORMAL;
        configured = HAL_DMA_Init(dma);
    }
    detected_hz = audio_rms = 0.0f;
    audio_status = stopped == HAL_OK && configured == HAL_OK ?
                   AUDIO_IDLE : AUDIO_STOP_ERROR;
}

void Audio_StreamStart(void)
{
    if (hsai_BlockA1.hdmarx != NULL &&
        hsai_BlockA1.hdmarx->Init.Mode == DMA_CIRCULAR) {
        Audio_StreamStop();
        if (audio_status == AUDIO_STOP_ERROR) return;
    }
    if (!prepare_capture()) return;
    if (stop_capture() != HAL_OK) { audio_status = AUDIO_STOP_ERROR; return; }
    DMA_HandleTypeDef *dma = hsai_BlockA1.hdmarx;
    dma->Init.Mode = DMA_CIRCULAR;
    if (HAL_DMA_Init(dma) != HAL_OK) {
        audio_status = AUDIO_CONFIG_ERROR;
        return;
    }
    rx_done = rx_failed = stream_wraps = 0U;
    stream_irq_tick = HAL_GetTick();
    stream_active = 1U;
    audio_status = AUDIO_RECORDING;
    if (HAL_SAI_Receive_DMA(&hsai_BlockA1, (uint8_t *)rx,
                          (uint16_t)STREAM_WORDS) != HAL_OK) {
        audio_sai_error = hsai_BlockA1.ErrorCode;
        audio_dma_error = dma->ErrorCode;
        (void)stop_capture();
        stream_active = 0U;
        audio_status = AUDIO_DMA_START_ERROR;
    }
}

static void stream_fail(int status)
{
    audio_sai_error |= hsai_BlockA1.ErrorCode;
    audio_dma_error |= hsai_BlockA1.hdmarx->ErrorCode;
    HAL_StatusTypeDef stopped = stop_capture();
    stream_active = 0U;
    detected_hz = audio_rms = 0.0f;
    audio_status = stopped == HAL_OK ? status : AUDIO_STOP_ERROR;
}

void Audio_StreamPoll(int analyze)
{
    if (!stream_active) return;
    if (rx_failed) { stream_fail(AUDIO_CAPTURE_ERROR); return; }
    /* Read IRQ timestamp first: a callback between the two reads must not
     * turn now - timestamp into an unsigned underflow and a false timeout.
     */
    uint32_t irq_tick = stream_irq_tick;
    uint32_t now = HAL_GetTick();
    if ((uint32_t)(now - irq_tick) >= 750U) {
        stream_fail(AUDIO_TIMEOUT);
        return;
    }
    /* Two full 4096-frame wraps guarantee all of the latest 2048 frames
     * follow the 4224-frame startup discard. First result is ~600 ms with
     * 100 ms reports; thereafter every report gets a fresh overlapping window.
     */
    if (!analyze || stream_wraps < 2U) return;

    uint32_t before = (STREAM_WORDS - __HAL_DMA_GET_COUNTER(hsai_BlockA1.hdmarx)) &
                      (STREAM_WORDS - 1U);
    uint32_t end = before & ~1U; /* Exclude any incomplete LEFT/RIGHT pair. */
    uint32_t first = (end + STREAM_WORDS - 2U * AUDIO_FFT_N) & (STREAM_WORDS - 1U);
#ifdef MIC_RANGE_TEST
    for (uint32_t i = 0; i < AUDIO_FFT_N; ++i) {
        int32_t sample = Audio_Decode24(rx[(first + 2U * i) & (STREAM_WORDS - 1U)]);
        snapshot[i] = (int16_t)(sample / 256);
    }
#else
    for (uint32_t i = 0; i < 2U * AUDIO_FFT_N; ++i)
        snapshot[i] = rx[(first + i) & (STREAM_WORDS - 1U)];
#endif
    uint32_t after = (STREAM_WORDS - __HAL_DMA_GET_COUNTER(hsai_BlockA1.hdmarx)) &
                     (STREAM_WORDS - 1U);
    /* The ring has >128 ms of overwrite margin at nominal Fs. Reject a copy
     * interrupted too long, including multiple wraps that NDTR alone misses.
     * FFT works only on snapshot, so its duration does not affect this margin.
     */
    /* At 48 kHz the overwrite margin is ~42 ms, so reject delays >=32 ms.
     * This also catches copies delayed by a complete ~85 ms ring wrap. */
#ifdef MIC_RANGE_TEST
    const uint32_t copy_budget_ms = 32U;
#else
    const uint32_t copy_budget_ms = 100U;
#endif
    if ((uint32_t)(HAL_GetTick() - now) >= copy_budget_ms ||
        ((after - before) & (STREAM_WORDS - 1U)) >=
        STREAM_WORDS - 2U * AUDIO_FFT_N - (before & 1U)) {
        stream_fail(AUDIO_CAPTURE_ERROR);
        return;
    }
    float hz, rms;
#ifdef MIC_RANGE_TEST
    int status = Audio_AnalyzeMono16(snapshot, audio_sample_rate_hz,
                                    audio_rms_min, &hz, &rms);
#else
    int status = Audio_AnalyzeStereo(snapshot, audio_sample_rate_hz,
                                    audio_rms_min, &hz, &rms);
#endif
    /* An IRQ may report a hardware error while the FFT runs. */
    if (rx_failed) { stream_fail(AUDIO_CAPTURE_ERROR); return; }
    detected_hz = hz;
    audio_rms = rms;
    audio_status = status;
}
