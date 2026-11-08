#ifndef USART_H_
#define USART_H_

#include "stm32f10x.h"
#include "stdio.h"
#include "stdint.h"
#include "string.h"
#include "stdbool.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#define ESP_RX_RING_SIZE 512U
#define ESP_TX_RING_SIZE 512U
#define USART_RX_EVT_BIT ((uint32_t)0x00000001UL)
#define USART_TX_TIMEOUT_MS 200U

typedef struct {
	USART_TypeDef* usart;
	GPIO_TypeDef*  port;
	uint16_t		 tx_pin;
	uint16_t		 rx_pin;
	uint32_t   baudrate;
	IRQn_Type irq;

	/* 每个串口独立的异步发送状态，不能和另一个串口共用。 */
	uint8_t tx_ring[ESP_TX_RING_SIZE];
	volatile uint16_t tx_head;
	volatile uint16_t tx_tail;
	SemaphoreHandle_t tx_done;
}usart_t;

extern usart_t esp_usart;
extern usart_t ch340_usart;

void usart_init(usart_t* usart);
void usart_interrupt_init(usart_t* x_urt);
void usart_tx_interrupt_init(usart_t* x_urt);
bool usart_send_string(usart_t* x_urt,const char* string);
void usart_print(const char* string);
void usart_logger_task(void *param);
uint32_t usart_log_drop_count(void);
void usart_rx_set_notify_task(TaskHandle_t task_handle);
bool usart_rx_pop(uint8_t *data);
uint32_t usart_rx_overflow_count(void);

#endif
