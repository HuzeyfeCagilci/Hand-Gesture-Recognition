#ifndef WATCHHAND_FMCW_H
#define WATCHHAND_FMCW_H

#include "stm32l4xx_hal.h"

#define WATCHHAND_SAMPLES 600U
void WatchHand_CopyReference(int16_t *mono);

/* One 12.5 ms chirp repeated by SAI2 circular DMA, with no refill ISR. */
HAL_StatusTypeDef WatchHand_Start(SAI_HandleTypeDef *tx);

#endif
