#include "stm32f10x.h"
#include "stdbool.h"
#include "Delay.h"
#include "usart.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#define LOG_QUEUE_LENGTH 6U
#define LOG_MESSAGE_MAX 96U

typedef struct
{
	uint16_t length;
	char text[LOG_MESSAGE_MAX];
}log_message_t;

static uint8_t g_esp_rx_ring[ESP_RX_RING_SIZE];
static volatile uint16_t g_esp_rx_head=0U;
static volatile uint16_t g_esp_rx_tail=0U;
static volatile uint32_t g_esp_rx_overflow=0U;
static TaskHandle_t g_esp_rx_task=NULL;

static QueueHandle_t g_log_queue=NULL;
static volatile uint32_t g_log_drop_count=0U;

usart_t esp_usart={.usart=USART2, .port=GPIOA, .tx_pin=GPIO_Pin_2, .rx_pin=GPIO_Pin_3, .baudrate=115200, .irq=USART2_IRQn};
usart_t ch340_usart={.usart=USART1, .port=GPIOA, .tx_pin=GPIO_Pin_9, .rx_pin=GPIO_Pin_10, .baudrate=115200, .irq=USART1_IRQn};


void usart_init(usart_t* x_urt)
{
	GPIO_InitTypeDef gpio;
	gpio.GPIO_Mode = GPIO_Mode_AF_PP;		//推挽输出，外设主动设置高低电平，驱动能力强
	gpio.GPIO_Pin = x_urt->tx_pin;
	gpio.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(x_urt->port,&gpio);
	
	gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
	gpio.GPIO_Pin = x_urt->rx_pin;			//输入配置速度没有意义
	
	GPIO_Init(x_urt->port,&gpio);
	
	USART_InitTypeDef usart_structinit;
	usart_structinit.USART_BaudRate = x_urt->baudrate;
	usart_structinit.USART_HardwareFlowControl = DISABLE;
	usart_structinit.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
	usart_structinit.USART_Parity = USART_Parity_No;
	usart_structinit.USART_StopBits = USART_StopBits_1;
	usart_structinit.USART_WordLength = USART_WordLength_8b;
	USART_Init(x_urt->usart,&usart_structinit);
	
	USART_Cmd(x_urt->usart,ENABLE);
	
	if(x_urt->usart==USART1 && g_log_queue==NULL)
	{
		g_log_queue=xQueueCreate(LOG_QUEUE_LENGTH,sizeof(log_message_t));
		configASSERT(g_log_queue!=NULL);
	}

	if(x_urt->tx_done==NULL)
	{
		x_urt->tx_done=xSemaphoreCreateBinary();
		configASSERT(x_urt->tx_done!=NULL);
	}
}
// 配置 USART 的 NVIC 中断优先级。
static void usart_nvic_config(usart_t* x_urt)
{
	NVIC_InitTypeDef nvic_initstruct;
	nvic_initstruct.NVIC_IRQChannel=x_urt->irq;
	nvic_initstruct.NVIC_IRQChannelCmd=ENABLE;
	/*
	 * FreeRTOS 要求调用 FromISR API 的中断优先级数值不小于
	 * configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY（这里是 5）。
	 * 本工程 USART 中断使用优先级 6。
	 */
	nvic_initstruct.NVIC_IRQChannelPreemptionPriority=6;
	nvic_initstruct.NVIC_IRQChannelSubPriority=0;
	NVIC_Init(&nvic_initstruct);
}

// USART2 接收 + 发送中断配置。
void usart_interrupt_init(usart_t* x_urt)
{
	usart_nvic_config(x_urt);
	USART_ITConfig(x_urt->usart,USART_IT_RXNE,ENABLE);
}

// USART1 只需要发送中断，不打开 RXNE。
void usart_tx_interrupt_init(usart_t* x_urt)
{
	usart_nvic_config(x_urt);
}

static bool usart_wait_ack(usart_t* x_urt,uint16_t USART_FLAG,uint32_t timeout_ms)
{
	uint32_t start = DWT_Tick_Get();
	uint32_t target_tick = timeout_ms*(SystemCoreClock/1000);
	while (!USART_GetFlagStatus(x_urt->usart, USART_FLAG))
	{
		if(DWT_Tick_Get()-start>target_tick)		//超时任未应答
		{
			return false;
		}
	}
	return true;
}

static bool usart_send_char(usart_t* x_urt,char ch)
{
	if(!usart_wait_ack(x_urt,USART_FLAG_TXE,100))			//等发送寄存器空
	{
		return false;
	}
	USART_SendData(x_urt->usart,ch);
	return true;
}
static bool usart_send_string_raw(usart_t* x_urt,const char* string)
{
	for(uint16_t i=0;string[i]!='\0';i++)
	{
		if(!usart_send_char(x_urt,string[i]))
			return false;
	}
	if(!usart_wait_ack(x_urt,USART_FLAG_TC,100))			//等待发送完成
	{
		return false;
	}
	return true;
}

static bool usart_send_string_async(usart_t* x_urt,const char* string)
{
	size_t length;
	uint16_t used;
	uint16_t free_space;
	uint16_t i;

	if(x_urt==NULL || string==NULL || x_urt->tx_done==NULL)
		return false;
	if(string[0]=='\0')
		return true;

	length=strlen(string);
	taskENTER_CRITICAL();
	if(x_urt->tx_head!=x_urt->tx_tail)
	{
		/* 上一笔发送尚未结束，不能把两条命令混进同一个发送窗口。 */
		taskEXIT_CRITICAL();
		return false;
	}
	used=(uint16_t)((x_urt->tx_head-x_urt->tx_tail)&(ESP_TX_RING_SIZE-1U));
	free_space=(uint16_t)((ESP_TX_RING_SIZE-1U)-used);
	if(length>free_space)
	{
		taskEXIT_CRITICAL();
		return false;
	}
	for(i=0U;i<(uint16_t)length;i++)
	{
		x_urt->tx_ring[x_urt->tx_head]=(uint8_t)string[i];
		x_urt->tx_head=(uint16_t)((x_urt->tx_head+1U)&(ESP_TX_RING_SIZE-1U));
	}
	taskEXIT_CRITICAL();

	/* 清掉上一轮可能残留的完成信号，再启动新的发送。 */
	(void)xSemaphoreTake(x_urt->tx_done,0);
	/* 不直接写 SR 清 TC，避免误清同时到达的 RXNE；首字节写 DR 会清 TC。 */
	USART_ITConfig(x_urt->usart,USART_IT_TC,DISABLE);
	USART_ITConfig(x_urt->usart,USART_IT_TXE,ENABLE);

	return xSemaphoreTake(x_urt->tx_done,
	                       pdMS_TO_TICKS(USART_TX_TIMEOUT_MS))==pdTRUE;
}

bool usart_send_string(usart_t* x_urt,const char* string)
{
	if(x_urt==NULL || string==NULL)
		return false;

	if(x_urt->usart==USART1 || x_urt->usart==USART2)
		return usart_send_string_async(x_urt,string);

	return usart_send_string_raw(x_urt,string);
}

void usart_rx_set_notify_task(TaskHandle_t task_handle)
{
	g_esp_rx_task=task_handle;
}

bool usart_rx_pop(uint8_t *data)
{
	bool got=false;

	if(data==NULL)return false;

	taskENTER_CRITICAL();
	if(g_esp_rx_tail!=g_esp_rx_head)
	{
		*data=g_esp_rx_ring[g_esp_rx_tail];
		g_esp_rx_tail=(uint16_t)((g_esp_rx_tail+1U)&(ESP_RX_RING_SIZE-1U));
		got=true;
	}
	taskEXIT_CRITICAL();
	return got;
}

uint32_t usart_rx_overflow_count(void)
{
	return g_esp_rx_overflow;
}

static void usart_rx_push_from_isr(uint8_t data,BaseType_t *woken)
{
	uint16_t next=(uint16_t)((g_esp_rx_head+1U)&(ESP_RX_RING_SIZE-1U));

	bool notify=((data=='\n') || (data=='>'));

	if(next==g_esp_rx_tail)
	{
		g_esp_rx_overflow++;
		notify=true;       /* 唤醒 AT 任务，让它排空缓冲或报告溢出。 */
	}else
	{
		g_esp_rx_ring[g_esp_rx_head]=data;
		g_esp_rx_head=next;
	}

	/* 长 HTTP/MQTT 行必须在环形缓冲填满前唤醒 AT 任务。 */
	if((uint16_t)((g_esp_rx_head-g_esp_rx_tail)&(ESP_RX_RING_SIZE-1U)) >=
	   (uint16_t)(ESP_RX_RING_SIZE/2U))
	{
		notify=true;
	}

	/* 在行结束、prompt 或环形缓冲半满时唤醒 AT 任务。 */
	if(notify && g_esp_rx_task!=NULL)
	{
		xTaskNotifyFromISR(g_esp_rx_task,USART_RX_EVT_BIT,eSetBits,woken);
	}
}

static void usart_tx_irq_handler(usart_t* x_urt,BaseType_t* woken)
{
	if(USART_GetITStatus(x_urt->usart,USART_IT_TXE))
	{
		if(x_urt->tx_tail!=x_urt->tx_head)
		{
			USART_SendData(x_urt->usart,x_urt->tx_ring[x_urt->tx_tail]);
			x_urt->tx_tail=(uint16_t)((x_urt->tx_tail+1U)&(ESP_TX_RING_SIZE-1U));
		}else
		{
			/* 数据寄存器已排空，接下来等最后一个字节真正移出移位寄存器。 */
			USART_ITConfig(x_urt->usart,USART_IT_TXE,DISABLE);
			USART_ITConfig(x_urt->usart,USART_IT_TC,ENABLE);
		}
	}

	if(USART_GetITStatus(x_urt->usart,USART_IT_TC))
	{
		USART_ITConfig(x_urt->usart,USART_IT_TC,DISABLE);
		if(x_urt->tx_done!=NULL)
		{
			xSemaphoreGiveFromISR(x_urt->tx_done,woken);
		}
	}
}

void USART2_IRQHandler(void)
{
	BaseType_t woken=pdFALSE;

	if(USART_GetITStatus(esp_usart.usart,USART_IT_RXNE))
	{
		uint8_t data=(uint8_t)USART_ReceiveData(esp_usart.usart);
		usart_rx_push_from_isr(data,&woken);
	}

	usart_tx_irq_handler(&esp_usart,&woken);
	portYIELD_FROM_ISR(woken);
}

void USART1_IRQHandler(void)
{
	BaseType_t woken=pdFALSE;
	usart_tx_irq_handler(&ch340_usart,&woken);
	portYIELD_FROM_ISR(woken);
}

// 把日志复制到有界队列；真正发送由低优先级 logger_task 执行。
void usart_print(const char* string)
{
	log_message_t message;
	size_t length;

	if(string==NULL)
		return;

	if(g_log_queue==NULL)
	{
		(void)usart_send_string(&ch340_usart,string);
		return;
	}

	length=strlen(string);
	if(length>=(size_t)LOG_MESSAGE_MAX)
		length=LOG_MESSAGE_MAX-1U;
	message.length=(uint16_t)length;
	memcpy(message.text,string,length);
	message.text[length]='\0';

	if(xQueueSend(g_log_queue,&message,0)!=pdPASS)
		g_log_drop_count++;
}

void usart_logger_task(void *param)
{
	log_message_t message;

	( void )param;
	for( ;; )
	{
		if(xQueueReceive(g_log_queue,&message,portMAX_DELAY)==pdPASS)
		{
			(void)usart_send_string(&ch340_usart,message.text);
		}
	}
}

uint32_t usart_log_drop_count(void)
{
	return g_log_drop_count;
}
