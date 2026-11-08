#ifndef BOARD_H_
#define BOARD_H_

#include "stm32f10x.h"
#include "usart.h"

void board_lowlevel_init(void);
void board_init(void);
usart_t *board_uart_esp(void);
usart_t *board_uart_log(void);

#endif
