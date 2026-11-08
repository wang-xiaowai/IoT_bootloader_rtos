#include "stm32f10x.h"
#include "dht11.h"
#include "usart.h"
#include "log_service.h"
#include "Delay.h"
#include "stdbool.h"
#include "FreeRTOS.h"
#include "task.h"

#define DHT11_DATA_PORT		GPIOB
#define DHT11_DATA_PIN  	GPIO_Pin_9
#define DHT11_DATA_LOW  	GPIO_WriteBit(DHT11_DATA_PORT,DHT11_DATA_PIN,Bit_RESET);
#define DHT11_DATA_HIGH   GPIO_WriteBit(DHT11_DATA_PORT,DHT11_DATA_PIN,Bit_SET);

#define DHT11_START_LOW_MS          19U			//19ms低电平时序要求

//输入配置
static void dht11_input_init(void)
{
	GPIO_InitTypeDef gpio;
	gpio.GPIO_Mode = GPIO_Mode_IPU;
	gpio.GPIO_Pin = DHT11_DATA_PIN;
	gpio.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(DHT11_DATA_PORT,&gpio);
}
//输出配置
static void dht11_output_init(void)
{
	GPIO_InitTypeDef gpio;
	gpio.GPIO_Mode = GPIO_Mode_Out_OD;
	gpio.GPIO_Pin = DHT11_DATA_PIN;
	gpio.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(DHT11_DATA_PORT,&gpio);
	DHT11_DATA_HIGH;
}

static void dht11_start(void)
{
	dht11_output_init();
	DHT11_DATA_LOW;
	vTaskDelay(DHT11_START_LOW_MS);
	DHT11_DATA_HIGH;
	DWT_Delay_us(30);
}

volatile uint32_t g_bug_count=0;
volatile uint32_t g_first_tick=0;
volatile uint32_t g_bug_last_event=0;

//超时保护函数，不要用死循环，增加调试问题，等的是"离开 ack 电平"
static bool dht11_wait_ack(uint8_t ack,uint32_t timeout_us)
{
	uint32_t start = DWT_Tick_Get();
	uint32_t target_tick = timeout_us*(SystemCoreClock/1000000);
	while(GPIO_ReadInputDataBit(DHT11_DATA_PORT,DHT11_DATA_PIN)==ack)
	{
		if(DWT_Tick_Get()-start >= target_tick) //超时任未应答
		{
			g_bug_count++;
			g_bug_last_event=ack;
			if(g_bug_count==1)
			{
				g_first_tick=DWT_Tick_Get();
			}
			usart_print("Dht11 Wait ack timeout\n");
			return false;
		}
	}
	return true;
}	

/*
 * 起始低电平结束后的微秒级协议仍在一次调用内完成。
 * 这一段约占用 4 ms，但比原来连同 19 ms 起始低电平一起忙等明显缩短。
 */
bool dht11_read_frame(float* temp,float* humi)
{
	uint16_t rxbuf[40];
	dht11_start();
	dht11_input_init();
	if(!dht11_wait_ack(Bit_RESET,200))		//传感器把数据总线（SDA）拉低83µs
	{
		//打印错误日志
		return false;
	}
	if(!dht11_wait_ack(Bit_SET,200))	//传感器接高87µs
	{
		//打印错误日志
		return false;
	}
	for(uint16_t i=0;i<40;i++)
	{
		if(!dht11_wait_ack(Bit_RESET,200))//传感器把数据总线（SDA）拉低
		{
			//打印错误日志
			return false;
		}
		DWT_Delay_us(40);
		rxbuf[i]=GPIO_ReadInputDataBit(DHT11_DATA_PORT,DHT11_DATA_PIN);
		if(!dht11_wait_ack(Bit_SET,200))		//等待数据传输结束
		{
			//打印错误日志
			return false;
		}
	}
	uint16_t humi_h=0,humi_l=0,temp_h=0,temp_l=0,check=0;
	for(uint16_t j=0;j<8;j++)
	{
		humi_h += rxbuf[j+8*0]<<(7-j);
		humi_l += rxbuf[j+8*1]<<(7-j);
		temp_h += rxbuf[j+8*2]<<(7-j);
		temp_l += rxbuf[j+8*3]<<(7-j);
		check  += rxbuf[j+8*4]<<(7-j);
	}
	if((humi_h+humi_l+temp_h+temp_l)==check)
	{
		*temp = (float)temp_h;
		*humi = (float)humi_h;
		return true;
	}
	usart_print("Dht11 checksum error\n");
	return false;
}



