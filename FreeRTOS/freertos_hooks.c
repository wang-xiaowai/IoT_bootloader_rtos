/*
 * freertos_hooks.c —— RTOS 学习工程的失败钩子
 *
 * 三个钩子都不复位、也不直接死循环了事，而是先把现场存进全局变量再关中断
 * 停住，这样挂上调试器就能读到线索。没有这几行的话，阶段 C 里一次栈溢出
 * 或者一次 xTaskCreate() 失败，表现都只是"板子没反应"，那是最难查的一种。
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"

/* 给调试器看的线索。程序停在下面对应的死循环里时，
 * 在 Keil 的 watch 窗口观察这几个变量即可。 */
volatile const char * g_assert_file    = 0;		/* 断言失败的文件名 */
volatile unsigned long g_assert_line   = 0;		/* 断言失败的行号 */
volatile const char * g_overflow_task  = 0;		/* 栈溢出的任务名 */
volatile unsigned long g_malloc_failed = 0;		/* 堆分配失败标志 */

/* 由 FreeRTOSConfig.h 里的 configASSERT() 调用 */
void vAssertFailed( const char * pcFile, unsigned long ulLine )
{
	/* 先记现场：下面的关中断会把 tick 停掉，之后调试器看到的系统状态
	 * 就已经是定格的了。 */
	g_assert_file = pcFile;
	g_assert_line = ulLine;

	taskDISABLE_INTERRUPTS();

	for( ;; )
	{
	}
}

/* configCHECK_FOR_STACK_OVERFLOW 检测到某个任务的栈触到边界时调用。
 * pcTaskName 就是出事的那个任务。 */
void vApplicationStackOverflowHook( TaskHandle_t xTask, char * pcTaskName )
{
	( void )xTask;

	g_overflow_task = pcTaskName;

	taskDISABLE_INTERRUPTS();

	for( ;; )
	{
	}
}

/* pvPortMalloc() 分配不出来时调用，通常意味着
 * configTOTAL_HEAP_SIZE 相对要创建的任务来说太小了。 */
void vApplicationMallocFailedHook( void )
{
	g_malloc_failed = 1;

	taskDISABLE_INTERRUPTS();

	for( ;; )
	{
	}
}
