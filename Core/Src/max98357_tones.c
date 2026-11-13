#include "max98357_tones.h"
#include <math.h>
#include <stdint.h>

#define HALF_FRAMES 256U
#define CHANNELS 2U
#define HALF_WORDS (HALF_FRAMES * CHANNELS)
#define BUFFER_WORDS (2U * HALF_WORDS)
#define LUT_BITS 10U
#define LUT_SIZE (1U << LUT_BITS)
#define PEAK_PCM 6400 /* Accented peak <=19.5% of signed 16-bit full scale. */

/* Istiklal Marsi, opening melody in E minor, quarter note = 80 BPM.
 * Monophonic transcription from Musa Cetiner's piano score:
 * https://www.kolaynota.com/wp-content/uploads/2020/03/Istiklal_Marsi_kolaypiyano.pdf
 * Include the rhythmic two-bar introduction and clip the full excerpt at 20 s.
 * MIDI note numbers use A4=69=440 Hz; durations are in microseconds.
 */
static const struct {
    uint8_t midi_note;
    uint32_t duration_us;
} melody[] = {
    /* Fanfare: dotted quarter + two sixteenths, repeated. */
    {71, 1125000U}, /* B4 */
    {71, 187500U},  /* B4 */
    {71, 187500U},  /* B4 */
    {71, 1125000U}, /* B4 */
    {71, 187500U},  /* B4 */
    {71, 187500U},  /* B4 */
    /* Four eighths, a quarter, then the lower vocal pickup. */
    {71, 375000U},  /* B4 */
    {71, 375000U},  /* B4 */
    {71, 375000U},  /* B4 */
    {71, 375000U},  /* B4 */
    {71, 750000U},  /* B4 */
    {59, 750000U},  /* B3, pickup at 5.25 s */
    {64, 750000U},  /* E4, main melody at 6 s */
    {66, 750000U},  /* F#4 */
    {67, 750000U},  /* G4 */
    {63, 562500U},  /* D#4 */
    {66, 187500U},  /* F#4 */
    {64, 2250000U}, /* E4 */
    {64, 750000U},  /* E4 */
    {69, 750000U},  /* A4 */
    {71, 750000U},  /* B4 */
    {72, 562500U},  /* C5 */
    {71, 187500U},  /* B4 */
    {68, 562500U},  /* G#4 */
    {71, 187500U},  /* B4 */
    {69, 2250000U}, /* A4 */
    {71, 250000U},  /* B4, eighth-note triplet */
    {70, 250000U},  /* A#4 */
    {71, 250000U},  /* B4 */
    {66, 750000U},  /* F#4 */
    {66, 1250000U}  /* F#4, tied continuation clipped at 20 s */
};
#define NOTE_COUNT (sizeof(melody) / sizeof(melody[0]))
static int16_t wave_lut[LUT_SIZE];
static int16_t audio[BUFFER_WORDS];
static SAI_HandleTypeDef *speaker;
static uint32_t phase, increments[NOTE_COUNT], note_ends[NOTE_COUNT];
static unsigned frequencies[NOTE_COUNT];
static uint32_t attack_frames, accent_frames, decay_frames, release_frames;
static uint32_t warmup_frames, total_frames;
static uint32_t generated_frames, played_frames;
static uint32_t generated_note;
static uint8_t started;

volatile int tone_state = TONE_IDLE;
volatile unsigned tone_current_hz = 0U;
volatile float tone_sample_rate_hz = 0.0f;

/* Each call generates one stereo frame. Integer-only ISR work. */
static int16_t next_sample(void)
{
    /* Repeat without adding the power-up silence each cycle. */
    if (generated_frames >= total_frames) {
        generated_frames = warmup_frames;
        generated_note = 0U;
    }
    uint32_t position = generated_frames++;
    if (position < warmup_frames) return 0;
    position -= warmup_frames;
    while (generated_note + 1U < NOTE_COUNT && position >= note_ends[generated_note])
        ++generated_note;
    uint32_t which = generated_note;
    uint32_t first = which == 0U ? 0U : note_ends[which - 1U];
    uint32_t local = position - first;
    if (local == 0U) phase = 0U;

    int32_t sample = wave_lut[phase >> (32U - LUT_BITS)];
    phase += increments[which]; /* unsigned wrap is intentional */

    /* A 1 ms attack, 20 ms accent, then 60 ms decay to 70% sustain.
     * Release stays smooth to articulate repeated notes without hard edges. */
    uint32_t gain_percent = 70U;
    if (local < accent_frames) {
        gain_percent = 100U;
    } else if (local < accent_frames + decay_frames) {
        gain_percent = 100U - 30U * (local - accent_frames) / decay_frames;
    }
    sample = sample * (int32_t)gain_percent / 100;
    if (local < attack_frames)
        sample = sample * (int32_t)local / (int32_t)attack_frames;
    uint32_t remaining = note_ends[which] - first - 1U - local;
    if (remaining < release_frames)
        sample = sample * (int32_t)remaining / (int32_t)release_frames;
    return (int16_t)sample;
}

static void fill_half(uint32_t offset)
{
    for (uint32_t i = 0; i < HALF_FRAMES; ++i) {
        int16_t value = next_sample();
        audio[offset + 2U * i] = value;
        audio[offset + 2U * i + 1U] = value;
    }
    __DMB();
}

static int configuration_ok(const SAI_HandleTypeDef *h)
{
    if (h == NULL || h->Instance != SAI2_Block_A || h->hdmatx == NULL)
        return 0;
    const DMA_InitTypeDef *d = &h->hdmatx->Init;
    return h->State == HAL_SAI_STATE_READY &&
        h->Init.AudioMode == SAI_MODEMASTER_TX &&
        h->Init.Synchro == SAI_ASYNCHRONOUS &&
        h->Init.SynchroExt == SAI_SYNCEXT_DISABLE &&
        h->Init.Protocol == SAI_FREE_PROTOCOL &&
        h->Init.DataSize == SAI_DATASIZE_16 &&
        h->Init.FirstBit == SAI_FIRSTBIT_MSB &&
        h->Init.ClockStrobing == SAI_CLOCKSTROBING_FALLINGEDGE &&
        h->Init.NoDivider == SAI_MASTERDIVIDER_ENABLE &&
        h->Init.Mckdiv <= 15U &&
        h->Init.MonoStereoMode == SAI_STEREOMODE &&
        h->Init.CompandingMode == SAI_NOCOMPANDING &&
        h->FrameInit.FrameLength == 64U &&
        h->FrameInit.ActiveFrameLength == 32U &&
        h->FrameInit.FSDefinition == SAI_FS_CHANNEL_IDENTIFICATION &&
        h->FrameInit.FSPolarity == SAI_FS_ACTIVE_LOW &&
        h->FrameInit.FSOffset == SAI_FS_BEFOREFIRSTBIT &&
        h->SlotInit.FirstBitOffset == 0U &&
        h->SlotInit.SlotNumber == 2U &&
        h->SlotInit.SlotSize == SAI_SLOTSIZE_32B &&
        (h->SlotInit.SlotActive & 3U) == 3U &&
        d->Direction == DMA_MEMORY_TO_PERIPH &&
        d->Mode == DMA_CIRCULAR &&
        d->MemInc == DMA_MINC_ENABLE &&
        d->PeriphInc == DMA_PINC_DISABLE &&
        d->MemDataAlignment == DMA_MDATAALIGN_HALFWORD &&
        d->PeriphDataAlignment == DMA_PDATAALIGN_HALFWORD;
}

HAL_StatusTypeDef Tone_Start(SAI_HandleTypeDef *tx)
{
    /* Start continuous playback once. Never silently restart active DMA. */
    if (started) return HAL_BUSY;
    if (!configuration_ok(tx)) {
        tone_state = TONE_ERROR;
        return HAL_ERROR;
    }

    /* Read the SAI2 kernel clock; DO NOT reconfigure PLL/RCC.
     * STM32L476: MCLK = kernel/(2*MCKDIV), Fs=MCLK/256.
     * MCKDIV=0 is the documented bypass special case. */
    uint32_t kernel = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SAI2);
    uint32_t divisor = tx->Init.Mckdiv ? 2U * tx->Init.Mckdiv : 1U;
    double fs = (double)kernel / ((double)divisor * 256.0);
    if (fs < 45000.0 || fs > 51000.0) {
        tone_state = TONE_ERROR;
        return HAL_ERROR;
    }
    speaker = tx;
    tone_sample_rate_hz = (float)fs;
    attack_frames = (uint32_t)(fs * 0.001 + 0.5);
    accent_frames = (uint32_t)(fs * 0.020 + 0.5);
    decay_frames = (uint32_t)(fs * 0.060 + 0.5);
    release_frames = (uint32_t)(fs * 0.008 + 0.5);
    warmup_frames = (uint32_t)(fs * 0.020 + 0.5);
    generated_frames = played_frames = phase = generated_note = 0U;
    uint32_t elapsed_us = 0U;
    for (uint32_t i = 0; i < NOTE_COUNT; ++i) {
        double hz = 440.0 * pow(2.0, ((double)melody[i].midi_note - 69.0) / 12.0);
        frequencies[i] = (unsigned)(hz + 0.5);
        increments[i] = (uint32_t)(hz * 4294967296.0 / fs + 0.5);
        elapsed_us += melody[i].duration_us;
        /* Round cumulative boundaries to avoid per-note timing drift. */
        note_ends[i] = (uint32_t)((double)elapsed_us * fs / 1000000.0 + 0.5);
    }
    total_frames = warmup_frames + note_ends[NOTE_COUNT - 1U];
    for (uint32_t i = 0; i < LUT_SIZE; ++i) {
        double angle = 6.283185307179586 * (double)i / LUT_SIZE;
        /* Bright, brass-like harmonics; normalize by the sum of amplitudes.
         * All floating-point work stays in startup, outside DMA callbacks. */
        double wave = (sin(angle) + 0.35 * sin(2.0 * angle) +
                       0.20 * sin(3.0 * angle)) / 1.55;
        wave_lut[i] = (int16_t)(PEAK_PCM * wave);
    }
    fill_half(0U);
    fill_half(HALF_WORDS);
    tone_current_hz = 0U;
    tone_state = TONE_PLAYING;
    started = 1U;
    HAL_StatusTypeDef result = HAL_SAI_Transmit_DMA(tx, (uint8_t *)audio,
                                                  (uint16_t)BUFFER_WORDS);
    if (result != HAL_OK) {
        started = 0U;
        tone_state = TONE_ERROR;
    }
    return result;
}

static void on_half_consumed(SAI_HandleTypeDef *h, uint32_t offset)
{
    if (h != speaker || !started || tone_state == TONE_ERROR) return;
    played_frames += HALF_FRAMES;
    if (played_frames >= total_frames) {
        /* Keep the position bounded and preserve the part past the boundary. */
        played_frames = warmup_frames + (played_frames - total_frames);
    }
    if (played_frames >= warmup_frames) {
        uint32_t position = played_frames - warmup_frames;
        uint32_t which = 0U;
        while (which + 1U < NOTE_COUNT && position >= note_ends[which]) ++which;
        tone_current_hz = frequencies[which];
    }
    /* Refill only the half DMA has finished reading. */
    fill_half(offset);
}

void Tone_TxHalfCallback(SAI_HandleTypeDef *h)
{
    on_half_consumed(h, 0U);
}

void Tone_TxCompleteCallback(SAI_HandleTypeDef *h)
{
    on_half_consumed(h, HALF_WORDS);
}

void Tone_SAIError(SAI_HandleTypeDef *h)
{
    if (h == speaker) {
        tone_state = TONE_ERROR;
        tone_current_hz = 0U;
    }
}
