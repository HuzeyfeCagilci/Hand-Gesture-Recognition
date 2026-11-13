/* NUCLEO-L476RG + 5 V HC-SR04, STM32Cube HAL.
 * Copy this file to Core/Src. Not a complete Cube project.
 * PA8 (D7): push-pull output, initial LOW, no pull.
 * PB10 (D6): GPIO input, no pull. ECHO through a voltage divider:
 * ECHO -> 1 kohm -> PB10 junction -> 2 kohm -> GND.
 * Sensor VCC -> board 5V; grounds common; TRIG -> PA8.
 * HSI16 system clock; AHB/APB1/APB2 prescalers /1.
 * TIM2: internal clock 16 MHz, PSC=15, ARR=0xFFFFFFFF, up,
 *       channels disabled, no interrupt, no DMA, autoreload preload off.
 * USART2: PA2 TX, PA3 RX, 115200 8N1, no flow control.
 * SYS debug: Serial Wire; HAL timebase: SysTick; no RTOS.
 * main.c USER CODE BEGIN PFP:
 *   void Sonar_Init(void);
 *   void Sonar_Test(void);
 * main.c USER CODE BEGIN 2 (after all MX_*_Init calls): Sonar_Init();
 * main.c USER CODE BEGIN 3 (inside existing while(1)): Sonar_Test();
 * Run continuously; breakpoints during measurement distort pulse timing.
 * This polling example blocks during measurement and the 70 ms pause.
 * Sources:
 * https://www.st.com/resource/en/user_manual/dm00105823.pdf
 * https://cdn.sparkfun.com/datasheets/Sensors/Proximity/HCSR04.pdf
 * Hardware operation and target compilation have not been verified here.
 */
#include "main.h"
#include <stdio.h>
#include <string.h>

extern TIM_HandleTypeDef htim2;
extern UART_HandleTypeDef huart2;

static uint32_t micros(void)
{
    return (uint32_t)__HAL_TIM_GET_COUNTER(&htim2);
}

static void delay_us(uint32_t us)
{
    uint32_t start = micros();
    while ((uint32_t)(micros() - start) < us) { }
}

static int wait_echo(GPIO_PinState target)
{
    uint32_t start = micros();
    while (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_10) != target) {
        if ((uint32_t)(micros() - start) >= 30000U)
            return 0;
    }
    return 1;
}

/* 0=OK; -1=ECHO stuck HIGH; -2=no rising edge; -3=no falling edge. */
static int measure_echo(uint32_t *pulse_us)
{
    if (!wait_echo(GPIO_PIN_RESET)) return -1;

    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_8, GPIO_PIN_RESET);
    delay_us(3);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_8, GPIO_PIN_SET);
    delay_us(10);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_8, GPIO_PIN_RESET);

    if (!wait_echo(GPIO_PIN_SET)) return -2;
    uint32_t start = micros();
    if (!wait_echo(GPIO_PIN_RESET)) return -3;
    *pulse_us = (uint32_t)(micros() - start);
    return 0;
}

void Sonar_Init(void)
{
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_8, GPIO_PIN_RESET);
    if (HAL_TIM_Base_Start(&htim2) != HAL_OK) Error_Handler();
    HAL_Delay(100);
    const char msg[] = "HC-SR04 test basladi\r\n";
    (void)HAL_UART_Transmit(&huart2, (uint8_t *)msg,
                            (uint16_t)(sizeof(msg) - 1U), 100);
}

void Sonar_Test(void)
{
    uint32_t pulse_us = 0;
    int status = measure_echo(&pulse_us);
    char msg[80];

    if (status == 0) {
        /* Datasheet approximation: cm = pulse_us / 58.
         * Integer mm avoids printf floating-point linker settings. */
        uint32_t mm = (pulse_us * 10U + 29U) / 58U;
        (void)snprintf(msg, sizeof(msg), "Mesafe: %lu.%lu cm | Echo: %lu us\r\n",
                       (unsigned long)(mm / 10U),
                       (unsigned long)(mm % 10U), (unsigned long)pulse_us);
    } else {
        (void)snprintf(msg, sizeof(msg), "Olcum hatasi: %d\r\n", status);
    }
    (void)HAL_UART_Transmit(&huart2, (uint8_t *)msg,
                            (uint16_t)strlen(msg), 100);
    HAL_Delay(70);
}
