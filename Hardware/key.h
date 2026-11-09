#ifndef KEY_H_
#define KEY_H_

#include <stdbool.h>
#include "stm32f10x.h"

typedef struct {
	uint16_t state;
	GPIO_TypeDef *port;
	uint16_t pin;
} key_t;

/*
 * 按键驱动只保存硬件引脚和消抖状态。
 * display 属于界面状态，active 属于应用事件，都不应放进 GPIO 驱动。
 */
void key_init(key_t *key);

/*
 * 每 10 ms 调一次。检测到一次完整按下再松开时返回 true。
 * 事件通过返回值交给上层，不在 key_t 中跨模块共享。
 */
bool key_press(key_t *key);

#endif
