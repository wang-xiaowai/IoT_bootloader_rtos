#include "stm32f10x.h"                  // Device header
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "mloop.h"
#include "led.h"
#include "stdbool.h"
#include "usart.h"
#include "watch_dog.h"
#include "event_groups.h"

#define BIT_0 (1<<0u)
#define BIT_1 (1<<1u)
/*
 * RTOS 版入口：初始化外设 -> 建 7 个任务 -> 把控制权交给调度器。
 *
 * 任务函数体仍然放在 app/mloop.c，和裸机版逐字相同；这里只包一层
 * for(;;) { g_tasks[i].func(); vTaskDelayUntil(...); } 的循环。
 * 这样两个版本的可观察差异只来自调度机制，不来自业务代码 ——
 * 对比要成立就靠这一点。
 *
 * 这里没有"退回裸机主循环"的开关。裸机那句 while(1){ main_loop(); }
 * 依赖 System/scheduler.c，而它现在用 xTaskGetTickCount() 判断到期；
 * 不启动调度器时 tick 恒为 0（tasks.c 里 xTickCount 初值就是 0，
 * 只有 SysTick 会推进它），主循环会一个任务都不跑，表现为板子完全没反应。
 * 要对照裸机行为，直接开 D:\jieli_project\bootloader_ac6_test。
 */
static TaskHandle_t g_task_handles[7];
static TaskHandle_t g_event_set_handles;
static TaskHandle_t g_event1_wait_handles;
static TaskHandle_t g_event2_wait_handles;
static EventGroupHandle_t  g_eventgroup;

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

EventBits_t event_set_result;
static uint32_t event_set_count;
static void event_set_task(void *param)
{
	( void )param;
	for( ;; )
	{
		vTaskDelay(pdMS_TO_TICKS(1000));
		event_set_result=xEventGroupSetBits(g_eventgroup,BIT_0|BIT_1);
		if((event_set_result&(BIT_0|BIT_1))==(BIT_0|BIT_1))
		{
			event_set_count++;
		}
	}
}
static uint32_t event_a_count;
EventBits_t a_wait;
static void event1_wait_task(void *param)
{
	( void )param;
	for( ;; )
	{
		a_wait=xEventGroupWaitBits(g_eventgroup,BIT_0,pdPASS,pdFALSE,portMAX_DELAY);
		if(a_wait&BIT_0)
		{
			event_a_count++;
		}
	}
}
static uint32_t event_b_count=0;
EventBits_t b_wait;
static void event2_wait_task(void *param)
{
	( void )param;
	for( ;; )
	{
		b_wait=xEventGroupWaitBits(g_eventgroup,BIT_0|BIT_1,pdPASS,pdTRUE,portMAX_DELAY);
		if((b_wait&(BIT_0|BIT_1))==(BIT_0|BIT_1))
		{
			event_b_count++;
		}
	}
}
static void task_creat(void)
{
	/* 栈按实测水位线分配，公式 max(峰值*1.3, 峰值+32)。实测表见 AI交接记忆.md。 */
	if(xTaskCreate(led_task, "led_task", 64, 0, 1, &g_task_handles[0]) != pdPASS   ||
		 xTaskCreate(key_task, "key_task", 96, 0, 4, &g_task_handles[1]) != pdPASS   ||
		 xTaskCreate(dht11_task, "dht11_task", 128, 0, 5, &g_task_handles[2]) != pdPASS ||
		 xTaskCreate(oled_task, "oled_task", 96, 0, 3, &g_task_handles[3]) != pdPASS  ||
		 xTaskCreate(st7789_task, "st7789_task", 128, 0, 3, &g_task_handles[4]) != pdPASS ||
		 xTaskCreate(AT_task, "AT_task", 160, 0, 4, &g_task_handles[5]) != pdPASS   ||
		 xTaskCreate(event1_wait_task, "event1_wait_task", 64, 0, 1, &g_event1_wait_handles) != pdPASS ||
		xTaskCreate(event2_wait_task, "event2_wait_task", 64, 0, 1, &g_event2_wait_handles) != pdPASS ||
		 xTaskCreate(event_set_task, "event_set_task", 64, 0, 2, &g_event_set_handles) != pdPASS ||
		 xTaskCreate(moniter_task, "dog_task", 96, 0, 0, &g_task_handles[6]) != pdPASS)
	{
		/* 堆不够：vApplicationMallocFailedHook() 会先撞上并停住。 */
		for( ;; )
		{
		}
	}
}

/* 按键触发，打印各任务历史最小剩余栈（单位：word）。 */
void dump_stack_watermark(void)
{
	for(uint16_t i=0;i<7;i++)
	{
		uint32_t water = uxTaskGetStackHighWaterMark(g_task_handles[i]);
		static char buf[32];
		sprintf(buf, "%s:%u\n", pcTaskGetName(g_task_handles[i]), (unsigned)water);
		usart_print(buf);
	}
}

int main()
{
	board_lowlevel_init();
	board_init();

	g_eventgroup = xEventGroupCreate();
	g_sensor_queue = xQueueCreate(1,sizeof(sensor_sample_t));

	configASSERT(g_eventgroup != NULL);
	configASSERT(g_sensor_queue != NULL);
	task_creat();
	vTaskStartScheduler();

	/* 正常情况下永远不会走到这里：调度器只会在堆耗尽时返回。 */
	for( ;; )
	{
	}
}
