#include "stm32f10x.h"
#include "key.h"

void key_init(key_t *key)
{
	GPIO_InitTypeDef gpio;
	gpio.GPIO_Mode = GPIO_Mode_IPU;			/* 上拉输入，按下为低电平 */
	gpio.GPIO_Pin = key->pin;
	GPIO_Init(key->port, &gpio);
}

bool key_press(key_t *key)
{
	bool pressed_event = false;
	uint8_t key_pressed = GPIO_ReadInputDataBit(key->port, key->pin);

	switch(key->state)
	{
		case 0:
		{
			if(!key_pressed)
			{
				key->state++;
			}
			break;
		}
		case 1:
		{
			/* 调用周期是 10 ms，第二次仍为低电平才确认按下。 */
			if(!key_pressed)
			{
				key->state++;
			}
			else
			{
				key->state = 0;
			}
			break;
		}
		case 2:
		{
			/* 松开时才产生一次单击事件，避免长按期间重复触发。 */
			if(key_pressed)
			{
				pressed_event = true;
				key->state = 0;
			}
			break;
		}
	}

	return pressed_event;
}
