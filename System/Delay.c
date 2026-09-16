#include "stm32f10x.h"

#define	DEM_CR			*(volatile uint32_t*)0xE000EDFC		//调试及监控控制寄存器
#define	DWT_CYCCNT	*(volatile uint32_t*)0xE0001004		//使能CYCCNT寄存器之前，先清0
#define	DWT_CR			*(volatile uint32_t*)0xE0001000		//使能CYCCNT寄存器
//使能位
#define DEM_CR_TRCEENA	(1<<24)
#define DWT_CR_CYCCNTENA (1<<0)	

void DWT_Init(void)
{
	DEM_CR|=(uint32_t)DEM_CR_TRCEENA;//跟踪系统使能位
	DWT_CYCCNT = (uint32_t)0u;//使能CYCCNT寄存器之前，先清0。
	DWT_CR|=(uint32_t)DWT_CR_CYCCNTENA;//使能CYCCNT寄存器，由DWT_CTRL的位0控制，写1使能。
}

uint32_t DWT_Tick_Get(void)
{
	return (uint32_t)DWT_CYCCNT;	//返回计数值
}

void DWT_Delay_ms(uint32_t ms)
{
	uint32_t start,target_tick;
	target_tick = ms*(SystemCoreClock/1000);		//改用乘法而不是除法，1000/systemcoreclock为0，算法永远出错
	start = DWT_Tick_Get();
	while(DWT_Tick_Get()-start<target_tick);		//不用担心溢出问题，无符号数自己会模 2^32 运算
}

void DWT_Delay_us(uint32_t us)
{
	uint32_t start,target_tick;
	target_tick = us*(SystemCoreClock/1000000);
	start = DWT_Tick_Get();
	while(DWT_Tick_Get()-start<target_tick);
}
