#ifndef ESP_AT_H_
#define ESP_AT_H_

#include "stm32f10x.h"
#include "stdint.h"
#include "stdbool.h"
#include <stdlib.h>
#include "stdio.h"
#include "string.h"

typedef struct{
	char week[4];
	char month[4];
	uint16_t day;
	uint16_t hour;
	uint16_t minute;
	uint16_t second;
	uint16_t year;
}esp_time_t;

typedef enum{
	ESP_CITY_UNKNOWN=0,
	ESP_CITY_MAOMING,
	ESP_CITY_GUANGZHOU,
}esp_city_t;

typedef struct{
	uint16_t size;				//HTTPCLIENT返回的JSON字节数
	esp_city_t city;			//界面只关心茂名、广州和未知
	uint8_t cloud_code;		//心知天气代码：0~38或99
	int16_t temperature;		//接口返回的室外温度，允许负数
	uint8_t valid;				//只有完整解析成功后才置1
	uint32_t update_id;		//成功更新后递增，供显示任务判断是否重画
}esp_cloud_t;

typedef struct{
	uint16_t len;			/* 实际字节数，不含结束符 */
	char line[62];		/* 留 1 字节给 '\0'，整个元素 64 字节 */
}esp_event_t;

void esp_at_init(void);
bool esp_at_get_cloud(esp_cloud_t *out);
bool esp_at_get_time(esp_time_t *out);
void esp_at_post_event(const char* line,uint16_t len);
bool esp_at_rx_process(void);
void AT_flow_task(void);

#endif
