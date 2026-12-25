/* Host-only HAL boundary test; genuine project/HAL types, fake registers and
 * DMA completion. Does not emulate the SAI serial interface or real hardware.
 */
#include "main.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifdef MIC_RANGE_TEST
#define TEST_MCKDIV 2U
#define TEST_HZ_TOLERANCE 0.5f
#else
#define TEST_MCKDIV 6U
#define TEST_HZ_TOLERANCE 0.25f
#endif
#define TEST_FS (344000000.0 / (7.0 * 2.0 * TEST_MCKDIV * 256.0))

static SAI_Block_TypeDef fake_sai;
static DMA_Channel_TypeDef fake_dma;
#undef SAI1_Block_A
#define SAI1_Block_A (&fake_sai)
#undef DMA2_Channel1
#define DMA2_Channel1 (&fake_dma)
#include "../Core/Src/mic.c"
#include "../Core/Src/audio_serial.c"

SAI_HandleTypeDef hsai_BlockA1;
UART_HandleTypeDef huart2;
static DMA_HandleTypeDef dma;
static uint32_t tick;
static unsigned stops, starts;
static int mode;
enum { TEST_SUCCESS, TEST_QUIET, TEST_START_FAIL, TEST_TIMEOUT, TEST_SAI_ERROR, TEST_DMA_ERROR, TEST_STOP_FAIL };
static int stream_test, uart_fail, delay_tick_call, irq_on_tick;
static unsigned reports;
static char reported_line[64];
static uint32_t *dma_words;

uint32_t HAL_RCCEx_GetPeriphCLKFreq(uint32_t selection)
{
    assert(selection == RCC_PERIPHCLK_SAI1);
    return 49142857U;
}

uint32_t HAL_GetTick(void)
{
    if (!stream_test) return tick++;
    if (irq_on_tick) {
        irq_on_tick = 0;
        uint32_t old_tick = tick++;
        HAL_SAI_RxCpltCallback(&hsai_BlockA1);
        return old_tick; /* IRQ updated its timestamp after the tick read. */
    }
    if (delay_tick_call > 0 && --delay_tick_call == 0) {
#ifdef MIC_RANGE_TEST
        tick += 90U; /* A full ~85 ms ring wrap can conceal NDTR movement. */
#else
        tick += 100U;
#endif
    }
    return tick;
}

HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef *h)
{
    assert(h == &dma);
    h->State = HAL_DMA_STATE_READY;
    h->ErrorCode = HAL_DMA_ERROR_NONE;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *h, const uint8_t *data,
                                  uint16_t size, uint32_t timeout)
{
    assert(h == &huart2 && size < sizeof(reported_line) && timeout == 10U);
    for (unsigned i = 0; i < size; ++i) reported_line[i] = (char)data[i];
    reported_line[size] = '\0';
    ++reports;
    return uart_fail ? HAL_TIMEOUT : HAL_OK;
}

HAL_StatusTypeDef HAL_SAI_DMAStop(SAI_HandleTypeDef *h)
{
    assert(h == &hsai_BlockA1);
    ++stops;
    h->State = HAL_SAI_STATE_READY;
    return mode == TEST_STOP_FAIL && stops == 2 ? HAL_ERROR : HAL_OK;
}

HAL_StatusTypeDef HAL_SAI_Receive_DMA(SAI_HandleTypeDef *h, uint8_t *data,
                                    uint16_t count)
{
    ++starts;
    assert(h == &hsai_BlockA1 && h->State == HAL_SAI_STATE_READY);
    if (h->hdmarx->Init.Mode == DMA_CIRCULAR) {
        assert(count == 8192U);
        fake_dma.CNDTR = count;
        dma_words = (uint32_t *)data;
        h->State = HAL_SAI_STATE_BUSY_RX;
        return HAL_OK;
    }
    assert(count == 12544U);
    if (mode == TEST_START_FAIL) return HAL_ERROR;
    h->State = HAL_SAI_STATE_BUSY_RX;
    if (mode == TEST_TIMEOUT) return HAL_OK;
    uint32_t *words = (uint32_t *)data;
    for (unsigned i = 0; i < count / 2U; ++i) {
        double frequency = i < 4224U ? 3000.0 : 1000.0;
        double amplitude = mode == TEST_QUIET && i >= 4224U ? 0.0 : 0.1;
        double phase = 6.2831853071795864769 * frequency * i /
                       TEST_FS;
        words[2U * i] = (uint32_t)(int32_t)lround(amplitude * sin(phase) *
                                                8388608.0) & 0x00ffffffU;
        words[2U * i + 1] = 0x007fffffU;
    }
    if (mode == TEST_SAI_ERROR || mode == TEST_DMA_ERROR) {
        h->ErrorCode = mode == TEST_SAI_ERROR ? HAL_SAI_ERROR_OVR : HAL_SAI_ERROR_DMA;
        dma.ErrorCode = mode == TEST_DMA_ERROR ? HAL_DMA_ERROR_TE : HAL_DMA_ERROR_NONE;
        HAL_SAI_ErrorCallback(h);
    } else {
        HAL_SAI_RxCpltCallback(h);
    }
    return HAL_OK;
}

static void setup(int next_mode)
{
    mode = next_mode;
    starts = stops = 0;
    tick = UINT32_MAX - 500U; /* Exercise unsigned timeout across wraparound. */
    fake_sai.CR1 = TEST_MCKDIV << SAI_xCR1_MCKDIV_Pos;
    fake_sai.IMR = 0xffU;
    dma = (DMA_HandleTypeDef){0};
    dma.Instance = DMA2_Channel1;
    dma.Parent = &hsai_BlockA1;
    dma.Init.Request = DMA_REQUEST_1;
    dma.Init.Direction = DMA_PERIPH_TO_MEMORY;
    dma.Init.Mode = DMA_NORMAL;
    dma.Init.MemInc = DMA_MINC_ENABLE;
    dma.Init.PeriphInc = DMA_PINC_DISABLE;
    dma.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
    dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
    hsai_BlockA1 = (SAI_HandleTypeDef){0};
    hsai_BlockA1.Instance = SAI1_Block_A;
    hsai_BlockA1.Init.AudioMode = SAI_MODEMASTER_RX;
    hsai_BlockA1.Init.Synchro = SAI_ASYNCHRONOUS;
    hsai_BlockA1.Init.NoDivider = SAI_MASTERDIVIDER_ENABLE;
    hsai_BlockA1.Init.DataSize = SAI_DATASIZE_24;
    hsai_BlockA1.Init.MonoStereoMode = SAI_STEREOMODE;
    hsai_BlockA1.FrameInit.FrameLength = 64;
    hsai_BlockA1.FrameInit.ActiveFrameLength = 32;
    hsai_BlockA1.FrameInit.FSPolarity = SAI_FS_ACTIVE_LOW;
    hsai_BlockA1.FrameInit.FSOffset = SAI_FS_BEFOREFIRSTBIT;
    hsai_BlockA1.SlotInit.SlotNumber = 2;
    hsai_BlockA1.SlotInit.SlotSize = SAI_SLOTSIZE_32B;
    hsai_BlockA1.SlotInit.SlotActive = SAI_SLOTACTIVE_ALL;
    hsai_BlockA1.hdmarx = &dma;
}

static void stream_signal(unsigned written_frames, double amplitude)
{
    const double fs = TEST_FS;
    for (unsigned n = written_frames - 4096U; n < written_frames; ++n) {
        unsigned slot = 2U * (n % 4096U);
        double phase = 6.2831853071795864769 * 1000.0 * n / fs;
        dma_words[slot] = (uint32_t)(int32_t)lround(amplitude * sin(phase) *
                                                  8388608.0) & 0x00ffffffU;
        dma_words[slot + 1U] = 0x007fffffU;
    }
    fake_dma.CNDTR = 8192U - 2U * (written_frames % 4096U);
}

static void test_serial_stream(void)
{
    stream_test = 1;
    setup(TEST_SUCCESS);
    tick = 1000;
    AudioSerial_Start();
    assert(dma.Init.Mode == DMA_CIRCULAR && starts == 1);
    tick = 1099;
    AudioSerial_Task();
    assert(reports == 0);
    tick = 1100;
    AudioSerial_Task();
    assert(reports == 1 && strcmp(reported_line, "freq_hz=NA,status=1\r\n") == 0);
    HAL_SAI_RxCpltCallback(&hsai_BlockA1);
    tick = 1200;
    AudioSerial_Task();
    assert(reports == 2 && audio_status == AUDIO_RECORDING);
    HAL_SAI_RxCpltCallback(&hsai_BlockA1);
    /* Wrapped window and a partial next frame (LEFT only) at DMA head. */
    stream_signal(8192U + 777U, 0.1);
    --fake_dma.CNDTR;
    tick = 1299;
    AudioSerial_Task();
    assert(reports == 2);
    tick = 1300;
    AudioSerial_Task();
    assert(reports == 3 && audio_status == AUDIO_PEAK_FOUND);
    assert(fabsf(detected_hz - 1000.0f) < TEST_HZ_TOLERANCE);
    float sent_hz;
    int sent_status;
    assert(sscanf(reported_line, "freq_hz=%f,status=%d", &sent_hz, &sent_status) == 2);
    assert(fabsf(sent_hz - 1000.0f) < TEST_HZ_TOLERANCE + 0.1f && sent_status == 2);
    irq_on_tick = 1;
    Audio_StreamPoll(0);
    assert(audio_status == AUDIO_PEAK_FOUND); /* No false timeout from IRQ race. */
    stream_signal(8192U + 777U + 1600U, 0.0);
    tick = 1400;
    AudioSerial_Task();
    assert(reports == 4 && strcmp(reported_line, "freq_hz=NA,status=3\r\n") == 0);
    uart_fail = 1;
    tick = 1500;
    AudioSerial_Task();
    assert(audio_uart_failures == 1U);
    uart_fail = 0;
    hsai_BlockA1.ErrorCode = HAL_SAI_ERROR_OVR;
    HAL_SAI_ErrorCallback(&hsai_BlockA1);
    tick = 1501;
    AudioSerial_Task(); /* Hardware errors stop acquisition even between reports. */
    assert(audio_status == AUDIO_CAPTURE_ERROR && detected_hz == 0.0f && reports == 5);
    tick = 1600;
    AudioSerial_Task();
    assert(reports == 6 && strcmp(reported_line, "freq_hz=NA,status=-4\r\n") == 0);
    Audio_StreamStop();
    assert(dma.Init.Mode == DMA_NORMAL);

    setup(TEST_SUCCESS);
    tick = UINT32_MAX - 50U;
    AudioSerial_Start();
    tick += 99U;
    AudioSerial_Task();
    assert(reports == 6);
    ++tick;
    AudioSerial_Task();
    assert(reports == 7); /* Report cadence survives SysTick wraparound. */
    tick += 650U;
    AudioSerial_Task();
    assert(audio_status == AUDIO_TIMEOUT && detected_hz == 0.0f);
    Audio_StreamStop();

    setup(TEST_SUCCESS);
    Audio_StreamStart();
    HAL_SAI_RxCpltCallback(&hsai_BlockA1);
    HAL_SAI_RxCpltCallback(&hsai_BlockA1);
    stream_signal(8192U, 0.1);
    delay_tick_call = 2; /* Reject a delayed copy even with no net NDTR movement. */
    Audio_StreamPoll(1);
    assert(audio_status == AUDIO_CAPTURE_ERROR && detected_hz == 0.0f);
    Audio_StreamStop();
    stream_test = 0;
    puts("PASS: circular capture, startup, overlapping/wrapped windows, partial frame, 100 ms UART, quiet/error NA, UART failure, timeout, clock wrap, delayed-copy rejection");
}

int main(void)
{
#ifdef MIC_RANGE_TEST
    setup(TEST_SUCCESS);
    Audio_MeasureOnce();
    assert(audio_status == AUDIO_CONFIG_ERROR && starts == 0);
#else
    setup(TEST_SUCCESS);
    Audio_MeasureOnce();
    assert(audio_status == AUDIO_PEAK_FOUND);
    assert(fabsf(detected_hz - 1000.0f) < TEST_HZ_TOLERANCE);
    assert(fabsf(audio_sample_rate_hz - (float)TEST_FS) < 0.01f);
    assert(starts == 1 && stops == 2 && fake_sai.IMR == 0);
    const int modes[] = {TEST_QUIET, TEST_START_FAIL, TEST_TIMEOUT, TEST_SAI_ERROR, TEST_DMA_ERROR, TEST_STOP_FAIL};
    const int statuses[] = {AUDIO_QUIET, AUDIO_DMA_START_ERROR, AUDIO_TIMEOUT,
                            AUDIO_CAPTURE_ERROR, AUDIO_CAPTURE_ERROR,
                            AUDIO_STOP_ERROR};
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
        setup(modes[i]);
        Audio_MeasureOnce();
        assert(audio_status == statuses[i]);
        assert(detected_hz == 0.0f);
        assert(starts == 1 && stops == 2 && fake_sai.IMR == 0);
    }
    setup(TEST_SUCCESS);
    Audio_MeasureOnce(); /* No stale error/completion flags after failed calls. */
    assert(audio_status == AUDIO_PEAK_FOUND);
    setup(TEST_SUCCESS);
    hsai_BlockA1.hdmarx = NULL;
    Audio_MeasureOnce();
    assert(audio_status == AUDIO_CONFIG_ERROR && starts == 0 && detected_hz == 0);
    setup(TEST_SUCCESS);
    hsai_BlockA1.Init.MonoStereoMode = SAI_MONOMODE;
    Audio_MeasureOnce();
    assert(audio_status == AUDIO_CONFIG_ERROR && starts == 0);
    puts("PASS: one DMA, startup discard, nominal Fs, quiet, start/stop/SAI/DMA errors, timeout+wrap, retry, config");
#endif
    test_serial_stream();
    return 0;
}
