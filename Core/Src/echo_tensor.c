#include "echo_tensor.h"
#include "watchhand_fmcw.h"
#include <math.h>
#include <string.h>

enum { L = WATCHHAND_SAMPLES, SYNC = 16, SEARCH_STEP = 5 };
/* Calibration and inference never overlap. Reuse the model input storage. */
static union {
    int16_t calibration[(SYNC + 1) * L];
    EchoTensor tensor;
} work;
static int16_t reference[L], history[L + ECHO_LAGS - 1];
static float previous[ECHO_LAGS], inv_energy, best;
static unsigned collected, search, offset, skip, used, column;
static int have_previous;

const EchoTensor *Echo_Input(void)
{
    return &work.tensor;
}

static float correlation(const int16_t *x)
{
    int64_t dot = 0;
    for (unsigned i = 0; i < L; ++i)
        dot += (int32_t)x[i] * reference[i];
    return (float)dot * inv_energy;
}

void Echo_Reset(void)
{
    WatchHand_CopyReference(reference);
    int64_t energy = 0;
    for (unsigned i = 0; i < L; ++i)
        energy += (int32_t)reference[i] * reference[i];
    inv_energy = 1.0f / (float)energy;
    best = 0;
    collected = search = offset = skip = used = column = 0;
    have_previous = 0;
}

/* Same median absolute correlation as the notebook, spread over DMA ticks. */
static void calibrate(const int16_t *pcm)
{
    if (collected < (SYNC + 1) * L) {
        unsigned n = (SYNC + 1) * L - collected;
        if (n > ECHO_BLOCK) n = ECHO_BLOCK;
        memcpy(work.calibration + collected, pcm, n * sizeof(*pcm));
    } else {
        for (unsigned k = 0; k < SEARCH_STEP && search < L; ++k, ++search) {
            float sorted[SYNC];
            for (unsigned f = 0; f < SYNC; ++f) {
                float a = fabsf(correlation(work.calibration + f * L + search));
                unsigned j = f;
                while (j && sorted[j - 1] > a) {
                    sorted[j] = sorted[j - 1];
                    --j;
                }
                sorted[j] = a;
            }
            float score = 0.5f * (sorted[7] + sorted[8]);
            if (score > best) {
                best = score;
                offset = search;
            }
        }
    }
    collected += ECHO_BLOCK;
    if (search == L) {
        if (best == 0) { Echo_Reset(); return; }
        skip = (offset + L - collected % L) % L;
    }
}

int Echo_Process(const int16_t pcm[ECHO_BLOCK])
{
    if (search < L) {
        calibrate(pcm);
        return -1;
    }
    if (skip >= ECHO_BLOCK) {
        skip -= ECHO_BLOCK;
        return -1;
    }
    int ready = -1;
    for (unsigned i = skip; i < ECHO_BLOCK; ++i) {
        history[used++] = pcm[i];
        if (used != L + ECHO_LAGS - 1) continue;
        for (unsigned lag = 0; lag < ECHO_LAGS; ++lag) {
            float p = correlation(history + lag);
            if (have_previous) {
                work.tensor.input[0][lag][column] = p;
                work.tensor.input[1][lag][column] = fabsf(p) - fabsf(previous[lag]);
            }
            previous[lag] = p;
        }
        if (have_previous) {
            ready = (int)column;
            column = (column + 1) % ECHO_FRAMES;
        }
        have_previous = 1;
        used = ECHO_LAGS - 1;
        memmove(history, history + L, used * sizeof(*history));
    }
    skip = 0;
    return ready;
}
