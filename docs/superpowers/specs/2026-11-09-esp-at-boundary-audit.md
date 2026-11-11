# esp_at.c 职责边界审计

日期：2026-11-09

## 目的

在继续拆分 `esp_at.c` 之前，先记录它当前的职责、共享状态和依赖关系。
本文档不改变代码，只定义后续重构的边界和顺序。

## 当前 app 层模块

| 模块 | 职责 |
|---|---|
| `app_events` | 应用事件组和脏位/单次事件 |
| `log_service` | 日志队列和 USART1 发送任务 |
| `sensor_service` | 最新 DHT11 快照 |
| `system_state` | WiFi、MQTT ready、OTA_LED 系统状态 |
| `cloud_data_service` | 时间/天气快照、内部解析和 ingest 接口 |
| `debug_action` | 运行时诊断动作 |
| `mloop` | 任务业务体和调度周期表 |

`cloud_data_parser` 已合并回 `cloud_data_service`。原因是它只有一个消费者、
没有独立状态，单独成模块只会增加文件数量，没有增加边界价值。

## 依赖方向

```text
User/main.c
  -> 初始化各服务
  -> 创建 FreeRTOS 任务

app/mloop.c
  -> app_events
  -> sensor_service
  -> system_state
  -> cloud_data_service

bsp/esp_at.c
  -> system_state
  -> cloud_data_service
  -> app_events
  -> log_service
```

`esp_at.c` 是 BSP/协议模块，但当前会直接更新部分应用服务。这是现有工程的
过渡状态；在传输层接口稳定前，不要继续扩大这种反向依赖。

## esp_at.c 内部职责

### 1. AT 命令表与启动流程

- `g_flow`
- `run_boot_flow`
- 启动阶段 `g_step`
- 命令发送与超时等待

### 2. AT 接收与事件解析

- `g_at_events`
- `g_at_response`
- `g_at_line`
- `esp_at_response_append`
- `esp_at_parse_at_ack`
- `esp_at_is_async_line`

### 3. WiFi 控制

- WiFi 状态解析
- WiFi 重连
- `g_wifi_evt_at`

### 4. MQTT 下行与回执

- `g_mqtt_event_buf`
- `g_mqtt_event_ready`
- `run_pc_push_mqtt`
- MQTT 属性回执等待

### 5. MQTT 恢复状态机

- `g_mqtt_recovery_state`
- `g_mqtt_query_failures`
- `g_mqtt_auto_reconnect_waited`
- `g_mqtt_retry_at`
- `g_mqtt_rebuild_retry_ms`
- `run_mqtt_recovery`

### 6. 周期命令与任务编排

- `g_periodic_check_flow`
- `active_idx`
- `AT_flow_task`

## 当前强耦合点

MQTT 恢复不能直接搬出去，因为它同时依赖：

- AT 响应缓冲 `g_at_response`；
- ACK/ERROR/prompt 事件 `g_at_events`；
- 当前命令归属 `active_idx`；
- 启动/重建步骤 `g_step`；
- 串口发送 `g_esp_uart`；
- 命令表和超时状态 `g_wait_start`。

在没有稳定的 AT 传输接口前，拆 MQTT 模块会把这些内部状态变成跨模块全局变量，
复杂度不会下降。

## 后续拆分顺序

1. 先在 `esp_at.c` 内部整理静态函数边界，不新增文件。
2. 定义最小的 AT 传输接口：
   - 发送命令；
   - 清 ACK/响应；
   - 等待 ACK/ERROR；
   - 返回当前响应；
   - 处理异步事件。
3. 接口稳定后，再评估把 MQTT 恢复状态机移到独立模块。
4. 每个新模块必须满足至少一条：
   - 拥有独立状态；
   - 有多个消费者；
   - 隔离明确的外部协议；
   - 显著减少跨模块依赖或便于测试。

## 当前结论

- 暂停继续增加 app 小模块；
- `cloud_data_service` 保持“解析 + 快照 + ingest”一体；
- 下一轮优先做 `esp_at.c` 内部职责整理；
- 在 AT 传输接口稳定前，不拆 MQTT 恢复状态机。

## WiFi 阶段实施状态

已完成：

- 新增 `bsp/esp_wifi.c/h`；
- 迁移 `AT+CWSTATE?` 状态解析到 `esp_wifi_parse_state()`；
- 迁移 WiFi 异步事件处理到 `esp_wifi_on_async_event()`；
- 迁移 WiFi 主动重连状态机到 `esp_wifi_poll()`；
- `esp_at.c` 只负责识别 WiFi 异步行并交给 `esp_wifi`，异常处理顺序仍为
  WiFi 重连优先于 MQTT 恢复；
- `esp_wifi` 不直接访问 `g_at_events`、`g_at_response`、`g_wait_start`；
- 构建结果：0 Error、0 Warning，Program Size 为
  `Code=35932 RO-data=16740 RW-data=1340 ZI-data=12844`。

当前边界：

- WiFi 启动命令仍在 `esp_at.c` 的启动表内；
- WiFi 主动重连命令由 `esp_wifi.c` 持有，参数与启动表保持一致；
- 代码尚未做真机回归。
