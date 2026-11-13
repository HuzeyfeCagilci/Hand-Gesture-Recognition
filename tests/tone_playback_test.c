/* Exercise real tone generation/callbacks; fake only the HAL DMA boundary. */
#include "max98357_tones.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#undef __DMB
#define __DMB() ((void)0)
#include "../Core/Src/max98357_tones.c"

static int16_t *output;
static unsigned dma_starts;
uint32_t HAL_RCCEx_GetPeriphCLKFreq(uint32_t selection)
{
    assert(selection == RCC_PERIPHCLK_SAI2);
    return 49142857U;
}
HAL_StatusTypeDef HAL_SAI_Transmit_DMA(SAI_HandleTypeDef *h, uint8_t *data, uint16_t count)
{
    assert(h != NULL && count == 1024U);
    output = (int16_t *)data;
    ++dma_starts;
    return HAL_OK;
}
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
    assert(Tone_Start(&h) == HAL_OK);
    assert(Tone_Start(&h) == HAL_BUSY);
    const unsigned lead = 960U;
    /* Twenty seconds at the nominal clock-derived 47991.071 Hz. */
    const unsigned cycle = 959821U;
    const unsigned end = lead + 3U * cycle;
    int16_t *reference = calloc(cycle, sizeof(*reference));
    assert(reference != NULL);
    unsigned nonzero = 0;
    unsigned intro_crossings = 0, pickup_crossings = 0, melody_crossings = 0;
    unsigned late_a_crossings = 0, late_fs_crossings = 0;
    int peak = 0, attack_peak = 0, sustain_peak = 0, early_peak = 0;
    int16_t previous = 0;
    for (unsigned frame = 0; frame < end; ++frame) {
        unsigned slot = frame % 512U;
        int16_t sample = output[2U * slot];
        assert(sample == output[2U * slot + 1U]);
        if (frame < lead) {
            assert(sample == 0);
        } else {
            unsigned offset = frame - lead;
            if (offset < cycle) {
                reference[offset] = sample;
                nonzero += sample != 0;
                int magnitude = abs(sample);
                if (magnitude > peak) peak = magnitude;
                if (offset < 960U && magnitude > attack_peak) attack_peak = magnitude;
                if (offset < 72U && magnitude > early_peak) early_peak = magnitude;
                if (offset >= 7199U && offset < 9598U && magnitude > sustain_peak)
                    sustain_peak = magnitude;
                /* Score at 80 BPM: B4 fanfare, B3 pickup at 5.25 s,
                 * E4 at 6 s. Count crossings in 0.4 s interior windows. */
                if (previous <= 0 && sample > 0) {
                    if (offset >= 4799U && offset < 23995U) ++intro_crossings;
                    if (offset >= 259152U && offset < 278348U) ++pickup_crossings;
                    if (offset >= 292746U && offset < 311942U) ++melody_crossings;
                    if (offset >= 734263U && offset < 753460U) ++late_a_crossings;
                    if (offset >= 916629U && offset < 935826U) ++late_fs_crossings;
                }
                previous = sample;
            } else if (sample != reference[offset % cycle]) {
                printf("FAIL: repeated audio differs at frame %u\n", frame);
                free(reference);
                return 1;
            }
        }
        if (slot == 255U) Tone_TxHalfCallback(&h);
        if (slot == 511U) Tone_TxCompleteCallback(&h);
        if (tone_state != TONE_PLAYING) {
            printf("FAIL: playback stopped at frame %u (state %d)\n", frame, tone_state);
            free(reference);
            return 1;
        }
    }
    assert(nonzero > cycle / 2U);
    assert(dma_starts == 1U);
    /* Stronger accented attacks, fast onset, and ample 16-bit headroom. */
    assert(attack_peak > 4000 && early_peak > 2500);
    assert(sustain_peak > 2500 && attack_peak * 10 > sustain_peak * 13);
    assert(peak < 8000);
    if (intro_crossings < 197U || intro_crossings > 199U ||
        pickup_crossings < 98U || pickup_crossings > 100U ||
        melody_crossings < 131U || melody_crossings > 133U ||
        late_a_crossings < 175U || late_a_crossings > 177U ||
        late_fs_crossings < 147U || late_fs_crossings > 149U) {
        printf("FAIL: score crossings B4=%u B3=%u E4=%u A4=%u F#4=%u\n",
               intro_crossings, pickup_crossings, melody_crossings,
               late_a_crossings, late_fs_crossings);
        free(reference);
        return 1;
    }
    /* The first fanfare attack repeats after a dotted quarter (1.125 s).
     * Verify its fade and new attack, not merely a sustained B4. */
    assert(abs(reference[53989U]) < 50 && abs(reference[53990U]) < 50);
    int before_peak = 0, after_peak = 0;
    for (unsigned i = 100U; i < 500U; ++i) {
        int before = abs(reference[53990U - i]);
        int after = abs(reference[53990U + i]);
        if (before > before_peak) before_peak = before;
        if (after > after_peak) after_peak = after;
    }
    assert(before_peak > 1000 && after_peak > 1000);
    SAI_HandleTypeDef unrelated = {0};
    Tone_SAIError(&unrelated);
    assert(tone_state == TONE_PLAYING);
    Tone_SAIError(&h);
    assert(tone_state == TONE_ERROR && tone_current_hz == 0U);
    free(reference);
    puts("PASS: 20-second intro+melody loops, strong fast attacks, no clipping, score pitches, identical stereo, one DMA start, error routing");
    return 0;
}
