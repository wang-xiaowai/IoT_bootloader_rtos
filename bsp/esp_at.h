#ifndef ESP_AT_H_
#define ESP_AT_H_

#include "stm32f10x.h"
#include "stdint.h"
#include "stdbool.h"
#include <stdlib.h>
#include "stdio.h"
#include "string.h"

typedef struct{
	uint16_t len;			/* 实际字节数，不含结束符 */
	char line[62];		/* 留 1 字节给 '\0'，整个元素 64 字节 */
}esp_event_t;

/* AT 事务结果类型；消费者按自己的顺序调用 at_tx_take_event()。 */
typedef enum{
	AT_TX_EVENT_NONE=0,
	AT_TX_EVENT_ACK,
	AT_TX_EVENT_ERROR,
	AT_TX_EVENT_PROMPT,
}at_tx_event_t;


void esp_at_init(void);
void esp_at_post_event(const char* line,uint16_t len);
bool esp_at_rx_process(void);
void AT_flow_task(void);

/* AT 事务边界：上层模块通过这些接口使用 AT，不直接访问内部缓冲。 */
void at_tx_start(const char *command,const char *log_tag);
bool at_tx_take_event(at_tx_event_t event);
bool at_tx_timed_out(uint32_t timeout_ms);
const char *at_tx_response(void);


#endif
