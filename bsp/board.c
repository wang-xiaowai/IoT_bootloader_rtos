#include "board.h"
#include "Delay.h"
#include "usart.h"
#include "oled.h"
#include "led.h"
#include "key.h"
#include "st7789.h"
#include "esp_at.h"
#include "dht11.h"
#include "watch_dog.h"
#include "log_service.h"
#include "misc.h"		/* NVIC_PriorityGroupConfig() */

#define DEBUG 0
/*
 * Bring-up phase B/C: the IWDG stays off. Debugging this port means stopping at
 * breakpoints and single-stepping, and both of those starve the dog - leaving
 * it armed would reset the board every ten seconds and bury the actual fault.
 * Phase D re-arms it together with the per-task heartbeat bits.
 */
#define WATCH_DOG_ENABLE 1

static usart_t g_esp_usart={.usart=USART2, .port=GPIOA, .tx_pin=GPIO_Pin_2, .rx_pin=GPIO_Pin_3, .baudrate=115200, .irq=USART2_IRQn};
static usart_t g_log_usart={.usart=USART1, .port=GPIOA, .tx_pin=GPIO_Pin_9, .rx_pin=GPIO_Pin_10, .baudrate=115200, .irq=USART1_IRQn};

usart_t *board_uart_esp(void)
{
	return &g_esp_usart;
}

usart_t *board_uart_log(void)
{
	return &g_log_usart;
}

void board_lowlevel_init(void)
{
	//led，dht11时钟
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1,ENABLE);
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2,ENABLE);
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA,ENABLE);		//st7789,串口调试时钟
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1,ENABLE);
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC,ENABLE);	//按键时钟
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_SPI1,ENABLE);		//st7789外设硬件spi1

	/* PB3(JTDO) PB4(JNTRST) 释放为普通 GPIO，保留 SWD(PA13/PA14) */	//不做处理，硬件的gpio口永远测不到高电平，但软件寄存器可以写
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);					//软件判断高低电平能过，但是灯就是不亮
	GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);			//这就是能写寄存器，但是硬件没反应的问题
	
	/*
	 * SysTick is now owned by FreeRTOS. port.c programs it from
	 * configCPU_CLOCK_HZ / configTICK_RATE_HZ and installs its own handler, so
	 * the old 1 ms SysTick_Config() call here would be overwritten by
	 * xPortStartScheduler() anyway.
	 *
	 * Priority grouping: FreeRTOS needs every implemented priority bit to be a
	 * pre-emption bit. Group_4 writes AIRCR.PRIGROUP = 3, the largest value
	 * port.c accepts (it asserts PRIGROUP <= 3). Group_0/1/2 write 7/6/5 and
	 * would trip that assert immediately. Reset leaves the field at 0, which is
	 * accepted too, but setting it explicitly states the intent.
	 */
	NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);
#if(DEBUG)	//pb12,pa6
	GPIO_InitTypeDef gpio;
  gpio.GPIO_Mode  = GPIO_Mode_Out_PP;       /* hardware SPI1: alternate function push-pull */
  gpio.GPIO_Pin   = GPIO_Pin_6;
  gpio.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(GPIOA, &gpio);
	
  gpio.GPIO_Mode  = GPIO_Mode_Out_PP;       /* hardware SPI1: alternate function push-pull */
  gpio.GPIO_Pin   = GPIO_Pin_12;
  gpio.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(GPIOB, &gpio);
#endif
}

void board_init(void)
{
	usart_t *log_uart=board_uart_log();
	usart_t *esp_uart=board_uart_esp();

	usart_init(log_uart);
	usart_tx_interrupt_init(log_uart);
	usart_init(esp_uart);
	usart_interrupt_init(esp_uart);

	log_service_init();
	#if(WATCH_DOG_ENABLE)
	watch_dog_init();				//程序定期喂狗，调试时记得把这任务关了
	#endif
	DWT_Init();
	oled_init();
	esp_at_init();
	led_init(&led_sys);
	led_init(&led_net);
	key_init(&key_ota);
	key_init(&key_user);
	st7789_init();
}

