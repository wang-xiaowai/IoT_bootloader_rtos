#ifndef SCHEDULER_H_
#define SCHEDULER_H_

#include "stdint.h"

typedef void(*task_func_t)(void);		//函数指针类型定义

typedef struct{
	uint32_t interval;		//间隔(ms)
	uint32_t last_tick;		//上次执行时的tick值
	task_func_t func;		//要执行的函数(回调)
}task_t;

void scheduler_run(task_t task[],uint32_t count);

#endif
