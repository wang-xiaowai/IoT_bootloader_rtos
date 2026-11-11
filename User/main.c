#include "stm32f10x.h"                  // 设备头文件
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "mloop.h"
#include "led.h"
#include "stdbool.h"
#include "usart.h"
#include "watch_dog.h"
#include "esp_at.h"
#include "app_events.h"
#include "log_service.h"
#include "sensor_service.h"
#include "system_state.h"
#include "cloud_data_service.h"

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
static TaskHandle_t g_task_handles[8];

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
	( void )param;

	for( ;; )
	{
		app_events_wait(APP_EVT_OLED_DIRTY,pdTRUE,
		                pdMS_TO_TICKS(g_tasks[2].interval));
		g_tasks[2].func();
		g_hb_oled=xTaskGetTickCount();
	}
}

static void st7789_task(void *param)
{
	( void )param;

	for( ;; )
	{
		app_events_wait(APP_EVT_TFT_DIRTY,pdTRUE,
		                pdMS_TO_TICKS(g_tasks[4].interval));
		g_tasks[4].func();
		g_hb_st7789=xTaskGetTickCount();
	}
}


static void AT_task(void *param)
{
	uint32_t events=0;
	bool run_state_machine=true;

	( void )param;

	for( ;; )
	{
		bool has_message=esp_at_rx_process();

		g_hb_At=xTaskGetTickCount();

		/* 半满通知只负责把字节搬出环形缓冲；没有完整 AT 消息时不要
		 * 无意义地推进状态机。超时仍要运行一次，以处理定时器和恢复流程。 */
		if(run_state_machine || has_message)
		{
			g_tasks[5].func();
		}

		events=0;
		run_state_machine=(xTaskNotifyWait(0,USART_RX_EVT_BIT,&events,
		                                    pdMS_TO_TICKS(g_tasks[5].interval))==pdFALSE);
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
			snprintf(buf, sizeof(buf), "3f_heap:%u,l:%u\n",free,low);
			usart_print(buf);
			print=1;
		}

     vTaskDelay(pdMS_TO_TICKS(1000));

     now = xTaskGetTickCount();

     {
       static uint32_t last_log_drop=0U;
       uint32_t log_drop=log_drop_count();
       if(log_drop!=last_log_drop)
       {
         static char log_buf[48];
         snprintf(log_buf,sizeof(log_buf),"[LOG] dropped=%lu total=%lu\n",
                  (unsigned long)(log_drop-last_log_drop),(unsigned long)log_drop);
         usart_print(log_buf);
         last_log_drop=log_drop;
       }
     }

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
	/* 栈按实测水位线分配，公式 max(峰值*1.3, 峰值+32)。实测表见 AI交接记忆.md。 */
	if(xTaskCreate(led_task, "led_task", 64, 0, 1, &g_task_handles[0]) != pdPASS   ||
		 xTaskCreate(key_task, "key_task", 96, 0, 4, &g_task_handles[1]) != pdPASS   ||
		 xTaskCreate(dht11_task, "dht11_task", 128, 0, 5, &g_task_handles[2]) != pdPASS ||
		 xTaskCreate(oled_task, "oled_task", 96, 0, 3, &g_task_handles[3]) != pdPASS  ||
		 xTaskCreate(st7789_task, "st7789_task", 128, 0, 3, &g_task_handles[4]) != pdPASS ||
		 xTaskCreate(AT_task, "AT_task", 160, 0, 4, &g_task_handles[5]) != pdPASS   ||
		 xTaskCreate(moniter_task, "dog_task", 96, 0, 0, &g_task_handles[6]) != pdPASS ||
		 /* 2：AT 等 ACK 时及时排空日志；仍低于显示和 AT 任务。 */
		 xTaskCreate(log_task, "logger_task", 128, 0, 2, &g_task_handles[7]) != pdPASS)
	{
		/* 堆不够：vApplicationMallocFailedHook() 会先撞上并停住。 */
		for( ;; )
		{
		}
	}

	usart_rx_set_notify_task(g_task_handles[5]);
}

/* 按键触发，打印各任务历史最小剩余栈（单位：word）。 */
void dump_stack_watermark(void)
{
	for(uint16_t i=0;i<8;i++)
	{
		uint32_t water = uxTaskGetStackHighWaterMark(g_task_handles[i]);
		static char buf[32];
		snprintf(buf, sizeof(buf), "%s:%u\n", pcTaskGetName(g_task_handles[i]), (unsigned)water);
		usart_print_wait(buf,LOG_DIAGNOSTIC_TIMEOUT_MS);
	}
}

int main()
{
	board_lowlevel_init();
	system_state_init();
	cloud_data_service_init();
	board_init();

	app_events_init();
	app_events_set(APP_EVT_OLED_DIRTY|APP_EVT_TFT_DIRTY);

	sensor_service_init();
	task_creat();
	vTaskStartScheduler();

	/* 正常情况下永远不会走到这里：调度器只会在堆耗尽时返回。 */
	for( ;; )
	{
	}
}
