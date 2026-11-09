#include "cloud_data_service.h"
#include "queue.h"

/*
 * 时间和天气都是“只关心最新值”的数据，因此各用长度 1 的队列作为快照邮箱。
 * 发布端覆盖旧值，读取端 peek 但不取走，允许多个消费者读取同一份最新快照。
 */
static QueueHandle_t g_time_queue=NULL;
static QueueHandle_t g_weather_queue=NULL;

void cloud_data_service_init(void)
{
	g_time_queue=xQueueCreate(1,sizeof(cloud_time_t));
	g_weather_queue=xQueueCreate(1,sizeof(cloud_weather_t));
	configASSERT(g_time_queue!=NULL);
	configASSERT(g_weather_queue!=NULL);
}

BaseType_t cloud_data_publish_time(const cloud_time_t *time)
{
	if(time==NULL || g_time_queue==NULL)
		return pdFAIL;
	return xQueueOverwrite(g_time_queue,time);
}

bool cloud_data_get_time(cloud_time_t *out)
{
	if(out==NULL || g_time_queue==NULL)
		return false;
	return (xQueuePeek(g_time_queue,out,0)==pdPASS);
}

BaseType_t cloud_data_publish_weather(const cloud_weather_t *weather)
{
	if(weather==NULL || g_weather_queue==NULL)
		return pdFAIL;
	return xQueueOverwrite(g_weather_queue,weather);
}

bool cloud_data_get_weather(cloud_weather_t *out)
{
	if(out==NULL || g_weather_queue==NULL)
		return false;
	return (xQueuePeek(g_weather_queue,out,0)==pdPASS);
}
