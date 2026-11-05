#ifndef APP_EVENTS_H_
#define APP_EVENTS_H_

#include "FreeRTOS.h"
#include "event_groups.h"

/*
 * UI dirty bits are intentionally separate. A single event group can wake
 * multiple waiters, but clear-on-exit is per waiter; giving each display its
 * own bit avoids one display consuming the other display's notification.
 */
#define APP_EVT_OLED_DIRTY   ((EventBits_t)0x00000001UL)
#define APP_EVT_TFT_DIRTY    ((EventBits_t)0x00000002UL)

void app_events_init(void);
void app_events_set(EventBits_t bits);
EventBits_t app_events_wait(EventBits_t bits,BaseType_t clear_on_exit,
                            TickType_t timeout);

#endif
