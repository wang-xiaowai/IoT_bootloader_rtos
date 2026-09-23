#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include "usart.h"
#include "rt_time_stats.h"

/*
 * 运行时统计时基：TIM2。
 *
 * 为什么必须自己搭一个 32 位计数器 —— FreeRTOS-Kernel/tasks.c 的
 * vTaskSwitchContext() 里写着：
 *
 *     "there is no overflow protection here so count values are only
 *      valid until the timer overflows"
 *
 * 因为占用率是拿「各任务累加的运行时间」除以「计数器原始快照」。
 * 计数器一回绕，分母归零重来、分子继续涨，算出来就是大于 100% 的鬼数。
 *
 * STM32F103 的 TIM2~TIM5 全是 16 位，单靠它数不了多久：
 *     10 kHz -> 16 位只能数 6.5 s   （还要 153 Hz 的中断，且依然数不长）
 *      1 MHz -> 16 位能数 65.5 ms  （中断降到 15.26 Hz）
 * 所以用 1 MHz + 溢出中断把高位补上，拼成 32 位：
 *     1 MHz 下 2^32 us = 71.6 分钟才回绕。
 *
 * TIM2 时钟 = 72 MHz：SYSCLK 72 MHz，APB1 = HCLK/2 = 36 MHz，
 * 但 APB1 预分频 != 1 时定时器时钟是它的 2 倍，回到 72 MHz。
 * 预分频 72 -> 计数频率 1 MHz。
 */
static volatile uint32_t g_rt_hi = 0;
static TaskHandle_t g_notify_task = NULL;

volatile uint32_t g_notify_isr_count = 0;
volatile uint32_t g_notify_isr_yield_count = 0;

void vRunTimeStatsSetNotifyTask(TaskHandle_t task)
{
	g_notify_task = task;
}

void TIM2_IRQHandler(void)
{
	BaseType_t xHigherPriorityTaskWoken = pdFALSE;

	if(TIM_GetITStatus(TIM2,TIM_IT_Update)!=RESET)
	{
		TIM_ClearITPendingBit(TIM2,TIM_IT_Update);
		g_rt_hi++;

		/*
		 * TIM2 每 65.536 ms 溢出一次。每 16 次才通知，既得到约 1 s 的
		 * 可观察节拍，也避免学习实验频繁抢占现有业务任务。
		 */
		if(((g_rt_hi & 0x0FU) == 0U) && (g_notify_task != NULL))
		{
			vTaskNotifyGiveFromISR(g_notify_task,&xHigherPriorityTaskWoken);
			g_notify_isr_count++;

			if(xHigherPriorityTaskWoken != pdFALSE)
			{
				g_notify_isr_yield_count++;
			}
		}
	}

	/* 这里只挂起 PendSV；真正的上下文切换要等当前 TIM2 ISR 退出。 */
	portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

uint32_t vGetRunTimeCounter(void)
{
	uint32_t hi;
	uint16_t lo;

	/*
	 * 读 CNT 前后各取一次高位，不一致说明读的中间刚好溢出，重来。
	 * 少了这个自洽窗口就可能读到「旧高位 + 新低位」的错值。
	 */
	do
	{
		hi = g_rt_hi;
		lo = (uint16_t)TIM2->CNT;
	}while(hi != g_rt_hi);

	return (hi<<16) | lo;
}

void vRunTimeStatsTimerInit(void)
{
	TIM_TimeBaseInitTypeDef tim;
	NVIC_InitTypeDef        nvic;
	RCC_ClocksTypeDef       clk;
	uint32_t                tim_clk;

	RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2,ENABLE);

	/* 从 RCC 现算而不是写死 72 MHz：以后改时钟配置这里不会悄悄算错。 */
	RCC_GetClocksFreq(&clk);
	tim_clk = ((RCC->CFGR & RCC_CFGR_PPRE1) == RCC_CFGR_PPRE1_DIV1)
	          ? clk.PCLK1_Frequency
	          : clk.PCLK1_Frequency * 2U;

	TIM_TimeBaseStructInit(&tim);
	tim.TIM_Prescaler     = (uint16_t)(tim_clk/1000000U - 1U);   /* -> 1 MHz */
	tim.TIM_Period        = 0xFFFFU;
	tim.TIM_CounterMode   = TIM_CounterMode_Up;
	tim.TIM_ClockDivision = TIM_CKD_DIV1;
	TIM_TimeBaseInit(TIM2,&tim);

	TIM_ClearITPendingBit(TIM2,TIM_IT_Update);
	TIM_ITConfig(TIM2,TIM_IT_Update,ENABLE);

	/*
	 * 抢占优先级给 10，两个考虑：
	 *
	 * 1) 必须「数字 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)」。
	 *    内核的临界区是靠写 BASEPRI=5<<4 实现的，它会屏蔽所有优先级
	 *    数字 >= 5 的中断。数字比 5 小的中断能直接穿过临界区。这个 ISR
	 *    本来就只改自己一个变量、不碰内核数据，但放在这条线以下更省心。
	 * 2) 数字要「>= 6」，也就是不高于 USART2（它在 Hardware/usart.c 里是 6），
	 *    免得抢串口中断的时机。
	 *
	 * 顺带一提：SysTick 和 PendSV 都在最低的 15，所以 10 比它们高。
	 * 这没问题 —— 它们不是临界区，被这个 15.26 Hz 的中断偶尔插一下无所谓。
	 */
	nvic.NVIC_IRQChannel                   = TIM2_IRQn;
	nvic.NVIC_IRQChannelPreemptionPriority = 10;
	nvic.NVIC_IRQChannelSubPriority        = 0;
	nvic.NVIC_IRQChannelCmd                = ENABLE;
	NVIC_Init(&nvic);

	TIM_Cmd(TIM2,ENABLE);
}

/* ---------------------------------------------------------------------------
 * 调试打印：各任务 CPU 占用率
 * ------------------------------------------------------------------------ */

/*
 * 数组要装得下所有任务，装不下时 uxTaskGetSystemState 会一个都不填、
 * 直接返回 0。现在实际是 7 个应用任务 + idle = 8 个，留点余量给以后加任务。
 * configUSE_TIMERS 是 0，所以没有定时器服务任务。
 */
#define RT_STATUS_SLOTS 10U

static TaskStatus_t s_status[RT_STATUS_SLOTS];
static char         s_buf[96];

void dump_cpu_usage(void)
{
	UBaseType_t n,i;
	configRUN_TIME_COUNTER_TYPE total = 0;

	/*
	 * 直接调 uxTaskGetSystemState，而不是 vTaskGetRunTimeStats：
	 * 后者内部有一次 pvPortMalloc(任务数 * sizeof(TaskStatus_t))，
	 * 约 320 B 的临时堆分配。堆只有几 KB，能省则省；FreeRTOS 自己的
	 * 注释也建议生产环境直接调前者拿原始数据。
	 */
	n = uxTaskGetSystemState(s_status,RT_STATUS_SLOTS,&total);

	/*
	 * total 的单位是微秒。小于 100 时下面那句 total/=100 会算出 0，
	 * 循环里再拿它当除数就是除零。
	 *
	 * 注意失败模式：C 里除零是未定义行为，但 ARMv7-M 的 UDIV 在
	 * CCR.DIV_0_TRP=0 时只是返回 0，不产生任何异常。本工程从没写过
	 * CCR（core_cm3.h 只定义了 SCB_CCR_DIV_0_TRP_Msk，没人用它），
	 * 所以这里**不会** HardFault —— 症状是打出一片 0% 的鬼数。
	 * 更坏：不崩就没有现场，比崩了难查。
	 *
	 * 官方示例没有这个保护，照抄会埋雷（开机头 100 us 内按键就会踩到）。
	 *
	 * 另外 n == 0 时 total 根本没被写过（uxTaskGetSystemState 只在
	 * 数组装得下时才填它），所以上面必须初始化成 0。
	 */
	if(n == 0U || total < 100U)
	{
		usart_print("[cpu] no stats\n");
		return;
	}

	total /= 100U;      /* 先除 100，避免后面乘 100 时溢出 */

	/*
	 * 注意各任务百分比加起来会略小于 100%：内核只在切换时把本次运行时间
	 * 累加进 ulRunTimeCounter（tasks.c 的 vTaskSwitchContext），所以当前
	 * 正在跑的那个任务拿到的还是上次切出时的旧值。
	 */
	for(i = 0U; i < n; i++)
	{
		sprintf(s_buf,"%-12s %10lu %3lu%%\n",
		        s_status[i].pcTaskName,
		        (unsigned long)s_status[i].ulRunTimeCounter,
		        (unsigned long)(s_status[i].ulRunTimeCounter / total));
		usart_print(s_buf);
	}
}
