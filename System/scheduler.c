#include "scheduler.h"
#include "stm32f10x.h"                  // Device header
#include "FreeRTOS.h"
#include "task.h"

void scheduler_run(task_t task[],uint32_t count)
{
	for(uint32_t i=0;i<count;i++)
	{
		if((xTaskGetTickCount()-task[i].last_tick)>=task[i].interval)			//判断任务延时是否到了
		{
			task[i].last_tick=xTaskGetTickCount();			//重置时间
			task[i].func();										//调用任务
		}
	}
}
