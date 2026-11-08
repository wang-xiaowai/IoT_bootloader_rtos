#ifndef SENSOR_SERVICE_H_
#define SENSOR_SERVICE_H_

#include "FreeRTOS.h"
#include "task.h"

typedef struct
{
	float temperature;
	float humidity;
	BaseType_t valid;
	TickType_t sample_tick;
}sensor_sample_t;

void sensor_service_init(void);
BaseType_t sensor_publish(const sensor_sample_t *sample);
BaseType_t sensor_get_latest(sensor_sample_t *sample);

#endif
