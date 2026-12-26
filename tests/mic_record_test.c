/* Supply synthetic DMA halves and pass the actual UART bytes to record_test.py. */
#include "main.h"
#include "audio_serial.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static DMA_HandleTypeDef dma;
SAI_HandleTypeDef hsai_BlockA1 = {.hdmarx = &dma};
UART_HandleTypeDef huart2;
static uint32_t *ring;
static unsigned written, halves;
static int fail_tx;

void Error_Handler(void) { abort(); }

HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef *h)
{
    assert(h == &dma && h->Init.Mode == DMA_CIRCULAR);
    return HAL_OK;
}

HAL_StatusTypeDef HAL_SAI_Receive_DMA(SAI_HandleTypeDef *h, uint8_t *data,
                                      uint16_t words)
{
    assert(h == &hsai_BlockA1 && words == 1920);
    ring = (uint32_t *)data;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *h, const uint8_t *data,
                                    uint16_t size, uint32_t timeout)
{
#ifdef MIC_STEREO
    assert(h == &huart2 && timeout >= 10 && size <= 1920);
#else
    assert(h == &huart2 && timeout && size <= 960);
#endif
    if (fail_tx) return HAL_TIMEOUT;
    assert(fwrite(data, 1, size, stdout) == size);
    written += size;
    return HAL_OK;
}

static void fill_half(unsigned first)
{
    uint32_t *p = ring + (halves % 2) * 960;
    for (unsigned i = 0; i < 480; ++i) {
        p[2*i] = (((first + i) * 31U & 0xffffU) << 8) | 0xafU;
        p[2*i+1] = (((0U - 17U * (first + i) - 101U) & 0xffffU) << 8) | 0x55U;
    }
    if (halves++ % 2) HAL_SAI_RxCpltCallback(&hsai_BlockA1);
    else HAL_SAI_RxHalfCpltCallback(&hsai_BlockA1);
}

int main(void)
{
    AudioSerial_Start();
    for (unsigned i = 0; i < 9; ++i) {
        fill_half(1);
        AudioSerial_Task();
        assert(written == 0);
    }
#ifndef MIC_STEREO
    fill_half(2);
    AudioSerial_Task();
    assert(written == 9 + 960); /* First 10 ms already sent. */
    fill_half(3);
    fill_half(4); /* Overrun must restart framing. */
    AudioSerial_Task();
    assert(written == 2 * (9 + 960));
    fail_tx = 1;
    fill_half(5);
    AudioSerial_Task();
    assert(audio_uart_failures == 1);
    fail_tx = 0;
#endif
    for (unsigned i = 0; i < 20; ++i) {
        fill_half(480 * i);
        AudioSerial_Task();
        AudioSerial_Task(); /* No duplicate samples between interrupts. */
    }
#ifdef MIC_STEREO
    assert(written == 9 + 38400 + 4);
#else
    assert(written == 2 * (9 + 960) + 9 + 19200 + 4);
#endif
}
