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

`User/main.c` 当前创建 7 个应用任务；FreeRTOS 还会自动创建 idle 任务。

| 任务 | 优先级 | 栈（words） | 说明 |
|---|---:|---:|---|
| `dht11_task` | 5 | 128 | 温湿度采集。µs 级位采样，必须最高优先级 |
| `AT_task` | 4 | 160 | ESP-AT 状态机，独占 `esp_usart`；优先等待 USART2 通知 |
| `key_task` | 4 | 96 | 按键轮询和调试触发 |
| `oled_task` | 3 | 96 | OLED 显示 |
| `st7789_task` | 3 | 128 | 彩屏显示（最长阻塞，与 OLED 同档） |
| `led_task` | 1 | 64 | LED 状态更新 |
| `moniter_task` | 0 | 96 | heartbeat 监控，全部任务正常才喂狗 |

`AT_task` 的 20 ms 周期现在只作为状态机定时器和故障恢复的兜底等待；USART2 收到完整
`OK` / `ERROR` / `>` / MQTT 下行或异步事件时会发送任务通知位：

- `AT_EVT_ACK`
- `AT_EVT_ERROR`
- `AT_EVT_PROMPT`
- `AT_EVT_MQTT`
- `AT_EVT_LINE`

`AT_task` 使用 `xTaskNotifyWait()` 取得事件位，不再依赖 `rx_flag`、`rx_err_flag`、
`rx_prompt_flag`。`rx_mqtt_flag` 仍保留，因为它表示 MQTT 单缓冲是否被占用，属于数据所有权标志。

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

- **Keil MDK**，Target `Target_AC6`，ArmClang（AC6）
- 烧录地址 `0x08000000`，长度 `0x10000`，Keil 直接 Download
- **源码编码为 GBK** —— 新增注释请**只写 ASCII 英文**，中文注释在 AC6 下会产生编码告警

## 文档

- `AI交接记忆.md` — **首要上下文**。工程基线、调度模型、已确认的实测数据、各阶段结论与边界。
- `docs/superpowers/specs/` — 各功能点的设计文档（含方案演进与当时为何这样选）。
- `docs/superpowers/plans/` — 实施计划。

## 注意

- 历史讨论不等于已实现；事实以当前源码和最新构建产物为准。
- `bsp/esp_at.c` 为 GBK 编码，改动时勿用会改变字节的编辑器（曾因此损坏过中文注释）。
