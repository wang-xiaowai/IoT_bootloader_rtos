#include "esp_wifi.h"
#include "esp_at.h"
#include "system_state.h"
#include "app_events.h"
#include "log_service.h"
#include "secrets.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

#define WIFI_AUTO_RECONNECT_GRACE_MS 20000U
#define WIFI_PARSE_STATE_DELAY       2000U
#define WIFI_RECONNECT_TIMEOUT_MS    3000U

#define ESP_EVT_WIFI_CONNECTED     "WIFI CONNECTED"
#define ESP_EVT_WIFI_GOT_IP        "WIFI GOT IP"
#define ESP_EVT_WIFI_DISCONNECT    "WIFI DISCONNECT"

/* 与启动流程中的 CWJAP 参数保持一致；该命令不会写入日志。 */
#define ESP_WIFI_JOIN_COMMAND \
	"AT+CWJAP=\"" SECRET_WIFI_SSID "\",\"" SECRET_WIFI_PASS "\"\r\n"

static uint32_t g_wifi_evt_at=0U;
static uint8_t g_wifi_reconnect_waiting=0U;
static uint8_t g_wifi_down_started=0U;
static uint32_t g_wifi_down_since=0U;

static void wifi_set_state(wifi_state_t state)
{
	if(system_state_set_wifi(state))
		app_events_set(APP_EVT_TFT_DIRTY);
}

static void wifi_log_ack(const char *detail)
{
	char buf[80];
	snprintf(buf,sizeof(buf),"[ESP ACK] %s\n",detail);
	usart_print(buf);
}

static void wifi_log_rx(const char *detail)
{
	char buf[80];
	snprintf(buf,sizeof(buf),"[ESP RX] %s\n",detail);
	usart_print(buf);
}

static void wifi_log_at(const char *detail)
{
	char buf[80];
	snprintf(buf,sizeof(buf),"[AT] %s\n",detail);
	usart_print(buf);
}

bool esp_wifi_parse_state(const char *response)
{
	/*
	+CWSTATE:<state>,<"ssid">

	OK
	*/
	const char *p;

	if(response==NULL)
		return false;
	p=strstr(response,"+CWSTATE:");
	if(p==NULL)
		return false;
	p+=sizeof("+CWSTATE:")-1U;
	if(*p<'0' || *p>'4')
		return false;

	{
		char detail[32];
		snprintf(detail,sizeof(detail),"wifi state=%c",*p);
		wifi_log_ack(detail);
	}
	/* ESP 刚发出异步状态事件后，旧查询响应可能已经过时。 */
	if((uint32_t)(xTaskGetTickCount()-g_wifi_evt_at)>WIFI_PARSE_STATE_DELAY)
		wifi_set_state((wifi_state_t)(*p-'0'));
	return true;
}

bool esp_wifi_on_async_event(const char *line)
{
	if(line==NULL)
		return false;

	if(strncmp(line,ESP_EVT_WIFI_CONNECTED,
	           sizeof(ESP_EVT_WIFI_CONNECTED)-1U)==0)
	{
		wifi_log_rx("wifi connected");
		wifi_set_state(WIFI_STATE_CONNECTING);
		g_wifi_evt_at=xTaskGetTickCount();
		return true;
	}
	if(strncmp(line,ESP_EVT_WIFI_GOT_IP,
	           sizeof(ESP_EVT_WIFI_GOT_IP)-1U)==0)
	{
		wifi_log_rx("wifi got ip");
		wifi_set_state(WIFI_STATE_CONNECTED);
		g_wifi_evt_at=xTaskGetTickCount();
		return true;
	}
	if(strncmp(line,ESP_EVT_WIFI_DISCONNECT,
	           sizeof(ESP_EVT_WIFI_DISCONNECT)-1U)==0)
	{
		wifi_log_rx("wifi disconnected");
		wifi_set_state(WIFI_STATE_DISCONNECT);
		g_wifi_evt_at=xTaskGetTickCount();
		return true;
	}
	return false;
}

bool esp_wifi_is_async_line(const char *line)
{
	if(line==NULL)
		return false;
	return strcmp(line,ESP_EVT_WIFI_CONNECTED)==0 ||
	       strcmp(line,ESP_EVT_WIFI_GOT_IP)==0 ||
	       strcmp(line,ESP_EVT_WIFI_DISCONNECT)==0;
}

bool esp_wifi_poll(void)
{
	if(g_wifi_reconnect_waiting)
	{
		if(at_tx_take_event(AT_TX_EVENT_ACK))
		{
			wifi_log_ack("wifi reconnect ok");
			wifi_set_state(WIFI_STATE_CONNECTED);
			g_wifi_reconnect_waiting=0U;
		}
		else if(at_tx_take_event(AT_TX_EVENT_ERROR))
		{
			wifi_log_ack("wifi reconnect error");
			g_wifi_reconnect_waiting=0U;
		}
		else if(at_tx_timed_out(WIFI_RECONNECT_TIMEOUT_MS))
		{
			wifi_log_at("timeout wifi reconnect");
			g_wifi_reconnect_waiting=0U;
		}
		return true;
	}

	if(system_state_get_wifi()!=WIFI_STATE_CONNECTED &&
	   system_state_get_wifi()!=WIFI_STATE_CONNECTING)
	{
		if(!g_wifi_down_started)
		{
			g_wifi_down_started=1U;
			g_wifi_down_since=xTaskGetTickCount();
			usart_print("[wifi]down timer start\n");
		}

		/* 先给 ESP 自己重连的宽限窗口，超时后才由 STM32 主动发命令。 */
		if((uint32_t)(xTaskGetTickCount()-g_wifi_down_since)<WIFI_AUTO_RECONNECT_GRACE_MS)
			return true;

		g_wifi_down_started=0U;
		usart_print("[periodic]wifi_checking:wifi disconnect\n");
		at_tx_start(ESP_WIFI_JOIN_COMMAND,"reconnect wifi");
		g_wifi_reconnect_waiting=1U;
		return true;
	}

	g_wifi_down_started=0U;
	return false;
}
