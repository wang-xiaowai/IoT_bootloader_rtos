#include "stm32f10x.h"
#include "key.h"

key_t key_ota = {.state = 0, .port = GPIOC, .pin = GPIO_Pin_13, .active = 0, .display = 0};		//ota按键
key_t key_user= {.state = 0, .port = GPIOB, .pin = GPIO_Pin_14, .active = 0, .display = 0};		//用户按键

void key_init(key_t *key)
{
	GPIO_InitTypeDef gpio;
	gpio.GPIO_Mode=GPIO_Mode_IPU;			//按下低电平，上拉输入
	gpio.GPIO_Pin=key->pin;
	GPIO_Init(key->port,&gpio);
}

void key_press(key_t *key)
{
	uint8_t key_pressed = GPIO_ReadInputDataBit(key->port,key->pin);
	switch(key->state)
	{
		case 0:
		{
			if(!key_pressed)			//低电平按下
			{
				key->state++;
			}
			break;
		}
		case 1:
		{
			if(!key_pressed)		//10ms消抖
			{
				key->state++;
			}else
			{
				key->state = 0;
			}
			break;
		}
		case 2:
		{
			if(key_pressed)				//松手触发
			{
				key->active=1;
				key->state = 0;
			}											
			break;
		}
	}
}

