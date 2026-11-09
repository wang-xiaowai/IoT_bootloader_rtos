#include "app_events.h"

/*
 * 应用事件组由服务层持有，User/main.c 只负责启动时初始化。
 * 这样按键、传感器和显示模块依赖的是 app_events 接口，而不是入口文件里的静态变量。
 */
static EventGroupHandle_t g_app_events=NULL;

void app_events_init(void)
{
	g_app_events=xEventGroupCreate();
	configASSERT(g_app_events!=NULL);
}

void app_events_set(EventBits_t bits)
{
	if(g_app_events!=NULL)
	{
		xEventGroupSetBits(g_app_events,bits);
	}
}

EventBits_t app_events_wait(EventBits_t bits,BaseType_t clear_on_exit,
                            TickType_t timeout)
{
	if(g_app_events==NULL)
	{
		return (EventBits_t)0;
	}
	return xEventGroupWaitBits(g_app_events,bits,clear_on_exit,pdFALSE,timeout);
}

bool app_events_take(EventBits_t bits)
{
	EventBits_t before;

	if(g_app_events==NULL)
	{
		return false;
	}

	/* 清位和判断由同一个事件组操作完成，避免“看到事件但清错别人”的竞态。 */
	before=xEventGroupClearBits(g_app_events,bits);
	return ((before & bits)!=0U);
}
