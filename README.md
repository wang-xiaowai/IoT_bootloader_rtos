# STM32F103 环境监测工程（FreeRTOS 移植版）

从裸机协作式调度版本移植到 FreeRTOS 的**学习工程**。采集温湿度、驱动 ST7789 彩屏与 OLED、
经板载 ESP32-C3 连接 Wi-Fi，通过 OneNET MQTT 上报数据。

> **本工程不包含 OTA。** 移植时已移除 OTA 相关代码（`bsp/ota_request.c/h` 及全部调用点），
> 也改为独立烧录（`0x08000000`），不再跑在 bootloader 之下。
> 带 OTA 的裸机版本是另一个工程。

## ⚠️ 编译前必读

源码中的凭据（Wi-Fi SSID/密码、OneNET 产品与 token、心知天气 key）**已抽离到 `bsp/secrets.h`**，
该文件通过 `.gitignore` 排除，**不入库**。

首次编译前必须先创建它：

```bash
cp bsp/secrets.h.example bsp/secrets.h
```

然后打开填入你自己的值。**缺这个文件会编译失败**（报 `SECRET_XXX undeclared`）。

`bsp/secrets.h` 请勿提交 —— 提交前用 `git status` 确认它没出现在待提交列表里。

## 硬件

| 项 | 说明 |
|---|---|
| MCU | STM32F103C8，Cortex-M3，64 KB Flash / 20 KB RAM |
| 显示 | ST7789 彩屏（SPI）+ OLED（I2C） |
| 传感器 | DHT11 温湿度 |
| 联网 | 板载 ESP32-C3，运行 ESP-AT 固件 |

串口连接：

```text
STM32 PA2 / USART2_TX  ->  ESP RX      (AT 命令与事件)
STM32 PA3 / USART2_RX  <-  ESP TX
STM32 PA9 / USART1_TX  ->  CH340       (调试打印)
STM32 PA10/ USART1_RX  <-  CH340
```

**调试输出一律走 USART1（`usart_print`）**，不要往 USART2 写调试文本 ——
TX 与 RX 是两根独立的线，写进去不会自己收回来，反而可能污染 AT 状态机的
字节级 OK/ERROR 判定。

## 任务划分

`User/main.c` 当前创建 8 个应用任务；FreeRTOS 还会自动创建 idle 任务。

| 任务 | 优先级 | 栈（words） | 说明 |
|---|---:|---:|---|
| `dht11_task` | 5 | 128 | 温湿度采集。µs 级位采样，必须最高优先级 |
| `AT_task` | 4 | 160 | ESP-AT 状态机，独占 `esp_usart`；从 RX 环形缓冲组装并解析 |
| `key_task` | 4 | 96 | 按键轮询和调试触发 |
| `oled_task` | 3 | 96 | OLED 显示 |
| `st7789_task` | 3 | 128 | 彩屏显示（最长阻塞，与 OLED 同档） |
| `led_task` | 1 | 64 | LED 状态更新 |
| `logger_task` | 2 | 128 | 从有界日志队列取消息，独占 USART1 发送 |
| `moniter_task` | 0 | 96 | heartbeat 监控，全部任务正常才喂狗 |

`AT_task` 的 20 ms 周期现在只作为状态机定时器和故障恢复的兜底等待。串口接收链路为：

```text
USART2 RX ISR
  -> 512 B RX 环形缓冲
  -> 行结束 / 半满时通知 AT_task
  -> AT_task 组装完整行
  -> AT_task 内部生成 OK / ERROR / prompt / MQTT 事件
```

USART2 ISR 不再解析 `OK`、`ERROR`、`>` 或 MQTT 文本；`rxbuf`、`rx_len`、
`rx_line_start` 和 `rx_mqtt_flag` 已从硬件层删除。AT 组件内部使用约 1024 B 的响应缓冲
和 1024 B 的行缓冲；MQTT 下行单缓冲、上报缓冲和属性回执状态归属 `esp_mqtt.c`。

AT 同步命令通过 `at_tx_start()` 启动事务，外部模块只使用
`at_tx_take_event()`、`at_tx_timed_out()` 和 `at_tx_response()`，
不直接访问 AT 事件位、响应缓冲或等待起点。内部仍保持一次只允许一笔
同步 AT 事务；WiFi 重连和 MQTT 属性回执复用同一时间基准。
等待超时通过 `at_time_elapsed()` / `at_command_timed_out()` 统一判断；
WiFi 重连由 `esp_wifi_poll()` 推进，MQTT 回执和下行由 `esp_mqtt_poll()` 推进，
`esp_at.c` 只保留串行事务编排。
`AT_flow_task()` 也已拆成异步事件、PC 下发捕获、活动周期、MQTT 断开、
异常处理和周期调度几个内部阶段，任务入口只保留原顺序编排。
WiFi/MQTT 异步事件字符串分别归 `esp_wifi.c` / `esp_mqtt.c` 所有；
`esp_at.c` 只调用 `esp_wifi_is_async_line()`、`esp_mqtt_is_async_line()`
以及对应的消费接口，不包含协议前缀判断。MQTT 断开通知由 `AT_flow_task()`
内部的 `mqtt_disconnect_pending` 锁存，等启动流程和活动命令释放 AT 串口后再触发恢复。

AT/MQTT 调试日志通过异步日志队列输出，按归属分类：

- `[AT]`：STM32 主动发送的语义动作，例如 `check weather info`、
  `reconnect wifi`、`publish sensor report`；
- `[ESP ACK]`：ESP 对同步命令的响应，例如 `wifi state=...`、
  `mqtt state=...`、`mqtt connected`、`ok`、`error`；
- `[ESP RX]`：ESP 异步上报和 MQTT 下发解析结果，例如 `wifi got ip`、
  `mqtt disconnected`、`ota_led=...`。

不打印完整 AT 命令、WiFi SSID、MQTT 主题或凭据。
日志队列发生丢弃时，监控任务会输出 `[LOG] dropped=... total=...`。

USART2 发送也改为异步：

- `usart_send_string()` 把命令复制到 512 B TX 环形缓冲；
- TXE 中断逐字节写入 `USART2->DR`；
- TX 缓冲排空后等待 TC 中断，表示最后一个字节真正发送完成；
- TC 中断释放二值信号量，发送任务最多等待 200 ms；
- USART1 和 USART2 共用异步 TX 引擎，但各自有独立的 TX ring 和完成信号量；
- `usart_print()` 使用日志服务内部静态 staging buffer，再复制到 8 条消息、
  每条 72 B 的有界队列；队列满时丢弃并计数，不占用调用者的大块栈空间；
- 按键运行时诊断使用 `usart_print_wait()` 做有界背压：队列满时短暂让出 CPU，
  等 `logger_task` 排空后重试；普通业务日志仍使用非阻塞的 `usart_print()`；
- `logger_task` 等待 USART1 TX 完成信号量时进入 Blocked，monitor_task 可以继续运行。

串口实例和职责边界：

- `bsp/board.c` 定义 USART1/USART2 的引脚、IRQ 和实例，并负责两个串口初始化；
- `Hardware/usart.c` 只实现通用 USART 驱动；
- `app/log_service.c` 负责日志队列、丢弃计数和 logger_task；
- `bsp/esp_at.c` 负责 AT 行组装、AT 事务、启动编排和周期调度；通过 `board_uart_esp()` 获取串口句柄。
- `bsp/esp_wifi.c` 负责 WiFi 状态解析、异步事件和主动重连；AT 收发仍通过 `at_tx_*`。
- `bsp/esp_mqtt.c` 负责 MQTT 命令序列、启动配置、恢复状态、周期上报构建、下行解析和属性回执；AT 收发仍通过 `at_tx_*`。

系统状态统一由 `app/system_state.c` 管理：

- `esp_wifi.c` 更新 WiFi 状态，`esp_mqtt.c` 更新 MQTT ready 和 OTA_LED 状态；
- LED 和 ST7789 通过 `system_state_get_wifi()` / `system_state_get_ota_led()` 读取；
- MQTT ready 通过 `system_state_get_mqtt_ready()` 对外提供；
- ST7789 顶栏显示 `MQTT ON` / `MQTT OFF`，状态变化时立即刷新；
- `g_wifi_sate`、`g_matt_set_ota_led_state` 和 `g_mqtt_ready` 已删除；
- `system_state_get()` 可读取一致的多字段快照。

传感器数据统一由 `app/sensor_service.c` 管理：

- `dht11_task` 只调用 `sensor_publish()` 发布完整快照；
- OLED、ST7789 和 AT 模块都通过 `sensor_get_latest()` 读取同一份快照；
- AT 模块不再维护单独的 MQTT 温湿度全局变量，MQTT 报文直接读取传感器服务。

时间和天气数据统一由 `app/cloud_data_service.c` 管理：

- `esp_at.c` 把 `+CIPSNTPTIME` / `+HTTPCLIENT` 响应交给 `cloud_data_ingest_*()`；
- 纯文本/JSON 解析作为 `cloud_data_service.c` 的内部静态实现，不单独成模块；
- ST7789 显示任务通过 `cloud_data_get_time()` / `cloud_data_get_weather()` 读取；
- 时间和天气各使用长度 1 的队列，读取端 `peek`，保留最新值而不取走；
- `esp_time_t` / `esp_cloud_t` 和对应队列已从 `bsp/esp_at` 移到应用服务。

应用事件组由 `app/app_events.c` 管理：

- `APP_EVT_OLED_DIRTY` / `APP_EVT_TFT_DIRTY` 分别唤醒两个显示任务；
- `APP_EVT_KEY_USER_PRESS` 是单次事件位，连续按键会合并为一次；
- `key_t` 只保存引脚和消抖状态，`key_press()` 通过返回值报告一次按下；
- OLED 只消费应用事件，不直接访问按键对象；
- OTA 键当前作为运行时诊断触发器，具体动作位于 `app/debug_action.c`。

`oled_task` 和 `st7789_task` 使用事件组脏位唤醒：

- 传感器采样、按键事件设置 OLED 脏位；
- 传感器、时间、天气和 WiFi 状态变化设置 TFT 脏位；
- 两个显示任务各自使用独立 bit，避免一个任务清除另一个任务的唤醒条件；
- 保留 1 秒兜底超时，用于显示写入失败后的重试和 heartbeat 更新。

## RTOS 配置

`FreeRTOS/FreeRTOSConfig.h`：

| 项 | 值 |
|---|---|
| 内核版本 | FreeRTOS Kernel **V10.5.1**（源码随仓库提交，未登记为 submodule） |
| `configTICK_RATE_HZ` | 1000（1 tick = 1 ms） |
| `configUSE_PREEMPTION` | 1（抢占式） |
| `configMAX_PRIORITIES` | 6 |
| `configTOTAL_HEAP_SIZE` | 7 KB（heap_4） |
| `configMINIMAL_STACK_SIZE` | 128 words（512 B） |
| `configUSE_TIMERS` | 0（当前不使用软件定时器和事件组 FromISR） |

堆余量需用 `xPortGetFreeHeapSize()` / `xPortGetMinimumEverFreeHeapSize()` 在真机上确认。

## 构建

- **Keil MDK**，Target `Target_AC6`，ArmClang **V6.7**（AC6）
- 烧录地址 `0x08000000`，长度 `0x10000`，Keil 直接 Download
- **源码编码混合** —— 修改 `bsp/esp_at.c/.h` 时保持 GBK，其他源文件保持原编码；新增注释统一使用中文

## 文档

- `AI交接记忆.md` — **首要上下文**。工程基线、调度模型、已确认的实测数据、各阶段结论与边界。
- `docs/superpowers/specs/` — 各功能点的设计文档（含方案演进与当时为何这样选）。
- `docs/superpowers/plans/` — 实施计划。

## 注意

- 历史讨论不等于已实现；事实以当前源码和最新构建产物为准。
- `bsp/esp_at.c` 为 GBK 编码，改动时勿用会改变字节的编辑器（曾因此损坏过中文注释）。
