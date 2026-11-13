#ifndef AUDIO_SERIAL_H
#define AUDIO_SERIAL_H

#include <stdint.h>

extern volatile uint32_t audio_uart_failures;
void AudioSerial_Start(void);
void AudioSerial_Task(void);

#endif
