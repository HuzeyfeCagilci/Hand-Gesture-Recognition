/* MicRecord and WatchHand: 48 kHz mono, 20 x 10 ms per packet. */
#include "main.h"
#include "audio_serial.h"
#ifdef MIC_BANDPASS
#include "mic_bandpass.h"
#else
#define MicBandpass_Reset() ((void)0)
#endif
#ifdef WATCHHAND_FMCW
#include "watchhand_fmcw.h"
extern SAI_HandleTypeDef hsai_BlockA2;
#endif

#define BLOCK_SAMPLES 480U
#define PACKET_BLOCKS 20U

extern SAI_HandleTypeDef hsai_BlockA1;
extern UART_HandleTypeDef huart2;
volatile uint32_t audio_uart_failures;

static volatile uint32_t rx[2][2 * BLOCK_SAMPLES]; /* two halves, L/R pairs */
static volatile uint32_t completed;
static uint32_t consumed, blocks, warmup;
static uint32_t sum1, sum2;

void HAL_SAI_RxHalfCpltCallback(SAI_HandleTypeDef *h)
{
    if (h == &hsai_BlockA1) ++completed;
}

void HAL_SAI_RxCpltCallback(SAI_HandleTypeDef *h)
{
    if (h == &hsai_BlockA1) ++completed;
}

void HAL_SAI_ErrorCallback(SAI_HandleTypeDef *h)
{
#ifdef WATCHHAND_FMCW
    if (h != &hsai_BlockA1 && h != &hsai_BlockA2) return;
    __HAL_SAI_DISABLE(&hsai_BlockA2);
    Error_Handler();
#else
    if (h == &hsai_BlockA1) Error_Handler();
#endif
}

void AudioSerial_Start(void)
{
    DMA_HandleTypeDef *dma = hsai_BlockA1.hdmarx;
    completed = consumed = blocks = audio_uart_failures = 0;
    MicBandpass_Reset();
    warmup = 9; /* Discard 4320 frames for INMP441 startup (> 4096). */
    dma->Init.Mode = DMA_CIRCULAR;
    if (HAL_DMA_Init(dma) != HAL_OK) Error_Handler();
#ifdef WATCHHAND_FMCW
    if (WatchHand_Start(&hsai_BlockA2) != HAL_OK) Error_Handler();
#endif
    if (HAL_SAI_Receive_DMA(&hsai_BlockA1, (uint8_t *)rx, 4 * BLOCK_SAMPLES) != HAL_OK)
        HAL_SAI_ErrorCallback(&hsai_BlockA1);
}

static int send_bytes(const void *data, uint16_t size)
{
    if (HAL_UART_Transmit(&huart2, data, size, 10) == HAL_OK) return 1;
    ++audio_uart_failures;
    blocks = 0; /* Abandon this packet. Next block starts a fresh header. */
    return 0;
}

void AudioSerial_Task(void)
{
#ifdef MIC_BANDPASS
    static const char header[] = "FMCW15BP\n";
#elif defined(WATCHHAND_FMCW)
    static const char header[] = "FMCW4816\n";
#else
    static const char header[] = "PCM48K16\n";
#endif
    static int16_t pcm[BLOCK_SAMPLES];
    uint32_t ready = completed;
    if (ready == consumed) return;
#ifdef WATCHHAND_FMCW
    /* SAI2 has no peripheral IRQ in this board configuration. */
    if (hsai_BlockA2.Instance->SR & (SAI_FLAG_OVRUDR | SAI_FLAG_WCKCFG |
                                    SAI_FLAG_AFSDET | SAI_FLAG_LFSDET))
        HAL_SAI_ErrorCallback(&hsai_BlockA2);
#endif
    if (ready - consumed != 1) { /* Missed a DMA half. */
        blocks = 0;
        MicBandpass_Reset();
    }
    consumed = ready;
    if (warmup) {
        --warmup;
        return;
    }

    /* Take the upper 16 bits of each right-aligned 24-bit LEFT sample.
     * STM32 sends the resulting two's-complement words little-endian. */
    const volatile uint32_t *half = rx[(ready - 1) & 1U];
    for (unsigned i = 0; i < BLOCK_SAMPLES; ++i)
        pcm[i] = (int16_t)(half[2 * i] >> 8);
    if (completed != ready) { /* DMA began overwriting this half. */
        MicBandpass_Reset();
        blocks = 0;
        return;
    }

#ifdef MIC_BANDPASS
    MicBandpass_Process(pcm, BLOCK_SAMPLES);
#endif
    /* UART takes ~4.8 ms per block while DMA fills the other half. */
    if (!blocks) {
        if (!send_bytes(header, sizeof(header) - 1)) return;
        sum1 = 1;
        sum2 = 0;
    }
    if (!send_bytes(pcm, sizeof(pcm))) return;
    /* Adler-32 over PCM only, matching Python's zlib.adler32. */
    const uint8_t *bytes = (const uint8_t *)pcm;
    for (unsigned i = 0; i < sizeof(pcm); ++i) {
        sum1 += bytes[i];
        sum2 += sum1;
    }
    sum1 %= 65521U;
    sum2 %= 65521U;
    if (++blocks == PACKET_BLOCKS) {
        uint32_t checksum = (sum2 << 16) | sum1;
        send_bytes(&checksum, sizeof(checksum));
        blocks = 0;
    }
}
