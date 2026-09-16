#ifndef USART_H_
#define USART_H_

#include "stm32f10x.h"
#include "stdio.h"
#include "stdint.h"
#include "string.h"

#define RX_BUF_SIZE 1024
#define MQTT_EVENT_BUF_SIZE 256

typedef struct {
	USART_TypeDef* usart;
	GPIO_TypeDef*  port;
	uint16_t		 tx_pin;
	uint16_t		 rx_pin;
	uint32_t   baudrate;
}usart_t;

extern uint8_t rxbuf[RX_BUF_SIZE];
extern uint8_t mqtt_event_buf[MQTT_EVENT_BUF_SIZE];

extern volatile uint8_t rx_flag,rx_err_flag,rx_prompt_flag,rx_mqtt_flag;
extern usart_t esp_usart;
extern usart_t ch340_usart;

void usart_init(usart_t* usart);
void usart_interrupt_init(usart_t* x_urt);
void usart_send_string(usart_t* x_urt,const char* string);
void usart_print(const char* string);

#endif
