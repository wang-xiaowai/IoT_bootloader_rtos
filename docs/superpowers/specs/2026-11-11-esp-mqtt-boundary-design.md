# esp_mqtt 边界设计

日期：2026-11-11

## 目标

把 MQTT 协议、恢复状态机、上报和下发处理从 `bsp/esp_at.c` 中拆成一个完整模块，
同时避免把 AT 内部变量暴露成跨文件全局状态。

本轮只定义边界，不先创建实现文件。

## 当前问题

`esp_at.c` 同时承担：

- AT 行组装、ACK/ERROR/prompt、响应缓冲；
- WiFi 查询/重连；
- 启动命令序列；
- MQTT 命令序列；
- MQTT 恢复状态机；
- MQTT 上报构建；
- MQTT 下行解析和属性回执；
- 启动/周期/异常任务编排。

MQTT 恢复逻辑本身可以阅读，但它依赖命令表索引、AT 事件、响应缓冲和 WiFi 状态，
因此不能只把 `run_mqtt_recovery()` 搬到新文件。

## 推荐拆分

新增一个 MQTT 域模块：

```text
bsp/esp_mqtt.c
bsp/esp_mqtt.h
```

不要同时创建 `mqtt_parser`、`mqtt_command`、`mqtt_state` 等多个小文件。

### esp_at 保留

```text
AT 行组装
AT 命令事务
ACK/ERROR/prompt 消费
响应缓冲
WiFi 查询和重连
ESP 异步事件队列
启动流程编排
```

### esp_mqtt 负责

```text
MQTT 命令表
MQTT 查询/订阅/连接/重建
MQTT 恢复状态机
MQTT 重试计数和退避
MQTT 上报命令构建
MQTT 下行解析
MQTT 属性回执
MQTT ready 发布
```

### system_state / cloud / sensor 保持

```text
system_state  -> WiFi、MQTT ready、OTA_LED
cloud_data    -> 时间、天气快照
sensor_service-> DHT11 快照
```

## 必需的 AT 事务接口

`esp_mqtt.c` 不允许直接访问：

```text
g_at_events
g_at_response
g_wait_start
```

`esp_at.c` 应提供最小接口，至少覆盖：

```text
at_transaction_start(cmd, log_tag)
at_transaction_take_event()       -> ACK / ERROR / PROMPT
at_transaction_timed_out(timeout)
at_transaction_response()
```

接口可以暂时放在现有 `esp_at.h`，也可以单独抽一个很小的 transport 头文件；
但第一阶段不要为了接口再增加多个实现文件。

## MQTT 模块接口草案

```text
esp_mqtt_init()
esp_mqtt_boot_step()              /* 启动阶段推进一条 MQTT 命令 */
esp_mqtt_request_recovery()
esp_mqtt_poll()                   /* 非阻塞推进恢复/下行/回执 */
esp_mqtt_on_async_event(line)     /* 处理 MQTT 断开等异步事件 */
esp_mqtt_build_report()
esp_mqtt_on_downlink()
```

具体返回值和状态类型在实施计划中确定，但必须保持非阻塞。

## 启动流程迁移

当前 WiFi 和 MQTT 命令混在 `g_flow` 中。迁移时：

1. `g_flow` 保留 WiFi/通用启动命令；
2. MQTT 初始化命令移动到 `esp_mqtt.c` 内部命令表；
3. `esp_at.c` 启动编排在 WiFi 初始化完成后调用 `esp_mqtt_boot_step()`；
4. MQTT 启动完成后由 `esp_mqtt` 发布 `mqtt_ready`。

不直接把整个 `g_flow` 暴露给 MQTT 模块。

## 状态所有权

| 状态 | 归属 |
|---|---|
| `g_at_events` | `esp_at.c` |
| `g_at_response` | `esp_at.c` |
| `g_wait_start` | `esp_at.c` |
| WiFi 状态 | `system_state` |
| MQTT ready | `system_state` |
| MQTT recovery state | `esp_mqtt.c` |
| MQTT retry counters | `esp_mqtt.c` |
| MQTT downlink buffer | `esp_mqtt.c` |
| MQTT report buffer | `esp_mqtt.c` |

## 迁移顺序

### 第一步：AT 事务接口

- 把已有 `at_send_command`、`at_take_event`、`at_command_timed_out` 收敛成明确的
  transaction 接口；
- 保持当前启动、周期、WiFi、MQTT 行为不变；
- 先只构建验证。

### 第二步：搬 MQTT 命令和恢复状态

- 新建 `esp_mqtt.c/h`；
- 先搬 MQTT 命令表、恢复状态、重试计数；
- `esp_at.c` 只调用 MQTT 模块，不直接操作 MQTT 状态。

### 第三步：搬上报和下发

- `esp_at_build_mqtt_report`；
- `esp_at_parse_mqtt_set`；
- `esp_at_ack_mqtt_set`；
- MQTT 下行事件和属性回执。

### 第四步：回归

- 冷启动；
- WiFi 重连；
- MQTT 查询、订阅、重建；
- 周期上报；
- PC 下发和回执；
- 日志丢包计数；
- 看门狗和任务栈水位。

## 暂不拆分

- WiFi 控制暂留 `esp_at.c`；
- 启动编排暂留 `esp_at.c`；
- AT 事件队列暂留 `esp_at.c`；
- 不在第一阶段拆成多个 MQTT 小文件。

## 准入条件

只有满足以下条件才继续拆 MQTT：

- `esp_mqtt.c` 不需要直接访问 `g_at_events`；
- 不需要直接访问 `g_at_response`；
- 不需要直接访问 `g_wait_start`；
- MQTT 命令表不再依赖 `esp_at.c` 的启动索引；
- 模块接口不引入第二份 MQTT ready 状态。

否则暂停拆分，先把 AT 事务接口整理干净。


## 阶段 1 实施状态

已完成 AT 事务接口暴露：

```text
at_tx_start()
at_tx_take_event()
at_tx_timed_out()
at_tx_response()
```

这些接口位于 `bsp/esp_at.h`，实现仍在 `bsp/esp_at.c`。
下一阶段才创建 `bsp/esp_mqtt.c/h` 并迁移 MQTT 命令和恢复状态。


## 阶段 2 实施状态

已完成：

- 新增 `bsp/esp_mqtt.c/h`；
- 迁移 MQTT 命令表；
- 迁移 MQTT 启动配置阶段；
- 迁移 MQTT 恢复状态机和重试计数；
- `esp_at.c` 的启动流程在 WiFi/时间完成后调用 `esp_mqtt_boot_poll()`；
- `esp_at.c` 的异常处理调用 `esp_mqtt_poll()`；
- MQTT 模块只通过 `at_tx_*` 和 `system_state` 工作。

尚未迁移：

- MQTT 上报构建；
- MQTT 下行解析；
- MQTT 属性回执。

## 阶段 3 实施状态

已完成：

- 迁移周期上报构建、消息 ID 和上报命令缓冲到 `bsp/esp_mqtt.c`；
- 迁移 MQTT 下行缓冲、属性解析、OTA_LED 状态更新和属性回执；
- `esp_at.c` 只负责识别完整的 `+MQTTSUBRECV` 行并交给 `esp_mqtt_on_downlink()`；
- `esp_mqtt_poll()` 统一处理回执等待、恢复状态机和回执发送；
- MQTT 模块仍不直接访问 `g_at_events`、`g_at_response`、`g_wait_start`；
- 构建结果：0 Error、0 Warning，Program Size 为
  `Code=35610 RO-data=16722 RW-data=1340 ZI-data=12844`。

当前边界：

- 只缓存一笔待回执下行；上一笔回执未完成时，新下行会记录 `mqtt downlink busy` 并丢弃；
- 属性回执超时 1500 ms，失败后请求 MQTT 恢复；
- 第三阶段代码尚未做真机回归。
