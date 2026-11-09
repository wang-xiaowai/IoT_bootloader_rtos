#include "debug_action.h"
#include "log_service.h"
#include "mloop.h"
#include "rt_time_stats.h"

/*
 * OTA 键在当前工程不再触发升级，只作为运行时诊断入口。
 * 具体动作放在应用层，按键驱动和 key_task 都不需要知道打印细节。
 */
void debug_action_dump_runtime(void)
{
	usart_print("[key] dump stack watermark\n");
	dump_stack_watermark();
	usart_print("[key] dump cpu usage\n");
	dump_cpu_usage();
}
