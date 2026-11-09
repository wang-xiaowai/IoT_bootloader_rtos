#ifndef SYSTEM_STATE_H_
#define SYSTEM_STATE_H_

#include "stdint.h"
#include "stdbool.h"

typedef enum
{
	WIFI_STATE_NONE=0,
	WIFI_STATE_NO_IP=1,
	WIFI_STATE_CONNECTED=2,
	WIFI_STATE_CONNECTING=3,
	WIFI_STATE_DISCONNECT=4,
}wifi_state_t;

typedef struct
{
	wifi_state_t wifi_state;
	bool mqtt_ready;
	uint16_t ota_led_state;
}system_state_t;

void system_state_init(void);
bool system_state_set_wifi(wifi_state_t state);
wifi_state_t system_state_get_wifi(void);
bool system_state_set_mqtt_ready(bool ready);
bool system_state_get_mqtt_ready(void);
void system_state_set_ota_led(uint16_t state);
uint16_t system_state_get_ota_led(void);
void system_state_get(system_state_t *out);

#endif
