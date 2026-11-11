#include "esp_mqtt.h"
#include "esp_at.h"
#include "system_state.h"
#include "app_events.h"
#include "log_service.h"
#include "secrets.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

typedef struct
{
	const char *cmd;
	uint32_t timeout_ms;
	at_ack_t ack;
	const char *log_tag;
}mqtt_boot_command_t;

static const mqtt_boot_command_t g_mqtt_boot_flow[]={
	{"AT+MQTTCLEAN=0\r\n",2000,AT_ACK_OK_OR_ERR,"mqtt cleanup"},
	{"AT+MQTTUSERCFG=0,1,\"" SECRET_ONENET_DEVICE "\",\"" SECRET_ONENET_PRODUCT "\",\"\",0,0,\"\"\r\n",
	 5000,AT_ACK_OK,"mqtt user config"},
	{"AT+MQTTLONGPASSWORD=0,120\r\n",5000,AT_ACK_PROMPT,"mqtt token prompt"},
	{SECRET_ONENET_TOKEN,8000,AT_ACK_OK,"mqtt send token"},
	{"AT+MQTTCONN=0,\"mqtts.heclouds.com\",1883,1\r\n",20000,AT_ACK_MQTT_CONNECT,"mqtt connect broker"},
	{"AT+MQTTSUB=0,\"$sys/" SECRET_ONENET_PRODUCT "/" SECRET_ONENET_DEVICE "/thing/property/set\",0\r\n",
	 5000,AT_ACK_OK,"mqtt subscribe property"},
};

#define MQTT_BOOT_COUNT (sizeof(g_mqtt_boot_flow)/sizeof(g_mqtt_boot_flow[0]))
#define MQTT_BOOT_SUBSCRIBE_INDEX 5U

#define MQTT_AUTO_RECONNECT_GRACE_MS 10000U
#define MQTT_QUERY_RETRY_MS           5000U
#define MQTT_REBUILD_RETRY_MIN_MS     5000U
#define MQTT_REBUILD_RETRY_MID_MS    10000U
#define MQTT_REBUILD_RETRY_MAX_MS    30000U
#define MQTT_QUERY_MAX_FAILURES          2U

typedef enum
{
	MQTT_REC_IDLE,
	MQTT_REC_QUERY_DELAY,
	MQTT_REC_QUERY_ACK,
	MQTT_REC_SUBSCRIBE_ACK,
	MQTT_REC_REBUILD_DELAY,
	MQTT_REC_REBUILD_ACK,
}mqtt_recovery_state_t;

static mqtt_recovery_state_t g_mqtt_recovery_state=MQTT_REC_IDLE;
static uint8_t g_mqtt_query_failures=0U;
static uint8_t g_mqtt_auto_reconnect_waited=0U;
static uint32_t g_mqtt_retry_at=0U;
static uint32_t g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MIN_MS;
static uint8_t g_mqtt_rebuild_step=0U;

static uint8_t g_mqtt_boot_started=0U;
static uint8_t g_mqtt_boot_waiting=0U;
static uint8_t g_mqtt_boot_step=0U;

static void mqtt_log_ack(const char *detail)
{
	char buf[64];
	snprintf(buf,sizeof(buf),"[ESP ACK] %s\n",detail);
	usart_print(buf);
}

static void mqtt_log_at(const char *detail)
{
	char buf[64];
	snprintf(buf,sizeof(buf),"[AT] %s\n",detail);
	usart_print(buf);
}

static void mqtt_set_ready(bool ready)
{
	if(system_state_set_mqtt_ready(ready))
		app_events_set(APP_EVT_TFT_DIRTY);
}

static bool mqtt_parse_state(uint8_t *state)
{
	const char *p=strstr(at_tx_response(),"+MQTTCONN:0,");
	char detail[32];

	if(p==NULL || state==NULL)
		return false;
	p+=sizeof("+MQTTCONN:0,")-1;
	if(*p<'0' || *p>'6')
		return false;
	*state=(uint8_t)(*p-'0');
	snprintf(detail,sizeof(detail),"mqtt state=%u",(unsigned int)*state);
	mqtt_log_ack(detail);
	return true;
}

static void mqtt_recovery_complete(void)
{
	mqtt_set_ready(true);
	g_mqtt_recovery_state=MQTT_REC_IDLE;
	g_mqtt_query_failures=0U;
	g_mqtt_auto_reconnect_waited=0U;
	g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MIN_MS;
	g_mqtt_rebuild_step=0U;
}

void esp_mqtt_request_recovery(void)
{
	mqtt_set_ready(false);
	if(g_mqtt_recovery_state!=MQTT_REC_IDLE)
		return;
	g_mqtt_query_failures=0U;
	g_mqtt_auto_reconnect_waited=0U;
	g_mqtt_retry_at=xTaskGetTickCount();
	g_mqtt_recovery_state=MQTT_REC_QUERY_DELAY;
}

static void mqtt_recovery_begin_rebuild(void)
{
	g_mqtt_rebuild_step=0U;
	g_mqtt_retry_at=xTaskGetTickCount();
	g_mqtt_recovery_state=MQTT_REC_REBUILD_DELAY;
}

static void mqtt_recovery_schedule_rebuild_retry(void)
{
	uint32_t delay_ms=g_mqtt_rebuild_retry_ms;

	mqtt_set_ready(false);
	g_mqtt_rebuild_step=0U;
	g_mqtt_retry_at=xTaskGetTickCount()+delay_ms;
	g_mqtt_recovery_state=MQTT_REC_REBUILD_DELAY;

	if(g_mqtt_rebuild_retry_ms<MQTT_REBUILD_RETRY_MID_MS)
		g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MID_MS;
	else
		g_mqtt_rebuild_retry_ms=MQTT_REBUILD_RETRY_MAX_MS;
}

static void mqtt_recovery_handle_query_failure(void)
{
	g_mqtt_query_failures++;
	if(g_mqtt_query_failures<MQTT_QUERY_MAX_FAILURES)
	{
		g_mqtt_retry_at=xTaskGetTickCount()+MQTT_QUERY_RETRY_MS;
		g_mqtt_recovery_state=MQTT_REC_QUERY_DELAY;
	}
	else
	{
		mqtt_recovery_begin_rebuild();
	}
}

void esp_mqtt_boot_start(void)
{
	g_mqtt_boot_started=1U;
	g_mqtt_boot_waiting=0U;
	g_mqtt_boot_step=0U;
}

bool esp_mqtt_boot_poll(void)
{
	const mqtt_boot_command_t *command;

	if(!g_mqtt_boot_started)
		return false;

	if(g_mqtt_boot_step>=MQTT_BOOT_COUNT)
	{
		mqtt_set_ready(true);
		return true;
	}

	command=&g_mqtt_boot_flow[g_mqtt_boot_step];
	if(!g_mqtt_boot_waiting)
	{
		at_tx_start(command->cmd,command->log_tag);
		g_mqtt_boot_waiting=1U;
		return false;
	}

	if(at_tx_parse_ack(command->ack))
	{
		g_mqtt_boot_waiting=0U;
		g_mqtt_boot_step++;
		if(g_mqtt_boot_step>=MQTT_BOOT_COUNT)
		{
			mqtt_set_ready(true);
			return true;
		}
		return false;
	}

	if(at_tx_take_event(AT_TX_EVENT_ERROR) || at_tx_timed_out(command->timeout_ms))
	{
		mqtt_log_ack("mqtt boot command error");
		g_mqtt_boot_waiting=0U;
	}
	return false;
}

bool esp_mqtt_poll(void)
{
	const mqtt_boot_command_t *command;
	uint8_t mqtt_state;

	switch(g_mqtt_recovery_state)
	{
		case MQTT_REC_IDLE:
			return false;

		case MQTT_REC_QUERY_DELAY:
			if(system_state_get_wifi()!=WIFI_STATE_CONNECTED ||
			   (int32_t)(xTaskGetTickCount()-g_mqtt_retry_at)<0)
				return false;
			at_tx_start("AT+MQTTCONN?\r\n","query mqtt state");
			g_mqtt_recovery_state=MQTT_REC_QUERY_ACK;
			return true;

		case MQTT_REC_QUERY_ACK:
			if(at_tx_take_event(AT_TX_EVENT_ACK))
			{
				if(!mqtt_parse_state(&mqtt_state))
				{
					mqtt_log_ack("mqtt state parse failed");
					mqtt_recovery_handle_query_failure();
					return true;
				}
				g_mqtt_query_failures=0U;
				if(mqtt_state==6U)
				{
					mqtt_recovery_complete();
				}
				else if(mqtt_state==4U || mqtt_state==5U)
				{
					at_tx_start(g_mqtt_boot_flow[MQTT_BOOT_SUBSCRIBE_INDEX].cmd,
					            g_mqtt_boot_flow[MQTT_BOOT_SUBSCRIBE_INDEX].log_tag);
					g_mqtt_recovery_state=MQTT_REC_SUBSCRIBE_ACK;
				}
				else if(mqtt_state==3U && !g_mqtt_auto_reconnect_waited)
				{
					g_mqtt_auto_reconnect_waited=1U;
					g_mqtt_retry_at=xTaskGetTickCount()+MQTT_AUTO_RECONNECT_GRACE_MS;
					g_mqtt_recovery_state=MQTT_REC_QUERY_DELAY;
				}
				else
				{
					mqtt_recovery_begin_rebuild();
				}
				return true;
			}
			if(at_tx_take_event(AT_TX_EVENT_ERROR))
			{
				mqtt_log_ack("mqtt query error");
				mqtt_recovery_handle_query_failure();
				return true;
			}
			if(at_tx_timed_out(2000U))
			{
				mqtt_log_at("timeout mqtt query");
				mqtt_recovery_handle_query_failure();
				return true;
			}
			return true;

		case MQTT_REC_SUBSCRIBE_ACK:
			if(at_tx_parse_ack(AT_ACK_OK))
			{
				mqtt_recovery_complete();
				return true;
			}
			if(at_tx_take_event(AT_TX_EVENT_ERROR))
			{
				mqtt_log_ack("mqtt subscribe error");
				mqtt_recovery_begin_rebuild();
				return true;
			}
			if(at_tx_timed_out(g_mqtt_boot_flow[MQTT_BOOT_SUBSCRIBE_INDEX].timeout_ms))
			{
				mqtt_log_at("timeout mqtt subscribe");
				mqtt_recovery_begin_rebuild();
				return true;
			}
			return true;

		case MQTT_REC_REBUILD_DELAY:
			if(system_state_get_wifi()!=WIFI_STATE_CONNECTED ||
			   (int32_t)(xTaskGetTickCount()-g_mqtt_retry_at)<0)
				return false;
			command=&g_mqtt_boot_flow[g_mqtt_rebuild_step];
			at_tx_start(command->cmd,command->log_tag);
			g_mqtt_recovery_state=MQTT_REC_REBUILD_ACK;
			return true;

		case MQTT_REC_REBUILD_ACK:
			command=&g_mqtt_boot_flow[g_mqtt_rebuild_step];
			if(at_tx_parse_ack(command->ack))
			{
				if(g_mqtt_rebuild_step==MQTT_BOOT_SUBSCRIBE_INDEX)
				{
					mqtt_recovery_complete();
				}
				else
				{
					g_mqtt_rebuild_step++;
					g_mqtt_retry_at=xTaskGetTickCount();
					g_mqtt_recovery_state=MQTT_REC_REBUILD_DELAY;
				}
				return true;
			}
			if(at_tx_take_event(AT_TX_EVENT_ERROR))
			{
				mqtt_log_ack("mqtt rebuild error");
				mqtt_recovery_schedule_rebuild_retry();
				return true;
			}
			if(at_tx_timed_out(command->timeout_ms))
			{
				mqtt_log_at("timeout mqtt rebuild");
				mqtt_recovery_schedule_rebuild_retry();
				return true;
			}
			return true;

		default:
			mqtt_recovery_schedule_rebuild_retry();
			return true;
	}
}
