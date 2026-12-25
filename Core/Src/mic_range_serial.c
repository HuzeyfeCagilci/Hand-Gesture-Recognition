/* Test-only CSV reporter; normal audio_serial.c and its format stay intact. */
#include "main.h"
#include "mic.h"
#include "audio_serial.h"
#include "max98357_tones.h"
#include "mic_range_test.h"
#include <math.h>
#include <stdio.h>

extern UART_HandleTypeDef huart2;
static const uint16_t targets[] = MIC_RANGE_FREQUENCIES;
static uint32_t last_report;
volatile uint32_t audio_uart_failures;

static void send(const char *data, int length, size_t capacity)
{
    if (length <= 0 || (size_t)length >= capacity ||
        HAL_UART_Transmit(&huart2, (const uint8_t *)data, (uint16_t)length, 20U) != HAL_OK)
        ++audio_uart_failures;
}
void AudioSerial_Start(void)
{
    static const char header[] = "range_step,target_hz,measured_hz,rms_ppm,status,settled,"
        "tone_state,mic_sai_error,mic_dma_error,tx_sai_error,tx_dma_error,sample_rate_hz\r\n";
    audio_uart_failures = 0U;
    Audio_StreamStart();
    last_report = HAL_GetTick();
    send(header, (int)sizeof(header) - 1, sizeof(header));
}
void AudioSerial_Task(void)
{
    uint32_t now = HAL_GetTick();
    int due = (uint32_t)(now - last_report) >= 100U;
    Audio_StreamPoll(due);
    if (!due) return;
    last_report = now;
    uint32_t position = tone_range_position;
    uint32_t step = position >> 24U, frame = position & 0x00ffffffU;
    uint32_t tx_sai, tx_dma;
    ToneRange_GetErrors(&tx_sai, &tx_dma);
    unsigned target = step < sizeof(targets) / sizeof(targets[0]) ? targets[step] : 0U;
    /* Exclude old FFT windows at transitions and the end fade. */
    int settled = tone_sample_rate_hz > 0.0f &&
        frame >= (uint32_t)(tone_sample_rate_hz * 0.300f) &&
        frame < (uint32_t)(tone_sample_rate_hz * 2.900f);
    char measured[24] = "NA", line[192];
    if (audio_status == AUDIO_PEAK_FOUND && isfinite(detected_hz) && detected_hz >= 0.0f) {
        uint32_t tenths = (uint32_t)(detected_hz * 10.0f + 0.5f);
        (void)snprintf(measured, sizeof(measured), "%lu.%lu",
            (unsigned long)(tenths / 10U), (unsigned long)(tenths % 10U));
    }
    uint32_t rms = isfinite(audio_rms) && audio_rms >= 0.0f ?
        (uint32_t)(audio_rms * 1000000.0f + 0.5f) : 0U;
    uint32_t fs = (uint32_t)(audio_sample_rate_hz + 0.5f);
    int n = snprintf(line, sizeof(line), "%lu,%u,%s,%lu,%d,%d,%d,%lu,%lu,%lu,%lu,%lu\r\n",
        (unsigned long)step, target, measured, (unsigned long)rms, audio_status,
        settled, tone_state, (unsigned long)audio_sai_error, (unsigned long)audio_dma_error,
        (unsigned long)tx_sai, (unsigned long)tx_dma, (unsigned long)fs);
    send(line, n, sizeof(line));
}
