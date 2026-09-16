#ifndef KEY_H_
#define KEY_H_

#include "stm32f10x.h"

typedef struct {
		uint16_t state;
    GPIO_TypeDef *port;
    uint16_t      pin;
    uint8_t       active;     /* 按键按下标志位,按键按下低电平 */
		uint8_t       display;
} key_t;

/* 模块内定义，其他文件 include 即可直接用 */
extern key_t key_ota;
extern key_t key_user;

void key_init(key_t *key);
void key_press(key_t *key);

#endif
