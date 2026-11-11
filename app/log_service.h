#ifndef LOG_SERVICE_H_
#define LOG_SERVICE_H_

#include "stdint.h"

void log_service_init(void);
void log_task(void *param);
void usart_print(const char* string);

/* 诊断输出专用：队列满时让出 CPU，等待 logger_task 排空后再重试。 */
#define LOG_DIAGNOSTIC_TIMEOUT_MS 20U
void usart_print_wait(const char* string,uint32_t timeout_ms);
uint32_t log_drop_count(void);

#endif
