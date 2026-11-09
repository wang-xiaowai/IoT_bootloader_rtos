#include "system_state.h"
#include "FreeRTOS.h"
#include "task.h"

static system_state_t g_state;

void system_state_init(void)
{
	taskENTER_CRITICAL();
	g_state.wifi_state=WIFI_STATE_NONE;
	g_state.mqtt_ready=false;
	g_state.ota_led_state=0U;
	taskEXIT_CRITICAL();
}

bool system_state_set_wifi(wifi_state_t state)
{
	bool changed=false;

	taskENTER_CRITICAL();
	if(g_state.wifi_state!=state)
	{
		g_state.wifi_state=state;
		changed=true;
	}
	taskEXIT_CRITICAL();
	return changed;
}

wifi_state_t system_state_get_wifi(void)
{
	wifi_state_t state;

	taskENTER_CRITICAL();
	state=g_state.wifi_state;
	taskEXIT_CRITICAL();
	return state;
}

bool system_state_set_mqtt_ready(bool ready)
{
	bool changed=false;

	taskENTER_CRITICAL();
	if(g_state.mqtt_ready!=ready)
	{
		g_state.mqtt_ready=ready;
		changed=true;
	}
	taskEXIT_CRITICAL();
	return changed;
}

bool system_state_get_mqtt_ready(void)
{
	bool ready;

	taskENTER_CRITICAL();
	ready=g_state.mqtt_ready;
	taskEXIT_CRITICAL();
	return ready;
}

void system_state_set_ota_led(uint16_t state)
{
	taskENTER_CRITICAL();
	g_state.ota_led_state=state;
	taskEXIT_CRITICAL();
}

uint16_t system_state_get_ota_led(void)
{
	uint16_t state;

	taskENTER_CRITICAL();
	state=g_state.ota_led_state;
	taskEXIT_CRITICAL();
	return state;
}

void system_state_get(system_state_t *out)
{
	if(out==NULL)
		return;

	taskENTER_CRITICAL();
	*out=g_state;
	taskEXIT_CRITICAL();
}
