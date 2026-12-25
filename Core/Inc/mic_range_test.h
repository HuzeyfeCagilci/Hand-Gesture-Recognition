#ifndef MIC_RANGE_TEST_H
#define MIC_RANGE_TEST_H

#include <stdint.h>

/* Step zero is a noise baseline. Every step lasts three seconds. */
#define MIC_RANGE_FREQUENCIES {0U, 20U, 30U, 40U, 50U, 75U, 100U, 150U, \
    200U, 300U, 500U, 750U, 1000U, 1500U, 2000U, 3000U, 4000U, 5000U, \
    6000U, 7500U, 10000U, 12000U, 14000U, 16000U, 18000U, 20000U}
#define MIC_RANGE_FIXED_HZ 18000U
#define MIC_RANGE_FIXED_STEP 24U

/* One atomic 32-bit publication: step in bits 31:24, played frame in 23:0. */
extern volatile uint32_t tone_range_position;
void ToneRange_GetErrors(uint32_t *sai, uint32_t *dma);

#endif
