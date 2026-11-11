#ifndef ESP_MQTT_H_
#define ESP_MQTT_H_

#include <stdbool.h>
#include <stdint.h>

/* 启动流程中进入 MQTT 配置阶段。 */
void esp_mqtt_boot_start(void);

/* 非阻塞推进 MQTT 启动；返回 true 表示 MQTT 初始化完成。 */
bool esp_mqtt_boot_poll(void);

/* 请求 MQTT 恢复；多次请求会合并。 */
void esp_mqtt_request_recovery(void);

/* 非阻塞推进 MQTT 恢复、下行回执和等待；返回 true 表示本周期仍有 MQTT 事务。 */
bool esp_mqtt_poll(void);

/* 把最新传感器快照构建成周期上报命令；无有效数据时返回 NULL。 */
const char *esp_mqtt_build_report(void);

/* 接收一条完整的 MQTT 下行 AT 行，解析属性并准备回执。 */
void esp_mqtt_on_downlink(const char *line, uint16_t len);

#endif
