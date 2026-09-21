#ifndef MLOOP_H_
#define MLOOP_H_

#include "stdint.h"
#include "FreeRTOS.h"
#include "queue.h"

typedef void(*task_func_t)(void);		//函数指针类型定义

typedef struct{
	uint32_t interval;		//间隔(ms)
	uint32_t last_tick;		//上次执行时的tick值
	task_func_t func;		//要执行的函数(回调)
}task_t;

typedef struct
{
    float temperature;
    float humidity;
    BaseType_t valid;
    TickType_t sample_tick;
} sensor_sample_t;

extern QueueHandle_t g_sensor_queue;

void mloop_init(void);
void dump_stack_watermark(void);
extern task_t g_tasks[];

#endif
