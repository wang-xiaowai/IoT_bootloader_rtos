#ifndef ESP_WIFI_H_
#define ESP_WIFI_H_

#include <stdbool.h>

/* 解析 AT+CWSTATE? 的完整响应；成功后更新 WiFi 状态。 */
bool esp_wifi_parse_state(const char *response);

/* 消费一条 WiFi 异步事件；返回 true 表示该事件属于 WiFi 域。 */
bool esp_wifi_on_async_event(const char *line);

/* 判断一行文本是否为 WiFi 异步事件。 */
bool esp_wifi_is_async_line(const char *line);

/* 非阻塞推进 WiFi 主动重连；返回 true 表示本周期仍由 WiFi 处理占用。 */
bool esp_wifi_poll(void);

#endif
