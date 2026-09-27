/*
 * FreeRTOSConfig.h —— RTOS 学习工程的 FreeRTOS 配置
 *
 * 目标芯片 : STM32F103C8（Cortex-M3，72 MHz，20 KB SRAM，64 KB Flash）
 * 内核版本 : FreeRTOS-Kernel V10.5.1，移植层 portable/GCC/ARM_CM3
 *
 * 与工程其他源文件一样是 UTF-8 无 BOM，中文注释可以直接写。
 */

#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* 提供 SystemCoreClock 和 __NVIC_PRIO_BITS */
#include "stm32f10x.h"

/* ---------------------------------------------------------------------------
 * 调度器行为
 * ------------------------------------------------------------------------ */

/* 必须填真实的系统主频。写死一个错的值会让 tick 和所有延时按同一个比例
 * 一起错，表面上"都能跑"，只是速度不对，极其难查。 */
#define configCPU_CLOCK_HZ                      ( SystemCoreClock )

/* 1 tick = 1 ms。这是故意定的：裸机版用 g_sys_tick 以毫秒计时，
 * tick 定成 1000 Hz 之后，那部分代码搬过来语义完全不变。 */
#define configTICK_RATE_HZ                      ( ( TickType_t ) 1000 )

#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
/* Cortex-M3 有 CLZ 指令，开了之后选下一个任务是一条指令的事。
 * 保持移植层的默认值 1；它要求 configMAX_PRIORITIES <= 32。 */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1

/* 6 个优先级：0 给空闲任务，1~5 给应用任务。 */
#define configMAX_PRIORITIES                    ( 6 )

#define configMINIMAL_STACK_SIZE                ( ( unsigned short ) 128 )  /* 512 B */

#define configMAX_TASK_NAME_LEN                 ( 12 )
#define configUSE_16_BIT_TICKS                  0
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_TASK_NOTIFICATIONS            1
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           1
#define configQUEUE_REGISTRY_SIZE               0

/* 事件组 FromISR 依赖定时器服务任务。 */
#define configUSE_TIMERS                        1
#define configTIMER_TASK_PRIORITY               4
#define configTIMER_QUEUE_LENGTH                5
#define configTIMER_TASK_STACK_DEPTH            64
#define INCLUDE_xTimerPendFunctionCall          1

/* ---------------------------------------------------------------------------
 * 内存
 * ------------------------------------------------------------------------ */

#define configSUPPORT_STATIC_ALLOCATION         0
#define configSUPPORT_DYNAMIC_ALLOCATION        1

/* heap_4，从 20 KB 里划出来。五个应用任务加空闲任务实测约 4.4 KB，
 * 所以 6 KB 留了余量。 */
#define configTOTAL_HEAP_SIZE                   ( ( size_t ) ( 7 * 1024 ) )

/* ---------------------------------------------------------------------------
 * 钩子和自检 —— 移植期间保持打开
 * ------------------------------------------------------------------------ */

#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
/* 方式 2：在栈末尾填特征值再检查，能抓到两次上下文切换之间的溢出。 */
#define configCHECK_FOR_STACK_OVERFLOW          2
#define configUSE_MALLOC_FAILED_HOOK            1
#define configUSE_APPLICATION_TASK_TAG          0
#define configUSE_TRACE_FACILITY                1
/* 阶段 D：打开它才能拿到各任务 CPU 占用率。需要一个额外定时器做时基，
 * TIM2 是空的，实现在 bsp/rt_time_stats.c。
 *
 * 那两句 port...宏 由内核调用，时机是 vTaskStartScheduler() 里、
 * 启动调度器前一刻 —— 这样计数器和调度器从同一个 0 开始。 */
#define configGENERATE_RUN_TIME_STATS           1
#define configRUN_TIME_COUNTER_TYPE             uint32_t

#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS()  vRunTimeStatsTimerInit()
#define portGET_RUN_TIME_COUNTER_VALUE()          vGetRunTimeCounter()

extern void     vRunTimeStatsTimerInit(void);
extern uint32_t vGetRunTimeCounter(void);

/* ---------------------------------------------------------------------------
 * 中断优先级
 *
 * STM32F103 实现了 4 个优先级位。FreeRTOS 要求这 4 位全都是抢占优先级
 * （不能有子优先级），并且任何会调用 "...FromISR" 系列 API 的中断，
 * 其优先级必须在 configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 之下。
 *
 * port.c 里有一句断言 configASSERT( AIRCR.PRIGROUP <= 3 )。
 * NVIC_PriorityGroup_4 写进去的是 3，刚好满足；Group_0/1/2 写的是 7/6/5，
 * 会当场触发断言。详见 bsp/board.c。
 * ------------------------------------------------------------------------ */

#define configPRIO_BITS                         4

#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY         15
/* USART2（ESP-AT 那条串口）在 Hardware/usart.c 里被改成了抢占优先级 6，
 * 这样阶段 D 才可以在它的中断里合法地调用 FromISR 版本的 API。
 * 原来它是 0（最高），那个级别连内核保护自己临界区的屏蔽层都能越过。 */
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY    5

#define configKERNEL_INTERRUPT_PRIORITY \
    ( configLIBRARY_LOWEST_INTERRUPT_PRIORITY << ( 8 - configPRIO_BITS ) )
#define configMAX_SYSCALL_INTERRUPT_PRIORITY \
    ( configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << ( 8 - configPRIO_BITS ) )

/* ---------------------------------------------------------------------------
 * 把三个 Cortex-M 异常交给内核
 *
 * User/stm32f10x_it.c 原来定义了 SVC_Handler、PendSV_Handler 和
 * SysTick_Handler，其中 SysTick_Handler 负责给 g_sys_tick 累加。
 * 本工程把这几个定义删掉了，port.c 提供同名的三个函数，
 * 而它的 tick 计数器就是 g_sys_tick 的接班人。
 * ------------------------------------------------------------------------ */

#define vPortSVCHandler                         SVC_Handler
#define xPortPendSVHandler                      PendSV_Handler
#define xPortSysTickHandler                     SysTick_Handler

/* ---------------------------------------------------------------------------
 * 按需裁剪 API
 * ------------------------------------------------------------------------ */

#define INCLUDE_vTaskPrioritySet                1
#define INCLUDE_uxTaskPriorityGet               1
#define INCLUDE_vTaskDelete                     1
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_vTaskDelayUntil                 1
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_xTaskGetSchedulerState          1
#define INCLUDE_xTaskGetCurrentTaskHandle       1
#define INCLUDE_uxTaskGetStackHighWaterMark     1   /* 用来收任务栈 */
#define INCLUDE_eTaskGetState                   1

/* ---------------------------------------------------------------------------
 * 断言
 *
 * 交给具名函数，这样在调试器里对 vAssertFailed() 下断点就能正好停在出错的
 * 那句断言上，并且能直接看到文件和行号，而不用去内核里到处找。
 * ------------------------------------------------------------------------ */

void vAssertFailed( const char * pcFile, unsigned long ulLine );
#define configASSERT( x ) \
    do { if( ( x ) == 0 ) { vAssertFailed( __FILE__, __LINE__ ); } } while( 0 )

#endif /* FREERTOS_CONFIG_H */
