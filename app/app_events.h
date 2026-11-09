#ifndef APP_EVENTS_H_
#define APP_EVENTS_H_

#include <stdbool.h>
#include "FreeRTOS.h"
#include "event_groups.h"

/*
 * 两个显示脏位故意分开。一个事件组可以唤醒多个等待者，但 xClearOnExit
 * 是按等待者分别清理的；给每个显示任务单独的位，避免一个显示任务
 * 清掉另一个显示任务的唤醒条件。
 *
 * KEY_USER_PRESS 是单次事件位：OLED 只需要在下一帧显示一次 Up。
 * 连续按键会合并成同一个置位，正好符合“最多处理一次”的语义。
 */
#define APP_EVT_OLED_DIRTY      ((EventBits_t)0x00000001UL)
#define APP_EVT_TFT_DIRTY       ((EventBits_t)0x00000002UL)
#define APP_EVT_KEY_USER_PRESS  ((EventBits_t)0x00000004UL)

void app_events_init(void);
void app_events_set(EventBits_t bits);
EventBits_t app_events_wait(EventBits_t bits,BaseType_t clear_on_exit,
                            TickType_t timeout);
bool app_events_take(EventBits_t bits);

#endif
