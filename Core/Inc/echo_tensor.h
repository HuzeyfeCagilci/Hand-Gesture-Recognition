#ifndef ECHO_TENSOR_H
#define ECHO_TENSOR_H

#include <stdint.h>

enum { ECHO_LAGS = 60, ECHO_FRAMES = 160, ECHO_BLOCK = 480 };
typedef struct {
    float input[2][ECHO_LAGS][ECHO_FRAMES];
} EchoTensor;

void Echo_Reset(void);
/* One filtered DMA half. Returns a column index or -1 if none is ready.
 * At index ECHO_FRAMES - 1 the complete input is valid until the next call. */
int Echo_Process(const int16_t pcm[ECHO_BLOCK]);
const EchoTensor *Echo_Input(void);

#endif
