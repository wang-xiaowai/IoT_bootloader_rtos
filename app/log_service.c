#include "log_service.h"
#include "board.h"
#include "usart.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include <string.h>

/*
 * 语义日志都很短；8 条 x 72 B 与原来的 6 条 x 96 B 内存占用接近，
 * 但多出两个缓冲槽，降低启动阶段连续 AT 日志的丢包概率。
 */
#define LOG_QUEUE_LENGTH 8U
#define LOG_MESSAGE_MAX 72U

typedef struct
{
	uint16_t length;
	char text[LOG_MESSAGE_MAX];
}log_message_t;

static usart_t *g_log_uart=NULL;
static QueueHandle_t g_log_queue=NULL;
static volatile uint32_t g_log_drop_count=0U;

/*
 * 日志消息缓冲由服务层持有，不能放在 usart_print() 的调用者栈上。
 * led_task 等任务栈很小，原先的 log_message_t 局部变量会直接把栈压穿。
 * usart_print() 只允许任务/初始化上下文调用，不允许 ISR 调用。
 */
static log_message_t g_log_staging;

void log_service_init(void)
{
	g_log_uart=board_uart_log();
	configASSERT(g_log_uart!=NULL);

	g_log_queue=xQueueCreate(LOG_QUEUE_LENGTH,sizeof(log_message_t));
	configASSERT(g_log_queue!=NULL);
}

void usart_print(const char* string)
{
	size_t length;

	if(string==NULL)
		return;

	if(g_log_queue==NULL || g_log_uart==NULL)
	{
		if(g_log_uart!=NULL)
			(void)usart_send_string(g_log_uart,string);
		return;
	}

	/*
	 * 多个任务可能同时写日志。临界区保护共享 staging buffer，
	 * 同时保证复制和 xQueueSend() 不会看到半条消息。
	 * xQueueSend() 内部允许在临界区内触发调度，这里不再自己加锁。
	 */
	taskENTER_CRITICAL();
	length=strlen(string);
	if(length>=(size_t)LOG_MESSAGE_MAX)
		length=LOG_MESSAGE_MAX-1U;
	g_log_staging.length=(uint16_t)length;
	memcpy(g_log_staging.text,string,length);
	g_log_staging.text[length]='\0';

	if(xQueueSend(g_log_queue,&g_log_staging,0)!=pdPASS)
		g_log_drop_count++;
	taskEXIT_CRITICAL();
}

void log_task(void *param)
{
	log_message_t message;

	( void )param;
	for( ;; )
	{
		if(xQueueReceive(g_log_queue,&message,portMAX_DELAY)==pdPASS)
		{
			(void)usart_send_string(g_log_uart,message.text);
		}
	}
}

uint32_t log_drop_count(void)
{
	return g_log_drop_count;
}
