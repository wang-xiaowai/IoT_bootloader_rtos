#include "stm32f10x.h"
#include "stdbool.h"
#include "Delay.h"
#include "usart.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

 #define PRINT_LOCK_WAIT_MS 50

static uint8_t g_esp_rx_ring[ESP_RX_RING_SIZE];
static volatile uint16_t g_esp_rx_head=0U;
static volatile uint16_t g_esp_rx_tail=0U;
static volatile uint32_t g_esp_rx_overflow=0U;
static TaskHandle_t g_esp_rx_task=NULL;

usart_t esp_usart={.usart=USART2, .port=GPIOA, .tx_pin=GPIO_Pin_2, .rx_pin=GPIO_Pin_3, .baudrate=115200, .irq=USART2_IRQn};
usart_t ch340_usart={.usart=USART1, .port=GPIOA, .tx_pin=GPIO_Pin_9, .rx_pin=GPIO_Pin_10, .baudrate=115200, .irq=USART1_IRQn};

static SemaphoreHandle_t g_print_lock=NULL;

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
	
	if(g_print_lock == NULL)
  g_print_lock = xSemaphoreCreateMutex();			//创建互斥锁
}
//中断配置
void usart_interrupt_init(usart_t* x_urt)
{
	NVIC_InitTypeDef nvic_initstruct;
	nvic_initstruct.NVIC_IRQChannel=x_urt->irq;
	nvic_initstruct.NVIC_IRQChannelCmd=ENABLE;
	/*
	 * FreeRTOS requires an ISR that calls an "...FromISR" API to sit at or
	 * below configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY, which is 5 here.
	 * This ISR writes the RX ring and notifies the AT task, so it uses 6.
	 */
	nvic_initstruct.NVIC_IRQChannelPreemptionPriority=6;
	nvic_initstruct.NVIC_IRQChannelSubPriority=0;
	NVIC_Init(&nvic_initstruct);
	
	USART_ITConfig(x_urt->usart,USART_IT_RXNE,ENABLE);			//配置接收中断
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
void usart_send_string(usart_t* x_urt,const char* string)
{
	if(!usart_send_string_raw(x_urt, string))
  usart_send_string_raw(&ch340_usart, (x_urt->usart == USART2)
                                        ? "[usart] esp tx fail\n"
                                        : "[usart] dbg tx fail\n");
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
		notify=true;       /* Wake the consumer so it can drain or report overflow. */
	}else
	{
		g_esp_rx_ring[g_esp_rx_head]=data;
		g_esp_rx_head=next;
	}

	/* Long HTTP/MQTT lines must wake the task before the ring fills. */
	if((uint16_t)((g_esp_rx_head-g_esp_rx_tail)&(ESP_RX_RING_SIZE-1U)) >=
	   (uint16_t)(ESP_RX_RING_SIZE/2U))
	{
		notify=true;
	}

	/* Wake the AT task at a line/prompt boundary or half-full ring. */
	if(notify && g_esp_rx_task!=NULL)
	{
		xTaskNotifyFromISR(g_esp_rx_task,USART_RX_EVT_BIT,eSetBits,woken);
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

	portYIELD_FROM_ISR(woken);
}

//usart_print重定向
void usart_print(const char* string)
{
	BaseType_t got=pdFALSE;
	uint8_t lock=0u;
	
	if(g_print_lock!=NULL)
	{
		got=xSemaphoreTake(g_print_lock,pdMS_TO_TICKS(PRINT_LOCK_WAIT_MS));
		if(got!=pdTRUE)
			return;									/* 抢不到 → 丢掉这句，绝不阻塞调用者 */
		lock=1u;
	}
	
	usart_send_string(&ch340_usart,string);
	
	if(lock != 0U)
  xSemaphoreGive(g_print_lock);
}
