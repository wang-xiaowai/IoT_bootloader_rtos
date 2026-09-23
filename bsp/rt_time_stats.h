#ifndef RT_TIME_STATS_H_
#define RT_TIME_STATS_H_

#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"

/*
 * FreeRTOS 运行时统计的时基，以及 CPU 占用率的调试打印。
 *
 * 前两个函数是给内核用的，不是业务接口：FreeRTOSConfig.h 把
 *     portCONFIGURE_TIMER_FOR_RUN_TIME_STATS()
 *     portGET_RUN_TIME_COUNTER_VALUE()
 * 两个宏指向它们。前者由 vTaskStartScheduler() 在启动调度器前一刻调用，
 * 后者由每次任务切换以及 uxTaskGetSystemState() 调用。
 */

/* 配置并启动 TIM2 做统计时基。由 vTaskStartScheduler() 调用，不要自己调。 */
void     vRunTimeStatsTimerInit(void);

/* 返回 32 位微秒计数。由内核调用。 */
uint32_t vGetRunTimeCounter(void);

/* ISR 任务通知学习实验：注册由 TIM2 周期唤醒的任务。 */
void vRunTimeStatsSetNotifyTask(TaskHandle_t task);

/* Watch 观察量：已发送通知数，以及需要在 ISR 退出时切换任务的次数。 */
extern volatile uint32_t g_notify_isr_count;
extern volatile uint32_t g_notify_isr_yield_count;

/* 按键触发的调试打印：各任务 CPU 占用率。 */
void dump_cpu_usage(void);

#endif
