#ifndef ESP_AT_H_
#define ESP_AT_H_

#include "stm32f10x.h"
#include "stdint.h"
#include "stdbool.h"
#include <stdlib.h>
#include "stdio.h"
#include "string.h"
#include "FreeRTOS.h"
#include "task.h"

typedef struct{
	char week[4];
	char month[4];
	uint16_t day;
	uint16_t hour;
	uint16_t minute;
	uint16_t second;
	uint16_t year;
}esp_time_t;

//wifi连接状态，决定后面的天气，时间，mqtt的连接读取问题
typedef enum{
	WIFI_STATE_NONE=0,					//ESP32 station 尚未进行任何 Wi-Fi 连接
	WIFI_STATE_NO_IP=1,   			// 已连接AP，但还没有获取IPv4地址
	WIFI_STATE_CONNECTED=2,			//ESP32 station 已经连接上 AP，并已经获取到 IPv4 地址
	WIFI_STATE_CONNECTING=3,   	// 正在连接或重连
	WIFI_STATE_DISCONNECT=4,		//ESP32 station 处于 Wi-Fi 断开状态
}wifi_state_t;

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

extern uint16_t g_matt_set_ota_led_state;
extern wifi_state_t g_wifi_sate;

/* AT RX events are delivered as task-notification bits. */
#define AT_EVT_ACK       ((uint32_t)0x00000001UL)
#define AT_EVT_ERROR     ((uint32_t)0x00000002UL)
#define AT_EVT_PROMPT    ((uint32_t)0x00000004UL)
#define AT_EVT_MQTT      ((uint32_t)0x00000008UL)
#define AT_EVT_LINE      ((uint32_t)0x00000010UL)

void esp_at_init(void);
bool esp_at_get_cloud(esp_cloud_t *out);
bool esp_at_get_time(esp_time_t *out);
void esp_at_post_event(const char* line,uint16_t len,BaseType_t *pxHigherPriorityTaskWoken);
void esp_at_set_task_handle(TaskHandle_t task_handle);
void esp_at_notify_from_isr(uint32_t bits,BaseType_t *pxHigherPriorityTaskWoken);
void esp_at_merge_events(uint32_t bits);
void esp_at_mqtt_update_sensor(uint8_t valid,int16_t temperature,uint16_t humidity);
void AT_flow_task(void);

#endif
