#include "stm32f10x.h"
#include "stdbool.h"
#include "Delay.h"
#include "usart.h"
#include "FreeRTOS.h"   
#include "semphr.h"
#include "esp_at.h"

 #define PRINT_LOCK_WAIT_MS 50

uint8_t rxbuf[RX_BUF_SIZE]={0};
uint8_t mqtt_event_buf[MQTT_EVENT_BUF_SIZE];
volatile uint8_t rx_flag,rx_err_flag,rx_prompt_flag,rx_mqtt_flag;
volatile uint16_t rx_len,rx_line_start;

//结构体封装																																						esp默认115200
usart_t esp_usart={.usart=USART2, .port=GPIOA, .tx_pin=GPIO_Pin_2, .rx_pin=GPIO_Pin_3, .baudrate=115200};
usart_t ch340_usart={.usart=USART1, .port=GPIOA, .tx_pin=GPIO_Pin_9, .rx_pin=GPIO_Pin_10, .baudrate=115200};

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
	nvic_initstruct.NVIC_IRQChannel=USART2_IRQn;
	nvic_initstruct.NVIC_IRQChannelCmd=ENABLE;
	/*
	 * Was 0 (highest). FreeRTOS requires any ISR that calls an "...FromISR"
	 * API to sit at or below configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY,
	 * which is 5 here. Priority 0 additionally outranks the mask level the
	 * kernel uses to protect its own critical sections.
	 *
	 * Phase D adds xQueueSendFromISR() from this ISR to hand AT events to a
	 * task, so the value has to be corrected before then. 6 it is.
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

void USART2_IRQHandler(void)
{
	BaseType_t woken=pdFALSE;

	if(USART_GetITStatus(esp_usart.usart,USART_IT_RXNE))			//收到数据
	{
		uint8_t rx_data=(uint8_t)USART_ReceiveData(esp_usart.usart);	//读DR同时清中断标志位
		if(rx_len>=RX_BUF_SIZE-1U)
		{
			rx_len=0;																//预留字符串结束符位置
			rx_line_start=0;
		}
		rxbuf[rx_len++]=rx_data;
		if(rx_data=='>')
		{
			rxbuf[rx_len]='\0';
			rx_prompt_flag=1;												//长密码或RAW数据输入提示
			rx_len=0;
			rx_line_start=0;
			esp_at_notify_from_isr(&woken);
		}else if(rx_len >=4 
			&& rxbuf[rx_len-1]=='\n' && rxbuf[rx_len-2]=='\r' 
			&& rxbuf[rx_len-3]=='K'&& rxbuf[rx_len-4]=='O')			//等完整ok
		{
			rxbuf[rx_len]='\0';
			rx_flag=1;
			rx_len=0;
			rx_line_start=0;
			esp_at_notify_from_isr(&woken);
		}else if(rx_len>=7
			&& rxbuf[rx_len-1]=='\n' && rxbuf[rx_len-2]=='\r' 
			&& rxbuf[rx_len-3]=='R' && rxbuf[rx_len-4]=='O'
			&& rxbuf[rx_len-5]=='R' && rxbuf[rx_len-6]=='R' 
			&& rxbuf[rx_len-7]=='E')
		{
			rxbuf[rx_len]='\0';
			rx_err_flag=1;
			rx_len=0;
			rx_line_start=0;
			esp_at_notify_from_isr(&woken);
		}else if(rx_len>=12 && memcmp(rxbuf,"+MQTTSUBRECV",12)==0 
		  && rxbuf[rx_len-1]=='\n' && rxbuf[rx_len-2]=='\r')							//pc下发命令
		{
			if(!rx_mqtt_flag&& rx_len<MQTT_EVENT_BUF_SIZE)
			{
				rxbuf[rx_len]='\0';
				memcpy(mqtt_event_buf,rxbuf,rx_len+1);			//复制
				rx_mqtt_flag=1;
			}else{}//没消费rx_mqtt_flag（发太快），或者长度越界,错误处理
				rx_len=0;		//怎么样都得清空缓冲区，不然会污染下一条命令
				rx_line_start=0;
			esp_at_notify_from_isr(&woken);
		}else if(rx_data=='\n')
		{
			/* 无人认领的一行：ESP 主动推的异步事件。
         只把它拷出去，绝不动 rx_len —— 现有解析依赖 rxbuf 累积多行。*/
			rxbuf[rx_len]='\0';
			esp_at_post_event((const char*)&rxbuf[rx_line_start],(uint16_t)(rx_len-rx_line_start),&woken);
			rx_line_start=rx_len;			/* 下一行从这里开始 */
		}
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
