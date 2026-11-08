#include "sensor_service.h"
#include "FreeRTOS.h"
#include "queue.h"

static QueueHandle_t g_sensor_queue=NULL;

void sensor_service_init(void)
{
	g_sensor_queue=xQueueCreate(1,sizeof(sensor_sample_t));
	configASSERT(g_sensor_queue!=NULL);
}

BaseType_t sensor_publish(const sensor_sample_t *sample)
{
	if(sample==NULL || g_sensor_queue==NULL)
		return pdFAIL;
	return xQueueOverwrite(g_sensor_queue,sample);
}

BaseType_t sensor_get_latest(sensor_sample_t *sample)
{
	if(sample==NULL || g_sensor_queue==NULL)
		return pdFAIL;
	return xQueuePeek(g_sensor_queue,sample,0);
}
