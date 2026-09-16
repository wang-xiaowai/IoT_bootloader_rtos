#ifndef LED_H_
#define LED_H_

#include "stm32f10x.h"

typedef struct {
    GPIO_TypeDef *port;
    uint16_t      pin;
    uint8_t       active;     /* 1=高电平亮, 0=低电平亮 */
} led_t;

/* 模块内定义，其他文件 include 即可直接用 */
extern led_t led_sys;
extern led_t led_net;

void led_init(led_t *led);
void led_on(led_t *led);
void led_off(led_t *led);
void led_toggle(led_t *led);

#endif
