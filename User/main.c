#include "stm32f10x.h"                  // Device header
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "mloop.h"
#include "led.h"
#include "stdbool.h"
#include "usart.h"
#include "watch_dog.h"

/*
 * 阶段 B 的入口：只验证 FreeRTOS 能不能正常起来。
 *
 * 这一阶段故意不初始化任何外设（除了灯），也不跑任何业务任务。
 * 理由是把变量隔离开：如果 LED 周期不准、或者调度器根本起不来，
 * 那问题一定出在 FreeRTOS 接入本身（时钟、中断向量、优先级分组），
 * 不会和 ESP / DHT11 / 屏幕 / OTA 的代码纠缠在一起。
 *
 * 阶段 C 会把主循环搬回来：mloop_init() 初始化外设 -> 建 5 个任务 ->
 * vTaskStartScheduler()。要退回阶段 A 的行为，把 main() 换成：
 *
 *     int main() { mloop_init(); while(1) { main_loop(); } }
 */
 static volatile uint32_t g_hb_led;
 static volatile uint32_t g_hb_key;
 static volatile uint32_t g_hb_dht11;
 static volatile uint32_t g_hb_oled;
 static volatile uint32_t g_hb_st7789;
 static volatile uint32_t g_hb_At;

static void led_task(void *param)
{
	TickType_t last = xTaskGetTickCount();

	( void )param;

	for( ;; )
	{
		g_tasks[0].func();
		/* vTaskDelayUntil 而不是 vTaskDelay：前者是绝对周期，
		 * 任务执行时间不会累加到周期上，闪灯节奏不会越跑越偏。 */
		vTaskDelayUntil(&last, g_tasks[0].interval);
		g_hb_led=xTaskGetTickCount();
	}
}

static void key_task(void *param)
{
	TickType_t last = xTaskGetTickCount();

	( void )param;

	for( ;; )
	{
		g_tasks[3].func();
		/* vTaskDelayUntil 而不是 vTaskDelay：前者是绝对周期，
		 * 任务执行时间不会累加到周期上，闪灯节奏不会越跑越偏。 */
		vTaskDelayUntil(&last, g_tasks[3].interval);
		g_hb_key=xTaskGetTickCount();
	}
}

static void dht11_task(void *param)
{
	TickType_t last = xTaskGetTickCount();

	( void )param;

	for( ;; )
	{
		g_tasks[1].func();
		/* vTaskDelayUntil 而不是 vTaskDelay：前者是绝对周期，
		 * 任务执行时间不会累加到周期上，闪灯节奏不会越跑越偏。 */
		vTaskDelayUntil(&last, g_tasks[1].interval);
		g_hb_dht11=xTaskGetTickCount();
	}
}

static void oled_task(void *param)
{
	TickType_t last = xTaskGetTickCount();

	( void )param;

	for( ;; )
	{
		g_tasks[2].func();
		/* vTaskDelayUntil 而不是 vTaskDelay：前者是绝对周期，
		 * 任务执行时间不会累加到周期上，闪灯节奏不会越跑越偏。 */
		vTaskDelayUntil(&last, g_tasks[2].interval);
		g_hb_oled=xTaskGetTickCount();
	}
}

static void st7789_task(void *param)
{
	TickType_t last = xTaskGetTickCount();

	( void )param;

	for( ;; )
	{
		g_tasks[4].func();
		/* vTaskDelayUntil 而不是 vTaskDelay：前者是绝对周期，
		 * 任务执行时间不会累加到周期上，闪灯节奏不会越跑越偏。 */
		vTaskDelayUntil(&last, g_tasks[4].interval);
		g_hb_st7789=xTaskGetTickCount();
	}
}


static void AT_task(void *param)
{
	TickType_t last = xTaskGetTickCount();

	( void )param;

	for( ;; )
	{
		g_tasks[5].func();
		/* vTaskDelayUntil 而不是 vTaskDelay：前者是绝对周期，
		 * 任务执行时间不会累加到周期上，闪灯节奏不会越跑越偏。 */
		if(xTaskDelayUntil(&last, g_tasks[5].interval)==pdFALSE)
		{
			usart_print("[at] overrun\n");
		}
		g_hb_At=xTaskGetTickCount();
	}
}
static void moniter_task(void *param)
{
	( void )param;
	for( ;; )
	{
		 TickType_t now;
     uint8_t ok = 1U;
		static uint8_t print=0;
		
		if(!print)
		{
			uint32_t free=xPortGetFreeHeapSize();
			uint32_t low=xPortGetMinimumEverFreeHeapSize();
			static char buf[20];
			sprintf(buf,"3f_heap:%u,l:%u\n",free,low);
			usart_print(buf);
			print=1;
		}

     vTaskDelay(pdMS_TO_TICKS(1000));

     now = xTaskGetTickCount();

     if((now - g_hb_led) > pdMS_TO_TICKS(1500))
     {
       ok = 0U;
			 usart_print("[hb]led stop\n");
     }
     if((now - g_hb_key) > pdMS_TO_TICKS(1500))
     {
       ok = 0U;
			 usart_print("[hb]key stop\n");
     }
     if((now - g_hb_oled) > pdMS_TO_TICKS(1500))
     {
       ok = 0U;
			 usart_print("[hb]oled stop\n");
     }
     if((now - g_hb_st7789) > pdMS_TO_TICKS(1500))
     {
       ok = 0U;
			 usart_print("[hb]st7789 stop\n");
     }
     if((now - g_hb_At) > pdMS_TO_TICKS(1500))
     {
       ok = 0U;
			 usart_print("[hb]AT stop\n");
     }
     if((now - g_hb_dht11) > pdMS_TO_TICKS(3000))     /* 周期 2000ms，给足余量 */
     {
       ok = 0U;
			 usart_print("[hb]dht11 stop\n");
     }
     if(ok != 0U)
     {
       watch_dog_feed();
     }else
		 {
			 usart_print("[hb] stop feeding\n");
		 }
	}
}

static void task_creat(void)
{
	/* 128 words = 512 B。阶段 C 用 uxTaskGetStackHighWaterMark() 收。 */
	if(xTaskCreate(led_task, "led_task", 128, 0, 1, 0) != pdPASS   ||
		 xTaskCreate(key_task, "key_task", 128, 0, 2, 0) != pdPASS   ||
		 xTaskCreate(dht11_task, "dht11_task", 128, 0, 5, 0) != pdPASS ||
		 xTaskCreate(oled_task, "oled_task", 128, 0, 3, 0) != pdPASS  ||
		 xTaskCreate(st7789_task, "st7789_task", 128, 0, 3, 0) != pdPASS ||
		 xTaskCreate(AT_task, "AT_task", 128, 0, 4, 0) != pdPASS   ||
		 xTaskCreate(moniter_task, "dog_task", 128, 0, 0, 0) != pdPASS)
	{
		/* 堆不够：vApplicationMallocFailedHook() 会先撞上并停住。 */
		for( ;; )
		{
		}
	}
}

int main()
{
	board_lowlevel_init();
	board_init();

	task_creat();
	
	vTaskStartScheduler();

	/* 正常情况下永远不会走到这里：调度器只会在堆耗尽时返回。 */
	for( ;; )
	{
	}
}
