/* Digital loopback through the production TX, RX and UART paths. */
#include "main.h"
#include "audio_serial.h"
#include "echo_tensor.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static SAI_Block_TypeDef sai2;
#undef SAI2_Block_A
#define SAI2_Block_A (&sai2)
#include "../Core/Src/watchhand_fmcw.c"

static DMA_HandleTypeDef rx_dma, tx_dma;
SAI_HandleTypeDef hsai_BlockA1 = {.hdmarx = &rx_dma};
SAI_HandleTypeDef hsai_BlockA2 = {.Instance = SAI2_Block_A, .hdmatx = &tx_dma};
UART_HandleTypeDef huart2;
static const int16_t *tx_data;
static uint32_t *rx_data;
static unsigned sent;

void Error_Handler(void) { abort(); }

HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef *dma)
{
    assert(dma == &rx_dma && dma->Init.Mode == DMA_CIRCULAR);
    return HAL_OK;
}

HAL_StatusTypeDef HAL_SAI_Transmit_DMA(SAI_HandleTypeDef *h, uint8_t *data, uint16_t count)
{
    assert(h == &hsai_BlockA2 && !tx_data && count == 1200);
    tx_data = (const int16_t *)data;
    h->State = HAL_SAI_STATE_BUSY_TX;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_SAI_Receive_DMA(SAI_HandleTypeDef *h, uint8_t *data, uint16_t count)
{
    assert(h == &hsai_BlockA1 && tx_data && count == 1920);
    rx_data = (uint32_t *)data;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *h, const uint8_t *data,
                                   uint16_t count, uint32_t timeout)
{
#ifdef MIC_STEREO
    assert(h == &huart2 && count <= 1920 && timeout == 15);
#else
    assert(h == &huart2 && count <= 960 && timeout == 10);
#endif
    assert(fwrite(data, 1, count, stdout) == count);
    sent += count;
    return HAL_OK;
}

int main(void)
{
    SAI_HandleTypeDef *tx = &hsai_BlockA2;
    tx->State = HAL_SAI_STATE_READY;
    tx->Init.AudioMode = SAI_MODEMASTER_TX;
    tx->Init.AudioFrequency = SAI_AUDIO_FREQUENCY_48K;
    tx->Init.DataSize = SAI_DATASIZE_16;
    tx->Init.MonoStereoMode = SAI_STEREOMODE;
    tx->FrameInit.FrameLength = 64;
    tx->SlotInit.SlotNumber = 2;
    tx->SlotInit.SlotSize = SAI_SLOTSIZE_32B;
    tx->SlotInit.SlotActive = SAI_SLOTACTIVE_ALL;
    tx_dma.Init.Direction = DMA_MEMORY_TO_PERIPH;
    tx_dma.Init.MemInc = DMA_MINC_ENABLE;
    tx_dma.Init.PeriphInc = DMA_PINC_DISABLE;
    tx_dma.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    tx_dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    tx_dma.Init.Mode = DMA_NORMAL;
    assert(WatchHand_Start(tx) == HAL_ERROR && !tx_data);
    tx_dma.Init.Mode = DMA_CIRCULAR;
    AudioSerial_Start();
    assert(tx_data && rx_data && WatchHand_Start(tx) == HAL_BUSY);

#ifdef ECHO_TENSOR
    const unsigned target = 2 * (9 + sizeof(EchoTensor) + 4);
    const unsigned halves = 160 + (2 * ECHO_FRAMES * 600) / ECHO_BLOCK;
#elif defined(MIC_STEREO)
    const unsigned target = 2 * (9 + 38400 + 4);
    const unsigned halves = 49;
#else
    const unsigned target = 2 * (9 + 19200 + 4);
    const unsigned halves = 49;
#endif
    for (unsigned i = 0; i < halves; ++i) {
        uint32_t *p = rx_data + (i % 2) * 960;
        for (unsigned j = 0; j < 480; ++j) {
            unsigned index = 2 * ((i * 480 + j) % 600);
            int16_t value = tx_data[index];
            assert(tx_data[index + 1] == value && abs(value) <= 3200);
#ifdef ECHO_TENSOR
            /* Add a moving secondary path after calibration. */
            if (i >= 160) {
                unsigned delay = 20 + (i / 8) % 20;
                value += tx_data[(index + 1200 - 2 * delay) % 1200] / 2;
            }
#endif
            p[2*j] = (uint32_t)(uint16_t)value << 8;
#ifdef MIC_STEREO
            p[2*j+1] = (uint32_t)(uint16_t)(-value) << 8;
#else
            p[2*j+1] = 0;
#endif
        }
        if (i % 2) HAL_SAI_RxCpltCallback(&hsai_BlockA1);
        else HAL_SAI_RxHalfCpltCallback(&hsai_BlockA1);
        AudioSerial_Task();
        if (i < 9) assert(sent == 0);
        if (sent == target) break;
    }
    assert(sent == target);
}
