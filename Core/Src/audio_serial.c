#include "main.h"
#include "mic.h"
#include "audio_serial.h"
#include <stdio.h>

extern UART_HandleTypeDef huart2;
static uint32_t last_report;
volatile uint32_t audio_uart_failures;

void AudioSerial_Start(void)
{
    audio_uart_failures = 0U;
    Audio_StreamStart();
    last_report = HAL_GetTick();
}

void AudioSerial_Task(void)
{
    uint32_t now = HAL_GetTick();
    int due = (uint32_t)(now - last_report) >= 100U;
    Audio_StreamPoll(due);
    if (!due) return;
    last_report = now; /* No burst of catch-up messages after a long pause. */

    char line[64];
    int length;
    if (audio_status == AUDIO_PEAK_FOUND) {
        /* Fixed-point formatting avoids the newlib printf float option. */
        uint32_t tenths = (uint32_t)(detected_hz * 10.0f + 0.5f);
        length = snprintf(line, sizeof(line), "freq_hz=%lu.%lu,status=%d\r\n",
                          (unsigned long)(tenths / 10U),
                          (unsigned long)(tenths % 10U), audio_status);
    } else {
        length = snprintf(line, sizeof(line), "freq_hz=NA,status=%d\r\n", audio_status);
    }
    if (length <= 0 || (size_t)length >= sizeof(line) ||
        HAL_UART_Transmit(&huart2, (uint8_t *)line, (uint16_t)length, 10U) != HAL_OK)
        ++audio_uart_failures;
}
