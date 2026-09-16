#include "led.h"

/* 实例定义 */
led_t led_sys = {.port = GPIOB, .pin = GPIO_Pin_3, .active = 1}; 			//系统灯（绿色）
led_t led_net = {.port = GPIOB, .pin = GPIO_Pin_4, .active = 1};			//网络灯（蓝色）OTA

/* ================================================================
 * 通用 LED 驱动（port/pin/active 完全由结构体描述）
 *
 * 用法：
 *   led_t led_sys = { .port = GPIOB, .pin = GPIO_Pin_3, .active = 0 };
 *   led_t led_net = { .port = GPIOB, .pin = GPIO_Pin_4, .active = 0 };
 *
 *   led_init(&led_sys);
 *   led_init(&led_net);
 *   led_on(&led_sys);
 * ================================================================ */

void led_init(led_t *led)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Pin   = led->pin;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(led->port, &gpio);

    led_off(led);   /* 初始熄灭 */
}

void led_on(led_t *led)
{
    if (led->active)  GPIO_SetBits(led->port, led->pin);
    else              GPIO_ResetBits(led->port, led->pin);
}

void led_off(led_t *led)
{
    if (led->active)  GPIO_ResetBits(led->port, led->pin);
    else              GPIO_SetBits(led->port, led->pin);
}

void led_toggle(led_t *led)
{
    if (GPIO_ReadOutputDataBit(led->port, led->pin) == Bit_SET)
        GPIO_ResetBits(led->port, led->pin);
    else
        GPIO_SetBits(led->port, led->pin);
}
