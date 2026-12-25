/* Host HAL-boundary check; does not simulate acoustics or physical I2S. */
#include "main.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static SAI_Block_TypeDef fake_sai2;
#undef SAI2_Block_A
#define SAI2_Block_A (&fake_sai2)
#undef __DMB
#define __DMB() ((void)0)
#include "../Core/Src/mic_range_tones.c"
#include "../Core/Src/mic_range_serial.c"

volatile float detected_hz, audio_rms, audio_rms_min, audio_sample_rate_hz;
volatile int audio_status;
volatile uint32_t audio_sai_error, audio_dma_error;
UART_HandleTypeDef huart2;
static uint32_t tick;
static int16_t *dma_output;
static unsigned starts, uart_lines, polls;
static int uart_fail;
static char uart_line[256];
uint32_t HAL_GetTick(void) { return tick; }
uint32_t HAL_RCCEx_GetPeriphCLKFreq(uint32_t selection)
{
    assert(selection == RCC_PERIPHCLK_SAI2);
    return 49142857U;
}
HAL_StatusTypeDef HAL_SAI_Transmit_DMA(SAI_HandleTypeDef *h, uint8_t *data, uint16_t count)
{
    assert(h != NULL && count == 1024U);
    ++starts;
    dma_output = (int16_t *)data;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *h, const uint8_t *data,
                                  uint16_t size, uint32_t timeout)
{
    assert(h == &huart2 && size < sizeof(uart_line) && timeout == 20U);
    memcpy(uart_line, data, size);
    uart_line[size] = '\0';
    ++uart_lines;
    return uart_fail ? HAL_TIMEOUT : HAL_OK;
}
void Audio_StreamStart(void) { audio_status = AUDIO_RECORDING; audio_sample_rate_hz = 47991.071f; }
void Audio_StreamPoll(int analyze) { if (analyze) ++polls; }

int main(void)
{
    DMA_HandleTypeDef d = {0};
    SAI_HandleTypeDef h = {0};
    h.Instance = SAI2_Block_A;
    h.hdmatx = &d;
    h.State = HAL_SAI_STATE_READY;
    h.Init.AudioMode = SAI_MODEMASTER_TX;
    h.Init.Synchro = SAI_ASYNCHRONOUS;
    h.Init.SynchroExt = SAI_SYNCEXT_DISABLE;
    h.Init.Protocol = SAI_FREE_PROTOCOL;
    h.Init.DataSize = SAI_DATASIZE_16;
    h.Init.FirstBit = SAI_FIRSTBIT_MSB;
    h.Init.ClockStrobing = SAI_CLOCKSTROBING_FALLINGEDGE;
    h.Init.NoDivider = SAI_MASTERDIVIDER_ENABLE;
    h.Init.Mckdiv = 2U;
    h.Init.MonoStereoMode = SAI_STEREOMODE;
    h.Init.CompandingMode = SAI_NOCOMPANDING;
    h.FrameInit.FrameLength = 64U;
    h.FrameInit.ActiveFrameLength = 32U;
    h.FrameInit.FSDefinition = SAI_FS_CHANNEL_IDENTIFICATION;
    h.FrameInit.FSPolarity = SAI_FS_ACTIVE_LOW;
    h.FrameInit.FSOffset = SAI_FS_BEFOREFIRSTBIT;
    h.SlotInit.SlotNumber = 2U;
    h.SlotInit.SlotSize = SAI_SLOTSIZE_32B;
    h.SlotInit.SlotActive = SAI_SLOTACTIVE_ALL;
    d.Init.Direction = DMA_MEMORY_TO_PERIPH;
    d.Init.Mode = DMA_CIRCULAR;
    d.Init.MemInc = DMA_MINC_ENABLE;
    d.Init.PeriphInc = DMA_PINC_DISABLE;
    d.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    d.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    h.FrameInit.FrameLength = 32U;
    assert(Tone_Start(&h) == HAL_ERROR && starts == 0U);
    h.FrameInit.FrameLength = 64U;
    assert(Tone_Start(&h) == HAL_OK && Tone_Start(&h) == HAL_BUSY);
    unsigned crossings = 0;
    int16_t previous = 0;
    const unsigned frames = 47991U;
    for (unsigned frame = 0; frame < frames; ++frame) {
        unsigned slot = frame % 512U;
        int16_t sample = dma_output[2U * slot];
        assert(sample == dma_output[2U * slot + 1U] && abs(sample) <= 3200);
        if (previous <= 0 && sample > 0) ++crossings;
        previous = sample;
        if (slot == 255U) Tone_TxHalfCallback(&h);
        if (slot == 511U) Tone_TxCompleteCallback(&h);
        if (slot == 255U || slot == 511U)
            assert((tone_range_position >> 24U) == MIC_RANGE_FIXED_STEP);
        assert(tone_state == TONE_PLAYING);
    }
    assert(abs((int)crossings - (int)MIC_RANGE_FIXED_HZ) <= 2);
    assert(tone_current_hz == MIC_RANGE_FIXED_HZ);
    assert(starts == 1U);
    tick = UINT32_MAX - 50U;
    AudioSerial_Start();
    assert(strncmp(uart_line, "range_step,target_hz,measured_hz", 30U) == 0);
    tick = 48U;
    AudioSerial_Task();
    assert(uart_lines == 1U);
    tick = 49U;
    tone_range_position = (MIC_RANGE_FIXED_STEP << 24U) | 23995U;
    audio_status = AUDIO_PEAK_FOUND;
    detected_hz = 1000.1f;
    audio_rms = 0.0057f;
    AudioSerial_Task();
    assert(strcmp(uart_line, "24,18000,1000.1,5700,2,1,1,0,0,0,0,47991\r\n") == 0);
    tone_range_position = MIC_RANGE_FIXED_STEP << 24U;
    tick += 100U;
    audio_status = AUDIO_QUIET;
    AudioSerial_Task();
    assert(strstr(uart_line, "24,18000,NA,5700,3,0,") == uart_line);
    h.ErrorCode = HAL_SAI_ERROR_OVR;
    d.ErrorCode = HAL_DMA_ERROR_TE;
    tick += 100U;
    AudioSerial_Task();
    assert(tone_state == TONE_ERROR && tone_current_hz == 0U);
    uart_fail = 1;
    tick += 100U;
    AudioSerial_Task();
    assert(audio_uart_failures == 1U && polls == 4U);
    puts("PASS: continuous 18 kHz tone, stereo, one DMA, CSV, settling, clock wrap, UART/SAI/DMA errors");
}
