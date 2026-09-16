#ifndef __DELAY_H
#define __DELAY_H

#include "stm32f10x.h"

void DWT_Init(void);
uint32_t DWT_Tick_Get(void);
void DWT_Delay_ms(uint32_t ms);
void DWT_Delay_us(uint32_t us);

#endif
