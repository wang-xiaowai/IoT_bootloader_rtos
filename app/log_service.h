#ifndef LOG_SERVICE_H_
#define LOG_SERVICE_H_

#include "stdint.h"

void log_service_init(void);
void log_task(void *param);
void usart_print(const char* string);
uint32_t log_drop_count(void);

#endif
