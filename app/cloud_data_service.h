#ifndef CLOUD_DATA_SERVICE_H_
#define CLOUD_DATA_SERVICE_H_

#include <stdbool.h>
#include <stdint.h>
#include "FreeRTOS.h"

typedef struct{
	char week[4];
	char month[4];
	uint16_t day;
	uint16_t hour;
	uint16_t minute;
	uint16_t second;
	uint16_t year;
}cloud_time_t;

typedef enum{
	CLOUD_CITY_UNKNOWN=0,
	CLOUD_CITY_MAOMING,
	CLOUD_CITY_GUANGZHOU,
}cloud_city_t;

typedef struct{
	uint16_t size;			/* HTTPCLIENT 返回的 JSON 字节数 */
	cloud_city_t city;		/* 当前只区分茂名、广州和未知 */
	uint8_t cloud_code;		/* 心知天气代码：0~38、99 */
	int16_t temperature;	/* 接口返回的摄氏度，整数 */
	uint8_t valid;			/* 只有解析成功发布后才为 1 */
	uint32_t update_id;		/* 成功更新代号，用于显示端判断是否重绘 */
}cloud_weather_t;

void cloud_data_service_init(void);
BaseType_t cloud_data_publish_time(const cloud_time_t *time);
bool cloud_data_get_time(cloud_time_t *out);
BaseType_t cloud_data_publish_weather(const cloud_weather_t *weather);
bool cloud_data_get_weather(cloud_weather_t *out);
bool cloud_data_ingest_time_response(const char *response);
bool cloud_data_ingest_weather_response(const char *response);

#endif
