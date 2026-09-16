#ifndef MLOOP_H_
#define MLOOP_H_

#include "scheduler.h"

void mloop_init(void);
void main_loop(void);
void dump_stack_watermark(void);
extern task_t g_tasks[];

#endif
