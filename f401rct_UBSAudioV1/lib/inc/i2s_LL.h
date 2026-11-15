#ifndef I2S_LL_H
#define I2S_LL_H
#include "cmsis_armclang.h"
#include "stm32f4xx_ll_spi.h"
#include <stdint.h>
#include "stm32f4xx_ll_bus.h"
#include "stm32f4xx_ll_gpio.h"
#include "stm32f4xx_ll_dma.h"
#include "stm32f4xx_ll_rcc.h"
#include "cmsis_os2.h"


//Microphone L/R contact PB3
//(there is no available GND contact on the development board)
#define USE_PIN_FOR_MIC_LR
#ifdef USE_PIN_FOR_MIC_LR
__STATIC_FORCEINLINE void mic_pin_lr()
{

  LL_GPIO_InitTypeDef GPIO_InitStruct = {0};

  LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_GPIOB);

  LL_GPIO_ResetOutputPin(GPIOB, LL_GPIO_PIN_3);
  
  GPIO_InitStruct.Pin = LL_GPIO_PIN_3;
  GPIO_InitStruct.Mode = LL_GPIO_MODE_OUTPUT;
  GPIO_InitStruct.Speed = LL_GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.OutputType = LL_GPIO_OUTPUT_PUSHPULL;
  GPIO_InitStruct.Pull = LL_GPIO_PULL_NO;
  LL_GPIO_Init(GPIOB, &GPIO_InitStruct);
  LL_GPIO_ResetOutputPin(GPIOB, LL_GPIO_PIN_3);

}
#endif



#define DMA_BUF_LEN       128U
#define MONO_PER_BUF      (DMA_BUF_LEN / 2U)     // 64 samples = 4 ms
#define PREFILL_SAMPLES   384U                   // 6 * 64: between the start threshold (256) and the buffer size (512)

#define FLAG_BUF_A        0x01U
#define FLAG_BUF_B        0x02U


extern __IO int16_t buffer_dma_A[DMA_BUF_LEN];
extern __IO int16_t buffer_dma_B[DMA_BUF_LEN];
extern osThreadId_t g_mic_tid; 

void I2S_Init(void);
void testGetDataFromBufferAB(int16_t * arr);
void HSE_SetPLLI2S_16kHz(void);




#endif