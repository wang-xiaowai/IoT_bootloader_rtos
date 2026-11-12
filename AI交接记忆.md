# bootloader_rtos AI 交接记忆（FreeRTOS 移植版）

> 更新时间：2026-11-05（章节按时间顺序追加，越靠后越新；最新状态见文末）
> 本文件是后续 AI 接手项目时的首要上下文。事实以当前源码、当前 Keil Target 和最新构建产物为准；历史讨论不等于已经实现。
> 阅读时注意：前文结论可能已被后文推翻，凡两处冲突一律以后文为准。每个阶段只记录"当时的边界"，不等于当前边界。

> **⚠️ 工程归属（2026-09-16 补）**
> 本目录 `D:\jieli_project\bootloader_rtos` 是从裸机版 `D:\jieli_project\bootloader_ac6_test`
> 复制并移植到 FreeRTOS 的**学习工程**。本文件绝大部分内容继承自裸机版，
> **以下部分在 RTOS 版中已不适用，读到时要主动跳过**：
> - **OTA**（第 13 节及后续）：移植时已整体移除（`bsp/ota_request.c/h` 及全部调用点）
> - **协作式调度**：`System/scheduler.c` 与 `g_sys_tick` 已弃用，改用 FreeRTOS 任务与
>   `xTaskGetTickCount()`；凡讲"任务表顺序""调度器不补跑错过的周期"的段落都不适用
> - **第 2 节第 44、46 条的构建数据与栈占用**：属于裸机版工程，RTOS 版需重新测量
> - **PB12 的 AT 测量标记**：原来由 `scheduler_run()` 在任务返回后复位，该机制已不存在
>
> RTOS 版自身的状态请看文末追加的章节，以及 `README.md` 的"任务划分""RTOS 配置"两节。

## 1. 用户要求与工作方式

- 当前默认开发目录：`D:\jieli_project\bootloader_rtos`（FreeRTOS 移植版，即本文件所在目录）。
- 裸机原版在 `D:\jieli_project\bootloader_ac6_test`，仅作对照，不再默认修改。
- 不再默认修改旧目录 `D:\jieli_project\bootloader`；需要对照旧工程时只能读取，除非用户明确要求修改。
- 修改代码前先读取当前文件和相关源码，不能按旧会话记忆猜测。
- 方案或代码要带必要的中文注释，注释重点解释“为什么这样做”，避免逐行翻译代码。
- 嵌入式问题优先拿示波器/逻辑分析仪数据、日志、当前 map 和反汇编说话。
- 诊断静态链接、符号、段、大小、地址归属时使用 `debug-map-first`；程序卡死/HardFault 时使用 `crash-scene-analysis`；阶段学习总结使用 `learning-summary`。
- 学习总结必须保留方案演进过程：写清初始需求和方案、当时为何合理、后来暴露的具体缺陷、新方案改变了什么、对应解决了什么以及当前边界。不要把历史改写成“一开始就用了最终高级方案”。
- 源码含 Wi-Fi、MQTT、天气 API 等敏感配置。任何交接、日志整理和回复都不得复制或回显这些值。
- RTOS 版已把这些凭据抽到 `bsp/secrets.h`：该文件由 `.gitignore` 排除、不入库，模板见 `bsp/secrets.h.example`。
  首次编译前需 `cp bsp/secrets.h.example bsp/secrets.h` 并填入本机值；**提交前必须用 `git status` 确认它没进暂存区**。

## 2. 当前工程与工具链基线

- Git 仓库：是。远程 `git@github.com:wang-xiaowai/IoT_bootloader_rtos.git`（Private）。
- 当前分支：`main`。首个提交 `90bb86d`（初始导入；`FreeRTOS-Kernel/` 源码随仓库提交，未登记为 submodule）。
- 远程连通方式：**SSH over 22 端口**。本机校园网封 `github.com:443`，导致 `gh auth login` 走到最后一步也无法完成（授权页在浏览器显示成功，但 gh 要 POST 的回调域名不通，凭据写不进去）。
- 【提交习惯】完成一个功能/修掉一个 bug 就提交一次，message 写清做了什么。提交前先 `git status` 确认 `bsp/secrets.h` 未被暂存。
- 工作区已有多项用户修改和未跟踪设计文档；这些不是可随意清理的临时文件。不要执行 `git reset --hard`、`git checkout --` 或覆盖无关修改。
- Keil 工程：`project.uvprojx`。
- 当前主要 Target：`Target_AC6`。
- 编译器：ArmClang V6.7（AC6，以当前工程和 build log 为准）。
- 优化等级：O1；工程 XML 中 `Optim=2`。
- `core_cm3.c` 已从工程文件列表移除，`core_cm3.h`、启动汇编和系统文件仍保留。
- 最新已核实构建：0 error、0 warning。
- 最新 build log：`Objects/project.build_log.htm`。
- 最新 map：`Listings/project.map`。
- 最近一次明确核实的完整构建：Code=23804，RO-data=16468，RW-data=292，ZI-data=2740，0 error、0 warning；构建时间为 2026-09-08 19:39:42。
- 2026-09-06 19:03 的最新 build log 虽然末尾显示 0 error、0 warning，但中间出现 `CreateProcess failed`，不能把该次产物当作可靠的新基线；下次改代码后必须完整重建并重新核对。
- 当前链接报告的最大栈使用为 776 bytes，加上不可追踪的函数指针路径仍需保留余量；启动文件配置栈为 1024 bytes。

开始新任务前至少执行：

```text
1. git status --short
2. 确认当前 Target 是 Target_AC6
3. 修改后重新 Build
4. 检查 build log 的编译器、0 error/0 warning 和 Program Size
5. 涉及符号/地址/大小时确认 map 时间戳属于这次构建
```

## 3. 系统结构与调度模型

本项目是裸机协作式调度，不是抢占式 RTOS。调度器按任务表顺序检查：

```c
if ((g_sys_tick - last_tick) >= interval) {
    last_tick = g_sys_tick;
    task();
}
```

当前任务周期：

| 任务 | 周期 |
|---|---:|
| `led_task` | 100 ms |
| `dht11_task` | 1 ms（只推进状态机；内部每 3000 ms 启动一次采样） |
| `oled_task` | 1000 ms |
| `key_task` | 10 ms |
| `st7789_task` | 500 ms |
| `AT_flow_task` | 20 ms |

核心结论：任务“到期”只代表获得运行资格，不保证那个时刻立即执行。任一任务内部忙等、轮询或批量刷屏，都会推迟后续所有任务。因此逻辑分析仪看到的 key 周期抖动，首先应与前序任务执行时间对齐，而不是先怀疑 SysTick 不准。

测量标记：

- PA6：`key_task` 时序标记（逻辑分析仪通道 0）。
- PB12：当前临时作为 `AT_flow_task` 时序标记（进入拉高，由调度器在该任务返回后拉低；逻辑分析仪第二条波形/D1）。
- PA2：ESP USART TX（通道 3）。

## 4. 已确认的阻塞时间与因果关系

- ST7789 修改前，一次时间信息完整刷新约 90 ms，使 10 ms 的 `key_task` 周期拉长到约 90～96 ms。
- ST7789 改成时钟变化字符局部刷新后，一次刷新约 9.55 ms，key 最大间隔降到约 10.5 ms。
- 继续优化 `st7789_spi_write()` 后，同类刷新约 3.3 ms。
- DHT11 原实现一次读取实测阻塞约 22.9 ms，导致 key 周期拉长到约 30.9 ms；现已把 19 ms 起始低电平拆到跨调度周期状态机中，只保留约 4 ms 的同步数据位采样。
- OLED 原实现每次任务约 125.79 ms；加入最终显示值缓存和同页连续批量 I2C 写入后，用户实测：无数据变化约 1.75 us、有数据变化约 5.68 ms、有按键事件约 4.2 ms。
- DHT11 状态机和 OLED 批量写入完成后，短时间观察曾看到 `key_task` 固定 10 ms；随后一分钟正常运行采样仍发现约 20～32 ms 的偶发间隔。
- 一分钟波形已证明偶发延迟至少有两个来源：部分长间隔与 `AT_flow_task` 宽脉冲重合，部分长间隔发生时 AT 脉冲仍很窄。不能把所有 key 延迟都归因于 AT，也不能因为 DHT11 的 19 ms 已拆分就宣称调度长尾已完全解决。
- 已截图确认的非 AT 长间隔约为 23、26、27、29、32 ms。下一次定位应分别给 `oled_task`、`st7789_task` 和 DHT11 同步读取阶段加独立标记；其中 ST7789 数据区域同步重绘是首要嫌疑，但尚未由独立通道证实。

这些是用户硬件实测值。后续每次优化都应继续用 PA6/PB12/PA2 对齐验证，不能只看代码推断。

## 5. ST7789 已完成的优化

### 5.1 显示层局部刷新

`st7789_task()` 已保存上一次显示状态，只在数据变化时刷新对应区域。时钟 `HH:MM` 使用字符缓存，只重画变化的字符。

关键原理：放大字符绘制函数同时发送前景色和背景色，新字符本身可以覆盖旧字符，所以不需要先清空整个 160×64 时钟区域。

设计文档：`docs/superpowers/specs/2026-09-02-st7789-clock-partial-refresh-design.md`。

### 5.2 SPI 热路径优化

当前 `st7789_spi_write()`：

- 热路径直接读取 `SPI1->SR` 和写 `SPI1->DR`。
- TXE 已就绪时不调用等待函数。
- 只有 TXE 未就绪的罕见慢路径才调用带 DWT 超时保护的等待。
- 批量传输期间保持 CS 有效，在完整窗口数据发完后才等待 BSY 清零并拉高 CS。

因此从约 9.55 ms 降到约 3.3 ms 的主要收益，不是“降低 SPI 预分频”，而是消除了每字节重复调用 `DWT_Tick_Get()`、`SPI_I2S_GetFlagStatus()`、参数断言和函数调用的开销，并减少 CS/BSY 操作。

不要盲目继续降低 SPI 预分频。提高 SPI 时钟前先核对 ST7789 允许频率、STM32 APB2/SPI1 实际时钟、线长与波形质量，并做长时间花屏/丢像素测试。

## 6. DHT11 与 OLED 当前状态

### DHT11

- 已实现 `dht11_init()` / `dht11_process()` 状态机。
- 19 ms 起始低电平由 `DHT11_PHASE_START_LOW` 跨调度周期等待，期间 CPU 可继续运行其他任务。
- `dht11_task` 每 1 ms 调用只推进状态；2026-09-08 已把传感器完整采样启动间隔从 1000 ms 改为 3000 ms，以满足 DHT11 手册大于 2 秒的采样周期要求。
- 起始低电平结束后的 30 us 释放窗口和 40 bit 采样仍在一次调用内同步完成，约占用 4 ms；这是当前有意保留的边界。
- 首次调用立即启动采样，避免 OLED 第一次刷新前只有默认无效数据。
- 用户真机已确认：拆分后不再出现原先由连续 22.9 ms DHT11读取直接造成的 key 延迟；但系统仍有其他长尾来源。
- `bsp/dht11.c` 中部分注释仍写“1s采样间隔”，已经与 `DHT11_SAMPLE_INTERVAL_MS=3000U` 不一致；后续只修正文案即可，不要误改状态机行为。

### OLED

- 已实现 `oled_show_string_batch()`：同一页的连续字符在一次 I2C 数据事务内发送，上下半页各一笔，失败路径会发送 STOP。
- `oled_task()` 缓存最终显示的温湿度整数、固定标题、错误区和按键状态，只在实际显示内容变化时写入。
- 温湿度使用固定三字符宽度，避免数值变短后旧字符残留；只有 I2C 写成功才更新缓存，失败会在后续周期重试。
- 用户真机实测：无变化约 1.75 us，温湿度数据变化约 5.68 ms，按键显示事件约 4.2 ms；显示功能检查正常。
- 设计文档：`docs/superpowers/specs/2026-09-06-oled-batch-text-write-design.md`。

## 7. AT、MQTT 与串口状态机

### 已确认原则

- `AT+CWSTATE?` 只查询 Wi-Fi 状态，不会因为“查询命令”本身主动重连；重连来自 ESP 的自动连接配置/后台行为。
- `AT+MQTTCONN?` 也只查询 MQTT 状态，不会主动重连。
- 启动命令中的 `AT+MQTTCONN=...,1` 已开启 ESP MQTT 自动重连。
- 发出一条需要 ACK 的 AT 命令后必须立即 `return`，保证“发送—等待 ACK”是一对原子动作，避免同一次调度又发送第二条命令污染 ACK 归属。
- `+MQTTSUBRECV` 是异步事件；它与普通 AT ACK 共用 USART2 物理接收通道，但不再共用同一份业务消息存储。

### 已实现的 Wi-Fi 主动重连

- Wi-Fi 状态由全局 `g_wifi_sate` 保存；周期查询仍负责更新状态，查询命令本身不承担重连。
- 检测到既非 CONNECTED 也非 CONNECTING 后，MCU 主动发送 Wi-Fi 重连命令，并用 `g_wifi_reconnect_waiting` 独占当前 ACK。
- AT 任务每 20 ms 检查结果；3 s 是无响应时的超时上限，不是固定等待。收到 OK 或 ERROR 都会立即结束本次等待。
- 收到 ERROR 或超时后没有退避；下一轮调度继续尝试，符合用户当前“固定 3 秒超时、不要退避”的要求。
- Wi-Fi 重连等待使用普通 OK/ERROR，不需要另造 `AT_ACK_WIFI_STATE` 类型；Wi-Fi 查询结果与重连命令 ACK 是两种不同语义。

### PC/MQTT 下发：从单 `rxbuf` 演进到双缓冲

初始实现只有 `rxbuf`：它既保存当前同步 ACK，也保存异步 `+MQTTSUBRECV`。这在早期只有“发送 AT 命令—等待回复”的串行需求时是合理的；加入 PC 异步下发后暴露了两个边界：

1. ISR 完成一帧后会复位 `rx_len`，下一条消息从 `rxbuf[0]` 开始写。若上一条完整 MQTT 消息尚未解析，其内容可能被后续串口数据改写。
2. MQTT 解析依赖同一可变 `rxbuf` 时，只能跟普通 ACK 流程一起等串口事务结束，无法提前独立消费，导致本地动作也继承当前 AT 命令的等待时间。

当前针对性方案不是环形队列，而是两个逻辑邮箱：

- `rxbuf[1024]` 继续作为 USART2 的逐字节接收工作区和普通同步 ACK 内容区。
- ISR 识别完整 `+MQTTSUBRECV...\r\n` 后，将该帧连同字符串结束符复制到 `mqtt_event_buf[256]`，再置 `rx_mqtt_flag`。
- 无论 MQTT 邮箱忙或长度不合适，完整帧结束后都复位 `rx_len`，避免丢弃的帧污染下一条普通 ACK。
- `mqtt_event_buf` 是单槽邮箱：`rx_mqtt_flag=0` 表示 ISR 可以写，`rx_mqtt_flag=1` 表示主循环拥有并消费该快照。
- `run_pc_push_mqtt()` 在解析期间保持 `rx_mqtt_flag=1`，解析成功或失败后才清零，避免 ISR 在解析过程中覆盖邮箱；成功路径必须在 `return true` 前清零。
- `AT_flow_task()` 使用 `!parse_mqtt_set_state_flag && run_pc_push_mqtt()`。短路判断先检查是否已有待回复请求，避免第二条消息覆盖第一条请求的 `id_str`。
- MQTT 解析位于 `active_idx` 判断之前，因此本地设备状态可以先更新；真正占用 USART2 的属性 `set_reply` 由 `parse_mqtt_set_state_flag` 锁存，等当前 AT 命令释放串口后发送。
- `g_mqtt_reply_waiting` 单独等待属性回执命令的 OK/ERROR；回执 ERROR 或 1.5 s 超时会请求 MQTT 恢复。

这次改变的核心不是增加一条串口，而是给异步消息一个不会被下一条同步响应改写的稳定快照，并把“本地解析执行”和“占用串口发送回执”拆开。

当前有意保留的边界：

- 单槽邮箱只保存一条待消费 MQTT 消息。用户的正常下发频率和固定帧长足以满足当前需求，暂不增加丢包计数，也不升级环形缓冲/消息队列。
- `OTA_LED` 目前仍由 `atoi()` 解析，尚未严格限制为 0/1；用户明确暂缓，因为当前业务还用不上。
- `memcpy` 每个完整 MQTT 帧只执行一次且最多复制 256 bytes，当前没有证据支持它是随机慢响应的原因。响应时间要区分本地状态更新、MCU 发出 `set_reply`、ESP/MQTT 网络完成三个阶段。

### 已实现的 MQTT 分级恢复

当前 `bsp/esp_at.c` 已实现 MCU 侧恢复状态机：

1. MQTT 上报或下行回执失败后，将 MQTT 标为未就绪并暂停新上报。
2. 发送 `AT+MQTTCONN?` 查询 LinkID 0 状态。
3. 状态 6：连接与订阅存在，恢复完成。
4. 状态 4/5：连接存在但订阅不完整，只补订阅。
5. 状态 3：先给 ESP 10 s 自动重连窗口，再查询一次。
6. 状态 0～2，或等待后仍是 3：执行完整重建。
7. 查询失败 5 s 后重试一次；连续失败进入完整重建。
8. 完整重建复用启动表，按清理会话、用户配置、长密码、连接、订阅推进；失败按 5/10/30 s 退避，之后保持 30 s。

恢复等待窗口不独占串口；Wi-Fi、时间和天气周期任务仍可运行。MQTT 未恢复时只跳过 MQTT 上报，上报成功后才更新其 `last_run`，恢复后可尽快补报最新传感器数据。

设计文档：`docs/superpowers/specs/2026-09-03-mqtt-reconnect-state-machine-design.md`。

当前验证状态：代码已落地且 AC6 编译通过；断 Broker、断热点、自动恢复、补订阅及退避路径仍需要按设计文档做系统性硬件测试，不能写成已完全验证。

### 串口仍有的限制

- USART 发送仍采用轮询 TXE/TC 的同步方式，带 DWT 超时；长命令仍会短时占用 CPU。
- USART2 RX ISR 负责识别 OK、ERROR、提示符和 MQTT 下行，并做长度保护；MQTT 有独立快照，但普通 ACK 仍共用 `rxbuf` 与一组标志，不是完整消息队列。
- PC 下发的本地动作已经可以提前解析，但属性回执仍必须等待当前 `active_idx` 或恢复命令释放串口；这是单套普通 ACK 归属模型下的必要串行化。
- 若以后仍出现难复现的 ACK 错配，应优先保存完整串口原始时序，再考虑环形缓冲/消息队列，不要只增加更多全局标志。

### 天气查询：2026-09-06 已捕获现场

周期表下标 3 是 HTTPS 天气查询。用户捕获到以下两类现场，必须分开判断：

1. `[periodic]idx=3 err elapsed=... ms`
   - 已见约 2851、4691、8835 ms。
   - 这些时间都小于天气命令 15 s 超时，且走的是 `rx_err_flag` 分支，表示 USART2 收到了以 `ERROR\r\n` 结束的 ESP 响应。
   - 这不是 `esp_at_parse_cloud()` 中 `sscanf(p,"%u,",&response_size)` 失败的直接表现。当前长度解析失败既没有专门日志，也不会主动置 `rx_err_flag`；若只有解析失败，流程更可能继续等到 timeout。
   - 当前只能确定是 ESP/HTTP 执行层返回 ERROR，尚不能区分连接、DNS/TLS、HTTP状态或服务端问题。
   - 下一步应先尝试启用 ESP-AT `AT+SYSLOG=1`，并从错误响应中提取 `ERR CODE`。官方 ESP-AT 文档说明 HTTP 错误码可区分连接失败以及 4xx/5xx 状态。不要只继续打印通用 `idx=3 err`。
   - 当前天气失败后会把 `last_run` 更新为当前时间，因此下一次正常查询要等完整 5 分钟。后续可设计天气专用的短间隔有限重试并保留旧有效数据，但尚未实现。

2. `[w_err]CITY_UNKNOWN` 后紧接 `ok`
   - 这不是天气查询失败。解析器已经找到 JSON 中的 `"name":"..."`，只是该字符串没有与 `Maoming` 或 `Guangzhou` 完全匹配；后续天气代码和温度解析成功，所以整次命令最终打印 `ok`。
   - 查询参数使用自动识别请求 IP。公网 IP 不变也不保证 `name` 必然是 `Guangzhou`：地点结果可能返回广州下属区县等更细粒度名称。心知天气官方示例的地点 `name` 可以是区级名称，`path` 才保存完整行政层级。
   - 下一步先以有界方式记录实际 `name`、长度，最好同时解析 `path` 或地点 ID。若设备固定在广州，优先改用固定 V3 城市 ID；若保留自动 IP 定位，应按 `path`/ID归类，不能只严格比较最细一级 `name`。
   - 当前日志前缀 `[w_err]CITY_UNKNOWN` 容易误导，后续应改成普通诊断信息；在看到实际返回字符串前，不得猜定具体城市或直接放宽比较。

## 8. Keil Community、AC6 与 `core_cm3.c`

- 原 ARMCC5/Lite 构建曾遇到 32 KiB 链接限制，MQTT 状态机加入后通过压缩日志等方式曾临时把镜像压回限制内。
- 已激活 Keil MDK Community（非商用），许可证长期有效但缓存需要联网周期续期。
- 为摆脱 ARMCC5/Lite 限制，当前测试副本迁移到 ArmClang 6.23。
- 旧 CMSIS 1.30 的 `core_cm3.c` 含 ARMCC5 风格的编译器相关 intrinsic/裸函数实现，与 AC6 不兼容；从工程移除后可编译。
- `core_cm3.c` 不是启动文件，也不负责 Reset_Handler 或 DWT 初始化。当前代码没有链接依赖其中的外部实现，所以移除后能通过；以后若新代码引用这些旧外部符号，可能出现 undefined symbol。长期稳妥方案是升级匹配 AC6 的 CMSIS，而不是永久假设该文件永远无用。

## 9. O1 下 DWT 延时卡死的根因与修复

现象：AC6 O1 下程序卡在 `DWT_Delay_ms()` 的 while；改 O0 后可运行，调试时源代码单步看起来甚至没有执行 `start = DWT_Tick_Get()`。

根因：DWT/DEMCR 地址原先通过普通指针宏访问，没有 `volatile`。优化器可以缓存、合并或外提对 `DWT_CYCCNT` 的读取，循环里不再保证每次从硬件寄存器重读，条件可能永远不变。O0 只是偶然掩盖这个错误。优化后的内联、指令重排和调试行号映射也会让源码单步与真实指令不一一对应。

当前 `System/Delay.c` 已修复为：

```c
#define DEM_CR      *(volatile uint32_t *)0xE000EDFC
#define DWT_CYCCNT  *(volatile uint32_t *)0xE0001004
#define DWT_CR      *(volatile uint32_t *)0xE0001000
```

当前工程已回到 O1 并成功构建。仍应在每次 DWT/时钟初始化改动后做真机运行验证，确认 CYCCNT 递增，而不是只以“编译通过”为结论。

## 10. 当前优先级与建议验证顺序

1. 天气 ERROR：先启用/验证 `AT+SYSLOG=1` 并保存 `ERR CODE`，区分连接失败和HTTP状态错误；不要先改 JSON 长度解析。
2. 天气城市：打印实际 `name` 与长度；固定设备优先使用城市 V3 ID，动态定位则解析 `path`/ID后再扩展城市归类。
3. PC 下发：分别在串口空闲、天气/时间查询等待期间和网络恢复后下发，核对本地动作、请求 ID、`set_reply` 与 ESP OK/ERROR 是否一一对应，确认无重复执行和错 ID。
4. Wi-Fi：断热点后验证主动重连、OK 提前结束等待、ERROR 后继续重试以及无响应 3 s 超时；保留完整时间戳日志。
5. MQTT 恢复：按断 Broker、状态 4/5、持续状态 3、补订阅和完整重建逐项做真机测试。现有恢复状态机仍含 5/10/30 s 退避；“Wi-Fi 不退避”不能误写成“所有 MQTT 恢复都不退避”。
6. 调度长尾：用独立通道标记 OLED、ST7789 和 DHT11 同步采样，定位已经证实的非 AT 23～32 ms 延迟；不要只观察 AT 一个通道。
7. USART TX：已实测部分 key 长间隔与 AT 宽脉冲重合。阻塞式长命令是明确来源之一；后续可设计 TX 中断/DMA异步发送，但它不能解释全部非 AT 延迟。
8. CMSIS：有时间时升级到与 AC6 匹配的版本，消除移除旧 `core_cm3.c` 的技术债。

## 11. 已知待复核代码点

- `st7789_task()` 中 `last_time_valid` 在时钟块后被更新，后面的日期块又拿 `time_valid != last_time_valid` 判断有效性变化；该条件此时可能已被前一块抵消。日期数值改变仍能触发刷新，但“仅有效性改变”路径应在后续修改显示代码时一并复核。
- 所有 DWT 超时计算都依赖 `SystemCoreClock` 正确；改变系统时钟后要更新并验证该变量。
- 调度器在执行前写 `last_tick=g_sys_tick`，不会补跑错过的周期；这是当前语义。若以后要求严格相位或统计丢期，需要单独设计，不能只改任务周期。
- `run_active_periodic()` 当前成功仅打印 `ok`；ERROR 已补充下标和 elapsed，但仍没有保存 ESP HTTP `ERR CODE`，timeout 也仍缺少命令语义。用户希望日志保留“哪条消息、错误信息、ACK 信息”；后续排查网络波动应继续补可观测信息，而不是只打印数字。
- `esp_at_parse_cloud()` 的 `response_size` 失败分支仍没有专门日志；只有实际看到对应日志后才能归因到长度字段。
- `CITY_UNKNOWN` 当前只是本地枚举未匹配，不应计作请求失败；必须先记录实际返回地点后再决定使用固定 V3 ID、解析 `path` 或扩展枚举。
- 当前 PB12 的 AT 测量标记由 `AT_flow_task()` 入口置位、`scheduler_run()` 在任务索引 5 返回后复位，只适用于当前任务表顺序。以后调整任务顺序或移除测量代码时必须同步处理，不能把这段调试耦合长期留在通用调度器里。
- PC 下发双缓冲与主动 Wi-Fi 重连均已编译通过，但尚不能仅凭构建结果宣称真机异常路径完全验证。

## 12. 新会话建议开场

```text
请先读取 D:\jieli_project\bootloader_rtos\AI交接记忆.md，
再读取当前 git status、相关源码、最新 build log/map。
开发只在 D:\jieli_project\bootloader_rtos 进行；
裸机原版在 D:\jieli_project\bootloader_ac6_test，仅作对照，不再默认修改。
请区分“已经落地并编译通过”“用户硬件实测”“仅设计未验证”，
不要回显源码中的任何账号、密码、Token、服务器或 API 密钥。
```

## 13. 2026-09-08 OTA 实现与真机基线

### 13.1 两个工程与当前正式开关

- App 工程仍是 `D:\jieli_project\bootloader_ac6_test`，当前提交 `0edb5ba`，工作区有用户未提交修改，禁止覆盖或清理。
- Boot 工程是 `D:\jieli_project\boot`，当前提交 `b279afa`，`User/flash.c`、`flash.h`、`main.c`、`ota_image.h`、`ota_transaction.c`、`ota_transport.c` 有未提交实现，均需保留。
- App 中 `APP_OTA_REQUEST_WRITE_TEST=0U`、`APP_OTA_E2E_TEST=0U`；Boot 中五个 `BOOT_*_TEST` 诊断开关均为 0U。当前运行的是正式路径，不是诊断固件。
- Boot 最新已核实构建：Code=8170，RO-data=278，RW-data=100，ZI-data=2660，0 error、0 warning。

### 13.2 单 App 区布局与数据流

```text
0x08000000~0x080037FF  Boot
0x08003800~0x08003BFF  升级事务记录页
0x08003C00~0x08003FFF  App 升级请求页
0x08004000~0x080040FF  256 字节固件包头
0x08004100~             App 向量表和 payload
```

App 侧 `ota_request_write()` 只擦写请求页，以两个 16 位半字写入 `0xA5A5A5A5` 并回读；`ota_request_write_and_reset()` 只有写入成功才调用 `NVIC_SystemReset()`。复位后 Boot 看到请求，才进入 `run_c3_upgrade()`。

Boot 的正式 C3 路径：查询 INFO，先提交 WRITING，按块拉取并用 CRC16 检查串口块，先写 offset `0x400` 到末尾，最后写第 0 页；随后追加 VERIFYING，检查包头、目标 ID、版本、长度、payload CRC32、MSP 和 Reset_Handler，成功后追加 VALID、清请求页并跳 App。未完成事务只能使用版本、总长和 payload CRC 都相同的 C3 缓存恢复。单 App 方案没有旧版本回滚，C3 缓存丢失时依赖电脑本地救援。

### 13.3 CRC 分层

- payload CRC32：只覆盖 App payload。
- header CRC32：只覆盖包头偏移 0~251，保护头部元数据。
- STMOTA DATA CRC16-CCITT-FALSE：只保护单个串口数据块，用于块级拒绝与重试。
- 三者算法或覆盖范围不同，数值不相等是正常现象；只能比较同一层两端的计算结果。

### 13.4 模拟 C3 与本地救援不能混淆

- `tools/stmota_mock_c3.py`：电脑模拟 ESP32-C3，Boot 主动发 `AT+STMOTAINFO?` 和 READ 请求；只有请求魔数存在或事务未完成时进入。
- `upgrade_send.py`：电脑主动向 Boot 的 AA55 救援解析器发送 START/DATA/END；App 无效且没有 C3 触发条件时使用。
- `upgrade_send.py` 文件内默认端口现为 COM4（与 `stmota_upload.py` 一致），命令行 `--port` 仍可覆盖。设备为 CH340。原文写于 2026-09-08 时默认值还是 COM5，现已统一为 COM4。

### 13.5 当前 v6 真机状态

- 最新 App payload：40568 bytes；完整包：40824 bytes；版本 6。
- payload CRC32=`0xBA9D07DC`，header CRC32=`0x8E8B57D6`。
- 2026-09-08 通过 COM4 本地救援发送 START、160 个 DATA 块和 END，全部 ACK；这次是本地救援，不是模拟 C3 拉取。
- 跳转后 PC=`0x08007964`，VTOR=`0x08004100`。从板上 `0x08004000` 回读 40824 bytes，与 `D:\jieli_project\boot\Objects\stm32_app_v6.bin` 的 SHA256 完全一致。

## 14. 2026-09-08 DHT11/OLED 偶发现场与调试边界

- 曾出现“拔掉 DHT11 未看到 err、插回后一度不随手部刺激变化”；随后恢复为拔掉显示 err、插回正常，当前无法稳定复现。
- `dht11_ok=0` 只证明最近一帧失败，不证明 OLED 已完成可见刷新。OLED 任务周期为 1000 ms，错误文字写在 page 4/5；旧温湿度保留在 page 0~3，不会因失败自动清零。
- 一次运行现场中，RAM 湿度曾依次读到 42、40、48、58、64、68、70，温度从 27 到 28，OLED 缓存也随周期更新。这只证明该次现场数据链正常，不能反推此前偶发现场。
- 为连续观察曾执行 9 次 `halt -> mem -> go -> 等待 1.25 秒`。反复暂停会扰动 MCU 与 DHT11 的真实时序；问题恰在调试后恢复，因此这组数据不是无扰动证据，不能据此锁定唯一根因。
- 当前可能因素仍包括接触、传感器临时状态、原 1 秒临界采样或多因素组合。采样间隔改成 3 秒是规范性修正，尚未通过长时间 A/B 实验证明为此前偶发问题的唯一根因。
- 下次复现时，在拔插、复位或连续 halt/go 前先保存屏幕、串口 `Dht11 Wait ack timeout`、PB9 波形、状态机阶段和任务时间戳。I2C 函数返回 true 只代表软件观察到事务成功，不等价于肉眼已经看到像素变化。

## 15. 单独烧录 App 会擦除 OTA 包头

- 2026-09-08 单独通过 Keil 烧入从 `0x08004100` 链接的 App 后，Boot 停在救援循环。J-Link 读到 `0x08004000` 包头全为 `0xFFFFFFFF`，不是只有 payload CRC 不匹配。
- STM32F103C8 Flash 擦除单位是 1KB。包头 `0x08004000` 和 App 起点 `0x08004100` 同处 `0x08004000~0x080043FF` 页；烧 App 时擦整页会连带删除包头。
- Boot 因 magic/header 校验失败而拒绝跳转属于正确保护。当前布局下每次单独下载 App 后，都应重新发送完整带 256 字节包头的升级包，或以后单独设计不破坏同页头部的开发下载流程。

## 16. ESP32-C3 硬件与固件基线（2026-09-10）

- 用户当前使用合宙 `CORE-ESP32-C3` 开发板；实物照片为带 Type-C、板载 USB 转串口和 `BOOT`/`RST` 按键的经典版外形。
- 当前烧录的是乐鑫官方 ESP-AT 固件，不是用户自编译 ESP-IDF/LuatOS 固件。2026-09-10 已通过 `AT+GMR` 确认：AT `v4.1.1.0`（ESP32-C3，源码标识 `ba4dd0e`），SDK `v5.4.1-643-g8ad0d3d8f2-dirty`，Bin `v4.1.1.0(MINI-1)`，编译时间 2025-08-01。后续定制优先基于 ESP-AT `v4.1.1.0` 发布分支，不能直接跳到 master 后假设现有 AT 行为完全一致。
- 本次 `AT+GMR` 前出现过一次 `busy p...`，随后版本信息完整返回并以 `OK` 结束；版本结果有效，但也再次说明 App/调试端必须等待上一条 AT 命令结束后再发下一条。
- 用户提供的硬件资料入口：`https://wiki.luatos.com/chips/esp32c3/index.html`。
- 用户提供的开发板操作视频：`https://www.bilibili.com/opus/1014689047381016585`。
- 官方板卡资料给出的默认资源：外置 4MB SPI Flash、2 路 UART；UART0 是下载口。经典版高速烧录需要正确安装 CH343 驱动。
- 板卡资料中的 UART0 为 GPIO21(TX)/GPIO20(RX)，UART1 可映射为 GPIO0(TX)/GPIO1(RX)；但当前 PCB 实际连接 STM32 的 C3 引脚尚未用原理图或连通性测量确认，后续不得只凭照片猜测。
- C3 阶段应以“保留现有官方 ESP-AT 的 Wi-Fi/MQTT/HTTP 能力并增加 STMOTA 能力”为目标；不能直接替换成只实现 OTA 的普通固件而破坏 App 现有 AT 业务。

## 17. ESP-AT 本地源码与基线编译（2026-09-10）

- ESP-AT 工程固定放在 `D:\jieli_project\esp-at-c3-stmota`，精确检出标签 `v4.1.1.0`，提交 `7c092f9aee793d6dbfae31e7585637baa14fb4ce`；该提交与板上 `AT+GMR` 的编译标识 `7c092f9a` 一致。
- 配套 ESP-IDF 为 `v5.4.1-643-g8ad0d3d8f2`，提交 `8ad0d3d8f2faab752635bee36070313c47c07a13`，也与板上 `AT+GMR` 一致。
- 已创建本地开发分支 `stmota-v4.1.1.0`。模块配置为 `ESP32C3 / MINI-1 / 4MB / Wi-Fi + BLE / OTA / TX GPIO7 / RX GPIO6 / 非静默`。
- Windows 下应使用 `C:\Users\dbh\.espressif\python_env\idf5.4_py3.12_env\Scripts\python.exe build.py build`；ESP-AT 的 `requirements.txt` 已安装进该虚拟环境。
- 零源码修改的官方基线已成功完成 1317 个目标的全量编译。`build\factory\factory_MINI-1.bin` 为 4,194,304 bytes，SHA256=`342ED0497A62B6A527945C9F591854CEEC23E4C18C24D955211FFF7B760A9102`；`build\esp-at.bin` 为 1,797,920 bytes。
- 基线构建完成时尚未烧入 C3；随后已按下一条记录完成首次烧写。
- 2026-09-10 已确认 Type-C 下载口为 `COM6`，芯片为 ESP32-C3 revision v0.4；已将上述 4MB 官方基线完整写入地址 `0x0`，esptool 写后哈希校验通过并自动复位。Type-C 下载口在应用启动后没有返回 `AT+GMR`；MINI-1 的 AT 数据口仍是 GPIO7(TX)/GPIO6(RX)，验证 AT 时需接回独立串口线，STM32 暂不连接。
- 用户随后通过独立 AT 串口真机验证成功：`AT` 返回 `OK`；`AT+GMR` 返回 AT `v4.1.1.0(ba4dd0e)`、SDK `v5.4.1-643-g8ad0d3d8f2-dirty`、Bin `v4.1.1.0(MINI-1)`，新编译时间为 `2026-09-10 11:08:34`。这证明刚生成并烧入的本地官方基线能够正常启动和响应 AT。两条命令前仍出现 `busy p...`，但随后完整返回并以 `OK` 结束。
- ESP-AT 分支提交 `6610775` 新增独立 `components/stmota` 组件和 `AT+STMOTAINFO?`。当前无缓存固件时输出 `+STMOTAINFO:0`，再由 ESP-AT 框架输出 `OK`；test/setup/execute 形式未注册回调，应返回 `ERROR`。增量构建成功，map 已确认注册函数和查询回调进入最终 ELF，`esp-at.bin` 为 1,798,080 bytes。
- 上述 STMOTA INFO 固件已通过 COM6 完整写入 4MB Flash，esptool 写后哈希校验通过并自动复位。尚待用户通过独立 AT 串口验证正常查询与错误命令形式；本阶段 STM32 不连接。
- 2026-09-10 21:04 用户完成 STMOTA INFO 真机验收：`AT` 与 `AT+GMR` 正常；`AT+STMOTAINFO?` 返回 `+STMOTAINFO:0` 后 `OK`；`AT+STMOTAINFO`、`AT+STMOTAINFO=1`、`AT+STMOTAINFO=?` 均返回 `ERROR`。第一阶段全部通过。该镜像的 GMR 编译标识为 `0752881`，因为构建发生在实现提交 `6610775` 之前；源码已参与构建，不代表实现缺失，下一次构建会刷新标识。

## 18. ESP32-C3 固件缓存上传与读回实机验证（2026-09-10）

- ESP-AT 自定义分区现为：`stmota` 位于 `0x47000~0x53FFF`、大小 52KB；其中前 48KB 保存完整 STM32 升级包，最后 4KB 保存有效性元数据。FATFS 改为 `0x54000~0x5FFFF`、大小 48KB。生成的 `at_customize.bin` 已用 ESP-IDF 分区工具反解析核对，无重叠。
- 新增 `AT+STMOTABEGIN=<total_size>`、`AT+STMOTAWRITE=<offset>,<length>,<CRC16>`、`AT+STMOTACOMMIT`、`AT+STMOTAREAD=<id>,<offset>,<length>`。BEGIN 先使旧缓存失效并擦除缓存区；WRITE 每块最多 256 字节，支持相同块幂等重发，内容冲突则使事务失败；COMMIT 校验包头、目标、长度及 CRC 后才写有效元数据。
- ESP-AT 工程已全量编译成功，`esp-at.bin` 为 `0x1B7E50` 字节，应用分区尚余 `0x181B0` 字节；实现提交为 `db125b2`（`feat: cache STM32 OTA images over AT`）。完整 4MB 工厂镜像已通过 COM6 写入 ESP32-C3 revision v0.4，写后 Hash 校验通过。
- PC 上传入口为 `D:\jieli_project\boot\stmota_upload.py`，默认使用 COM4，并复用 `upgrade_send.py` 中固定的 `BIN_PATH`、`VERSION` 和波特率配置。当前固定 payload 为 `D:\jieli_project\bootloader_ac6_test\Objects\app_payload.bin`。
- 2026-09-10 实机上传版本 10：payload 41,272 字节，打包后 41,528 字节，payload CRC32=`0x511144CC`。BEGIN、163 个 256 字节以内的 WRITE 块、COMMIT、INFO 校验以及全包 READ 回读逐字节比较全部通过。
- 本阶段只验证了 PC→ESP 缓存链路，未连接 STM32，也未验证 ESP→STM32 Boot 的真实拉取升级。下一步应连接 C3 GPIO7(TX)/GPIO6(RX) 与 STM32 OTA 串口（交叉 TX/RX、共地），再用 App OTA 短按复位触发 Boot 拉取缓存固件。
- **上述"下一步"已于 2026-09-11 完成，整条 PC→ESP→STM32 OTA 真机通过，见下一节 §19。本行保留为 09-10 的阶段记录，不代表当前状态。**（另：实际走的是 USART2/PA2-PA3，不是本行当时推测的 GPIO 接法。）

## 19. PC→ESP→STM32 完整 OTA 真机通过（2026-09-11）

- 原理图确认板载 ESP 通道不是 USART1：STM32 `PA2/USART2_TX -> ESP IO6/RX`，`PA3/USART2_RX <- ESP IO7/TX`。USART1 的 PA9/PA10 继续仅用于电脑 COM4 本地救援。此前把 C3 通道临时留在 USART1 会读到浮空乱码，无法解析 INFO。
- Boot 已将 `c3_transport_usart` 正式改为 USART2、PA2/PA3、115200；同时允许有限跳过 ESP-AT 非静默模式产生的 AT 命令回显、空行和 `busy p...`，业务字段、二进制长度、CRC16 与结尾 `OK` 仍严格校验。
- ESP 缓存重新上传版本 11：总长 41,528 字节，payload 41,272 字节，payload CRC32=`0x511144CC`。STM32 真机事务页随后依次写入 WRITING、VERIFYING、VALID，三条记录的版本、总长和 CRC 均一致。
- 升级完成后请求页 `0x08003C00` 已恢复 `0xFFFFFFFF`；App 包头为版本 11、payload 长度 `0xA138`、CRC `0x511144CC`；VTOR=`0x08004100`，PC=`0x08009DFA`，确认已在 App 中运行。
- 临时 INFO 返回码和原始行 RAM 诊断量已删除。最终 Boot 重新编译为 Code=8342、RO-data=278、RW-data=100、ZI-data=2660，0 error、0 warning；最终 bin 已用 J-Link 写入 Boot 区并 Verify 成功，复位后仍正常跳版本 11 App。

## 20. FreeRTOS 任务通知学习现场（2026-09-23，最新）

### 20.1 Git 和工作区状态

- 当前分支：`learn/freertos-task-notify`。
- 当前 HEAD：`1ef276b docs: 添加FreeRTOS任务通知实验设计`，设计文档为 `docs/superpowers/specs/2026-09-23-freertos-task-notification-design.md`。
- `main` 和 `origin/main` 当前均在 `e29713e`；任务通知实验尚未合并、未推送。
- 互斥量学习分支 `learn/freertos-semaphore` 仍保留在本地，指向 `5ca2189`；不要删除或重写。
- 当前未提交改动：`User/main.c` 的任务通知实验，以及 `project.uvprojx` 的工作区变化。`project.uvprojx` 当前 `git diff --numstat` 无内容，并有 LF/CRLF 警告；提交前应再核对，若仍无实质差异则用 `git restore project.uvprojx` 清理，不要把换行噪声提交进去。
- 用户的策略是：FreeRTOS 学习实验先保留在本地 Git，不必推 GitHub；真正稳定的项目逻辑再推送。

### 20.2 当前实验代码与已验证现象

- `User/main.c` 已用 `notify_send_task` / `notify_wait_task` 取代上一阶段的测试队列任务；真实业务队列 `g_sensor_queue` 保留。
- 等待任务优先级为 1，发送任务优先级为 2。发送任务每隔 1 s 连续调用 4 次 `xTaskNotifyGive(g_notify_wait_handle)`。
- 当前源码已恢复为 `ulTaskNotifyTake(pdTRUE, portMAX_DELAY)`。调试量为 `g_notify_give_result`、`g_notify_take_value`和 `g_notify_wake_count`。
- 用户已真机验证 `pdTRUE`：4 次 Give 先将 TCB 中 `ulNotifiedValue[0]` 累加为 4；Take 一次返回 4 并直接清零，`g_notify_wake_count` 每周期只增加 1。
- 用户已真机验证 `pdFALSE`：连续 Take 返回 `4、3、2、1`，TCB 中的值依次变为 `3、2、1、0`，第五次 Take 才重新阻塞。
- `g_notify_wake_count` 在 `pdFALSE` 实验中更准确的含义是“成功 Take 次数”：后三次 Take 因计数值仍非零而立即返回，并没有真正经历“阻塞后被唤醒”。
- 编译、下载和 Watch 现象由用户确认正常；不需要重复这两个基础实验。

### 20.3 已理解的内核关系

- `xTaskNotifyGive()` 通过目标任务句柄直接找到 TCB，操作 `ulNotifiedValue[0]` 和 `ucNotifyState[0]`；默认 `configTASK_NOTIFICATION_ARRAY_ENTRIES=1`。
- `ucNotifyState` 只是通知语义状态：未等待、正在等待、已收到。它不是任务的 Ready/Blocked/Running 调度状态，也不是链表节点。
- 任务通知不使用 `xEventListItem`：发送者已持有唯一目标任务句柄，不需要像队列那样在“等待某个对象的多个任务”中按优先级选人。`configASSERT(listLIST_ITEM_CONTAINER(&(pxTCB->xEventListItem)) == NULL)` 正在检查这个前提。
- 通知等待只把 `xStateListItem` 放入状态链表。`portMAX_DELAY` 且允许无限阻塞时，`prvAddCurrentTaskToDelayedList(..., pdTRUE)` 将它放入 `xSuspendedTaskList`，避免被 Tick 超时唤醒。这不表示用户主动调用了 `vTaskSuspend()`。
- Give 看到目标原状态为 `taskWAITING_NOTIFICATION` 时，通过 `listREMOVE_ITEM(&(pxTCB->xStateListItem))` 把它从当前状态链表移除，再用 `prvAddTaskToReadyList(pxTCB)` 加入 Ready 链表。
- `listREMOVE_ITEM()` 通过链表项的 `pxContainer` 反向找到所属链表，所以调用者不需要区分目标当前在 Delayed 还是 Suspended 链表。
- 如果被唤醒任务优先级高于当前 Give 任务，直接路径调用 `taskYIELD_ANY_CORE_IF_USING_PREEMPTION(pxTCB)`；在当前单核 Cortex-M3 配置下最终请求 PendSV。

### 20.4 刚纠正的关键点：Take 阻塞没有窗口

- 不要把队列的 `vTaskSuspendAll()` / 队列锁流程套到 `ulTaskGenericNotifyTake()`。
- `ulTaskGenericNotifyTake()` 是在同一个 `taskENTER_CRITICAL()` 临界区内完成：检查通知值为 0、把 `ucNotifyState` 设成 `taskWAITING_NOTIFICATION`、调用 `prvAddCurrentTaskToDelayedList()` 正式进入 Delayed/Suspended 链表、再调用 `portYIELD_WITHIN_API()` 请求切换。
- `portYIELD_WITHIN_API()` 在这里是“挂起 PendSV 请求”，不等于必须当场完成切换。当前 Cortex-M3 端口要等 `taskEXIT_CRITICAL()` 恢复后，PendSV 才能真正执行。
- 因此“检查条件 + 设置等待状态 + 加入阻塞链表”是不可被合法的 FreeRTOS `FromISR` API 打断的整体，不存在“通知已到达，任务却又进入无限阻塞”的中间窗口。
- 比 `configMAX_SYSCALL_INTERRUPT_PRIORITY` 更高的紧急中断可能仍可进入，但它们不得调用 FreeRTOS `FromISR` API，因此不得在这里修改任务通知状态。

### 20.5 下一步必须做什么

1. **先继续读通知 Take 的完整源码，不立即改新 API。** 从 `FreeRTOS-Kernel/tasks.c` 的 `ulTaskGenericNotifyTake()` 继续向下跟，确认第一个临界区负责判断并阻塞，第二个临界区负责读取/清零或减一。重点回答：为什么切换回来后还要再读 `ulNotifiedValue`，以及 `ucNotifyState = taskNOT_WAITING_NOTIFICATION` 在返回前的精确意义。
2. **再读 Give 的普通任务与 ISR 两条路径。** 对比 `xTaskGenericNotify()` 与 `xTaskGenericNotifyFromISR()`：通知值和状态怎样更新，任务怎样从状态链表进入 Ready，任务版怎样直接请求切换，ISR 版为什么只通过 `pxHigherPriorityTaskWoken` 把是否切换的决定交给 ISR 退出宏。
3. **做一个最小 ISR 通知实验。** 优先复用项目中已有、安全且可观察的中断源，在 ISR 中调用 `vTaskNotifyGiveFromISR()`，传入 `BaseType_t xHigherPriorityTaskWoken = pdFALSE`，退出前调用 `portYIELD_FROM_ISR(xHigherPriorityTaskWoken)`。先核对该中断的 NVIC 优先级允许调用 FreeRTOS API，不得盲目在高于 `configMAX_SYSCALL_INTERRUPT_PRIORITY` 的中断中调用。
4. **ISR 路径验证后，再学 `xTaskNotifyWait()` 的位模式。** 用 `eSetBits` 设置两个事件位，观察入口清除位、退出清除位和 `pulNotificationValue` 返回快照的先后顺序。此阶段再对比 `eSetValueWithOverwrite` 和 `eSetValueWithoutOverwrite`，不要现在一次展开所有通知模式。
5. **最后收尾。** 运行 `git diff --check`，确认 `project.uvprojx` 是否仅换行噪声；把任务通知实验和必要源码注释分开提交到当前学习分支。然后使用 `learning-summary` 把本阶段已验证结论追加到 `D:\jieli_project\bootloader学习总结`；未经真机验证的 ISR/位通知内容不得写成已完成。

### 20.6 下一个对话的直接起点

先让用户打开 `ulTaskGenericNotifyTake()` 的后半段，从第二个 `taskENTER_CRITICAL()` 开始阅读，不要重复已完成的 `pdTRUE` / `pdFALSE` Watch 实验。先问并讲清：

```text
1. 任务被通知唤醒、再次获得 CPU 后，ulTaskGenericNotifyTake() 为什么从 portYIELD_WITHIN_API() 后面继续，而不是从函数开头重新执行？
2. 第二个临界区为什么必须先把 ulNotifiedValue 复制到局部变量 ulReturn，再根据 pdTRUE/pdFALSE 清零或减一？
3. ucNotifyState 恢复为 taskNOT_WAITING_NOTIFICATION 后，ulNotifiedValue 为什么仍可以大于 0？这两个字段分别表示什么？
```

这三问完成后，再进入 `xTaskGenericNotifyFromISR()` 和最小 ISR 实验。

## 21. FreeRTOS 任务通知学习完成（2026-09-25，最新）

### 21.1 Git 与当前代码

- 当前分支仍为 `learn/freertos-task-notify`；最终实验代码提交为 `31ba736 feat: 添加任务通知覆盖策略实验`，其后只追加本交接文档更新。本阶段只保留在本地，未推送、未合并 `main`。
- 本阶段新增提交依次为：`9acc95b`（ISR 实验设计）、`9bcb446`（ISR 实验）、`c7cdf36`（事件位设计）、`a8c16b8`（事件位实验）、`8b225f7`（覆盖策略设计）、`31ba736`（覆盖策略实验）。初始通知设计仍是 `1ef276b`。
- 当前 `User/main.c` 是最终的覆盖策略对照实验：发送任务优先级 2、等待任务优先级 1；两轮交替测试 `eSetValueWithoutOverwrite` 和 `eSetValueWithOverwrite`。
- `configMAX_PRIORITIES` 已恢复为 6；TIM2 ISR 已恢复为只维护运行时统计高位，不再发送任务通知。ISR 和事件位实验代码分别保留在历史提交 `9bcb446`、`a8c16b8`。
- `project.uvprojx` 已确认无内容差异并清理换行状态；当前只剩本交接文件在总结提交前有改动。

### 21.2 已读通并验证的结论

- `ulTaskGenericNotifyTake()` 的第一段临界区原子完成检查、设置 WAITING 和加入状态链表；第二段临界区在任务恢复后读取通知值，再按 `pdTRUE/pdFALSE` 清零或减一。任务恢复执行保存的 PC，不会从函数开头重跑。
- 普通任务通知和 ISR 通知都只是请求 PendSV，真正切换由 PendSV 完成。普通任务版在 API 内请求；ISR 版通过只置 `pdTRUE` 的 `pxHigherPriorityTaskWoken` 汇总多个 FromISR 操作，再由 ISR 退出宏统一请求。
- TIM2 ISR 通知已真机通过：中断优先级 10 合法，通知次数、需要切换次数、Take 返回值和成功接收次数符合预期。
- `xTaskNotifyWait()` 根据 `ucNotifyState` 判断通知是否 pending，不根据通知值是否为零判断；已有通知时跳过入口清位，返回值快照发生在出口清位之前。
- `eSetBits` 真机结果符合预期：连续设置 A/B 后快照为 `0b0011`，出口清 A 后 TCB 暂留 B，下一轮无 pending 时入口才清 B。
- 覆盖策略真机结果符合预期：WithoutOverwrite 为 `pdPASS/pdFAIL/100`，WithOverwrite 为 `pdPASS/pdPASS/200`。
- 最终一次 AC6 构建使用 ArmClang 6.23，Program Size 为 Code=35650、RO-data=16718、RW-data=288、ZI-data=11424，0 error、0 warning。

### 21.3 下一步

- 任务通知模块已收尾，不再重复 Give/Take、ISR、事件位或覆盖实验。
- 下一学习模块进入 FreeRTOS 事件组。第一步先比较事件组与任务通知 `eSetBits`：事件组对象存储在哪里、为什么能有多个等待任务、等待任意位与全部位如何编码，以及为什么需要事件链表。
- 学习总结已写入 `D:\jieli_project\bootloader学习总结\问题排查与学习笔记_2026-09-25.txt`，正文编号二百七十五～二百八十四，关键法则 301～314。


## 22. 2026-11-05 基线修正与 AT 任务通知

### 22.1 本轮代码变化

- `bsp/rt_time_stats.c`：`RT_STATUS_SLOTS` 从 10 调整为 12。当前实际是 9 个应用任务 +
  idle + Timer Service = 11 个；原槽位不够时 `uxTaskGetSystemState()` 会返回 0，
  按键统计会打印 `[cpu] no stats`。
- `Hardware/usart.c`：USART2 RX ISR 在完整 `OK` / `ERROR` / `>` / MQTT 下行或普通异步事件后，
  调用 `esp_at_notify_from_isr()` 唤醒 AT 任务；ISR 末尾统一使用
  `portYIELD_FROM_ISR()`。
- `bsp/esp_at.c` / `bsp/esp_at.h`：新增 `esp_at_set_task_handle()` 和
  `esp_at_notify_from_isr()`；`esp_at_post_event()` 在异步事件入队后也会通知 AT 任务。
- `User/main.c`：`AT_task` 不再用固定 `vTaskDelayUntil()` 等待 20 ms，而是先执行一次
  `AT_flow_task()`，再调用 `ulTaskNotifyTake(pdTRUE, 20 ms)`。通知到达时立即处理；
  20 ms 只作为状态机定时器、退避和故障恢复的兜底。
- `User/main.c` 在启动调度器前注册 `AT_task` 的 handle。
- `README.md`：修正任务数量、优先级、栈大小和 `configTOTAL_HEAP_SIZE` 的旧描述。

### 22.2 当前设计边界

- 本轮只把“唤醒路径”改成任务通知；`rx_flag`、`rx_err_flag`、`rx_prompt_flag`、
  `rx_mqtt_flag` 仍是解析器的状态来源。这样保留了已经验证过的 ACK 解析流程。
- ESP 异步文本仍由 `g_event_queue` 承载；任务通知只负责唤醒，不承载文本数据。
- 以后若要彻底替换全局标志，应把 ACK/ERROR/prompt 编码成通知位，并用
  `xTaskNotifyWait()` 的位模式处理；本轮尚未宣称完成。
- 事件组学习代码仍保留在 `User/main.c` 和 `bsp/rt_time_stats.c`，没有删除。

### 22.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前构建日志的 Program Size：
  `Code=33958 RO-data=16214 RW-data=288 ZI-data=11560`。
- 与交接记忆旧数据相比，本轮新增通知 API 和任务等待逻辑带来约 524 bytes 代码增量；
  该数值是编译结果，不代表真机性能结论。
- 当前 build log 记录编译器为 ArmClang V6.7；历史交接中的 6.23 不应再作为当前事实。
- 本轮没有进行真机通信验证。下一步必须验证：启动命令、ACK、ERROR、`>` 提示符、
  MQTT 下行、普通异步事件和超时恢复。

### 22.4 下一步

1. 真机验证 AT 通知路径，观察是否出现 ACK 错配、丢失或任务唤醒风暴。
2. 用按键触发栈水位和 CPU 占用率，确认 `RT_STATUS_SLOTS=12` 已能打印出 11 个任务。
3. 再进入事件组系统状态/显示事件化阶段：事件组承载状态位，队列承载数据负载。


## 23. 2026-11-05 移除未使用的事件组实验

### 23.1 本轮清理

- 删除 `User/main.c` 中的 `event_a_task()`、`event_b_task()`、对应 handle、
  `g_eventgroup`、`BIT_0` / `BIT_1` 和事件组创建/断言代码。
- 删除 `bsp/rt_time_stats.c` 中 TIM2 ISR 的 `xEventGroupSetBitsFromISR()` 实验分支、
  `set_result`、`set_count` 和 `event_groups.h` 依赖。TIM2 现在只维护 32 位运行时统计高位。
- `FreeRTOS/FreeRTOSConfig.h` 将 `configUSE_TIMERS` 改为 0。
  当前没有软件定时器，也没有事件组 FromISR 路径，不再创建 Timer Service 任务。
- `RT_STATUS_SLOTS` 从 12 改为 10；当前实际是 7 个应用任务 + idle = 8 个任务。
- `event_groups.c` 仍保留在 Keil 工程中，供后续真正学习/使用事件组时继续使用；
  链接器会移除当前未被引用的 event-group 函数。
- `README.md` 同步改为 7 个应用任务，并记录 `configUSE_TIMERS=0`。

### 23.2 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=31538 RO-data=16158 RW-data=288 ZI-data=11392`。
- 与清理前（Code=33958、RO-data=16214、ZI-data=11560）相比：
  约减少 2420 bytes Code、56 bytes RO-data、168 bytes ZI-data。
- 本轮没有真机验证；AT 通知路径仍需按第 22.3 节列出的项目测试。


## 24. 2026-11-05 显示任务事件组化

### 24.1 本轮实现

- 新增 `app/app_events.h`，用两个独立脏位区分显示消费者：
  `APP_EVT_OLED_DIRTY` 和 `APP_EVT_TFT_DIRTY`。
- `User/main.c` 创建 `g_app_events` 事件组，并提供 `app_events_set()` /
  `app_events_wait()` 封装。事件组只在任务上下文使用，没有 FromISR 路径。
- `oled_task` / `st7789_task` 不再用 500 ms 固定周期刷新，而是等待各自脏位；
  保留 1 秒兜底超时，用于显示写入失败后的重试和 heartbeat 更新。
- `dht11_task` 发布新传感器样本后设置 OLED + TFT 脏位。
- `key_task` 收到用户按键后设置 OLED 脏位。
- `esp_at.c` 在时间/天气队列更新和 WiFi 状态变化后设置 TFT 脏位；
  WiFi 状态变化统一通过 `esp_at_set_wifi_state()` 处理。
- `README.md` 补充显示事件组的数据流和兜底策略。

### 24.2 设计边界

- 事件组只保存“需要刷新”的状态位，不承载温度、时间、天气等数据负载。
- 两个显示任务使用独立 bit，避免一个任务 clear-on-exit 清掉另一个任务的唤醒条件。
- 显示任务 1 秒超时后仍会调用一次显示函数，因此 I2C/SPI 写入失败仍能在下一轮重试。
- 当前没有使用事件组 FromISR，`configUSE_TIMERS` 仍为 0。

### 24.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=32610 RO-data=16202 RW-data=288 ZI-data=11400`。
- 与事件组化前（Code=31538、RO-data=16158、ZI-data=11392）相比：
  约增加 1072 bytes Code、44 bytes RO-data、8 bytes ZI-data。
- 尚未真机验证。重点检查：开机首屏、2 秒传感器刷新、按键 OLED 更新、
  时间/天气/WiFi 状态变化时的 TFT 刷新，以及显示失败后的 1 秒重试。


## 25. 2026-11-05 AT 串口改为任务通知位事件

### 25.1 本轮实现

- 删除 `rx_flag`、`rx_err_flag`、`rx_prompt_flag` 及它们在 `usart.c/usart.h`
  中的声明和 extern。
- 新增 AT 事件位：`AT_EVT_ACK`、`AT_EVT_ERROR`、`AT_EVT_PROMPT`、
  `AT_EVT_MQTT`、`AT_EVT_LINE`。
- USART2 ISR 使用 `xTaskNotifyFromISR(..., eSetBits, ...)` 发送事件位，
  不再设置三个全局响应标志。
- `AT_task` 使用 `xTaskNotifyWait(0, 0xFFFFFFFF, &events, 20ms)` 接收位快照，
  再调用 `esp_at_merge_events()` 合并到 AT 模块内部的事件字。
- `esp_at_parse_at_ack()`、MQTT 恢复、WiFi 重连和周期命令处理都改为检查
  `g_at_events` 的位。
- `AT_EVT_LINE` 唤醒 AT 任务去消费 `g_event_queue`；异步事件数据仍然通过队列传递。
- `rx_mqtt_flag` 保留，但含义已经限定为 MQTT 单缓冲的占用/数据所有权标志，
  不再承担 ACK/ERROR/prompt 的事件判断。

### 25.2 当前边界

- `rxbuf` 仍由 USART2 ISR 写入、AT 任务解析；本轮没有把它改成字节流队列或
  Stream Buffer，因此极高速连续响应仍需要后续真机压力验证。
- `g_at_events` 是 AT 任务私有状态，不再由 ISR 写入；ISR 只写任务通知值。
- 事件位是唤醒和响应类型；真正的 MQTT 下行数据仍在 `mqtt_event_buf`。
- 显示事件组与 AT 任务通知是两个独立机制：前者用 `xEventGroupWaitBits()`，
  后者用 `xTaskNotifyWait()`。

### 25.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=32814 RO-data=16202 RW-data=288 ZI-data=11400`。
- 与显示事件组化后（Code=32610、RO-data=16202、ZI-data=11400）相比：
  约增加 204 bytes Code，RO-data 和 ZI-data 不变。
- 尚未真机验证。下一步重点测试 ACK、ERROR、`>` prompt、MQTT 下行、
  普通异步行和超时恢复是否仍能一一对应。


## 26. 2026-11-06 串口接收层与 AT 解析层拆分

### 26.1 本轮实现

- `Hardware/usart.c` 不再包含 ESP-AT 协议判断，也不再拥有 `rxbuf`、`rx_len`、
  `rx_line_start`、`mqtt_event_buf`、`rx_mqtt_flag`。
- USART2 RX ISR 只做两件事：
  1. 把字节写入 512 B 环形缓冲；
  2. 在行结束、prompt 或半满时设置 `USART_RX_EVT_BIT` 唤醒 AT task。
- `Hardware/usart.h` 新增 `usart_rx_set_notify_task()`、`usart_rx_pop()`、
  `usart_rx_overflow_count()`；`usart_t` 增加显式 `irq` 字段。
- `bsp/esp_at.c` 在 AT task 中完成行组装和协议分类：
  - `OK` -> 内部 `AT_EVT_ACK`
  - `ERROR` -> 内部 `AT_EVT_ERROR`
  - `>` -> 内部 `AT_EVT_PROMPT`
  - `+MQTTSUBRECV` -> `g_mqtt_event_ready`
  - WiFi 异步事件 -> `g_event_queue`
- AT 响应缓冲和行缓冲都归 AT task 私有；硬件层不再引用协议文本。
- `User/main.c` 的 AT task 使用 `xTaskNotifyWait()` 等待 `USART_RX_EVT_BIT`，
  然后调用 `AT_flow_task()`；`AT_flow_task()` 内部先 drain RX ring，再执行状态机。

### 26.2 数据所有权

```text
Hardware: USART2 ISR + 512 B byte ring
              |
              v
Protocol: AT task + line/response buffers
              |
              v
Application: esp_at state machine + cloud/time queues
```

- 环形缓冲只保存原始字节。
- 行缓冲只保存当前尚未结束的一行。
- 响应缓冲保存一轮命令的多行响应，供 `esp_at_parse_at_ack()` 解析。
- `g_mqtt_event_ready` 和 MQTT 单缓冲均属于 AT 模块。
- 没有跨任务直接访问 `rxbuf` 或硬件寄存器。

### 26.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=32882 RO-data=16274 RW-data=296 ZI-data=12944`。
- 与上一版（Code=32814、RO-data=16202、RW-data=288、ZI-data=11400）相比：
  约增加 68 bytes Code、72 bytes RO-data、8 bytes RW-data、1544 bytes ZI-data。
  ZI 增量主要来自 512 B RX ring、1024 B line buffer、1024 B response buffer 和
  MQTT 单缓冲的显式所有权。
- 尚未真机验证。真机重点是：长 HTTP/MQTT 行、连续多行响应、prompt、异步 WiFi 事件、
  ring 半满通知和 512 B 溢出路径。


## 27. 2026-11-06 源码注释统一中文

- 串口、AT、任务入口和 `app/app_events.h` 中新增的英文注释已改为中文。
- `README.md` 中“只写 ASCII 英文注释”的旧约定已删除，改为：
  `bsp/esp_at.c/.h` 保持 GBK，其他源文件保持原编码，新增注释统一使用中文。
- FreeRTOS 内核和 ST 标准库的供应商注释没有修改。
- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning；
  Program Size 保持 `Code=32882 RO-data=16274 RW-data=296 ZI-data=12944`。


## 28. 2026-11-07 USART2 TX 异步环形缓冲

### 28.1 本轮实现

- `Hardware/usart.c` 新增 512 B TX 环形缓冲和 TX 完成二值信号量。
- `usart_send_string()` 改为返回 `bool`：
  - `esp_usart`：把字符串复制到 TX ring，启动 TXE 中断，等待 TC 完成信号；
  - `ch340_usart`：继续使用原来的同步发送路径。
- USART2 ISR 现在同时处理 RX 和 TX：
  - TXE：从 TX ring 取字节写入 `USART2->DR`；
  - TX ring 为空：关闭 TXE，打开 TC；
  - TC：关闭 TC，释放 TX 完成信号量。
- 发送函数最多等待 `USART_TX_TIMEOUT_MS=200 ms`；失败时返回 `false`，不会永久忙等。
- 发送前检查 TX ring 是否为空，防止上一笔命令尚未完成时把两条命令拼在一起。
- 不通过写 SR 的方式清 TC，避免误清同时到达的 RXNE；首字节写 DR 会自然清 TC。
- 还保留了工作区已有的 AT 处理优化：半满通知只负责搬空 RX ring，没有完整 AT 消息时由 20 ms 超时再推进状态机。

### 28.2 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=33538 RO-data=16274 RW-data=296 ZI-data=13464`。
- 相比上一版（Code=32882、RO-data=16274、RW-data=296、ZI-data=12944）：
  约增加 656 bytes Code、520 bytes ZI-data。ZI 增量主要是 512 B TX ring 和信号量对象。
- 尚未真机验证。重点测试：开机 AT 流程、长 MQTT 报文、prompt 命令、连续命令、
  TX 超时、TX ring 满、按键/显示任务延迟。

### 28.3 当前边界

- USART1 日志仍然是同步阻塞发送，后续应改成日志队列 + logger_task。
- TX ring 满时返回失败，当前 AT 调用点暂时忽略返回值；真机验证后可按状态机需要补日志。
- TC 之后才能认为最后一个字节真正离开移位寄存器，TXE 只表示 DR 可以继续写。


## 29. 2026-11-08 USART1 日志队列与 logger_task

### 29.1 本轮实现

- `Hardware/usart.c` 新增 6 条消息的日志队列，每条消息最多 96 B。
- `usart_print()` 不再等待打印互斥量或同步发送：
  - 调用者只把日志复制到队列；
  - 队列满时丢弃并增加 `g_log_drop_count`；
  - 队列尚未创建时保留同步 fallback。
- 新增低优先级 `logger_task`：
  - 优先级 1；
  - 栈 128 words；
  - 从日志队列取消息并通过 USART1 发送。
- `User/main.c` 的任务表扩展到 8 个应用任务，`dump_stack_watermark()` 也包含 logger_task。
- `bsp/rt_time_stats.c` 的槽位注释更新为 8 个应用任务 + idle = 9 个。
- `README.md` 更新任务表和日志路径说明。

### 29.2 为什么这样做

- 业务任务不再因调试日志等待互斥量或 USART1 发送完成。
- DHT11、OLED、AT 等时序不再被长日志串行发送拖慢。
- 日志拥塞表现为丢弃，而不是阻塞控制任务。
- USART1 仍由单一 logger_task 独占，避免多个任务同时写调试串口。

### 29.3 当前边界

- 日志队列是有界的，默认 6 条；高日志量时会丢日志。
- `usart_log_drop_count()` 已提供，但还没有周期打印到其他调试通道。
- logger_task 本身没有 heartbeat；它停止时只表现为日志不再输出。
- 日志任务仍使用同步 USART1 发送，后续可以考虑 USART1 TX DMA，但不是当前首要任务。

### 29.4 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=33646 RO-data=16274 RW-data=296 ZI-data=13472`。
- 相比 TX 异步化后（Code=33538、RO-data=16274、RW-data=296、ZI-data=13464）：
  约增加 108 bytes Code、8 bytes ZI-data。
- 日志队列和任务栈从 FreeRTOS heap 分配，实际 heap 余量需要在真机通过
  `xPortGetFreeHeapSize()` / `xPortGetMinimumEverFreeHeapSize()` 观察。
- 尚未真机验证。重点测试：启动日志、AT 日志、错误路径日志、队列满丢弃、
  长时间运行下的 logger_task 稳定性和 heap 水位。


## 30. 2026-11-08 USART1/USART2 共用异步 TX 引擎

### 30.1 本轮实现

- `usart_t` 增加每端口独立的 TX 状态：
  - `tx_ring[512]`
  - `tx_head / tx_tail`
  - `tx_done` 完成信号量
- `usart_send_string_async()`、TXE/TC 处理逻辑、TX 完成等待逻辑现在按 `usart_t*` 操作，
  USART1 和 USART2 共用同一套代码。
- `USART1_IRQHandler()` 新增，只处理 USART1 TXE/TC；
  `USART2_IRQHandler()` 继续处理 RX + TX。
- `board_init()` 为 USART1 调用 `usart_tx_interrupt_init()`，但不打开 USART1 RXNE。
- `logger_task` 仍然逐条等待 USART1 发送完成，但现在等待的是 TC 二值信号量，
  任务进入 Blocked，monitor_task 可以继续运行。
- `usart_print()` 队列化逻辑保持不变。

### 30.2 关键边界

- TX ring 和信号量必须按串口独立，不能两个串口共用一个 ring。
- USART1 只开 TX 中断，避免 CH340 输入在没有 RX 消费者时反复触发 RXNE。
- 两个串口共用的是发送算法，不是发送状态。
- logger_task 仍可能等待超时，但不会忙等 CPU；等待期间低优先级任务可运行。

### 30.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=33790 RO-data=16274 RW-data=1336 ZI-data=12952`。
- 相比日志任务化后（Code=33646、RO-data=16274、RW-data=296、ZI-data=13472）：
  约增加 144 bytes Code；RW+ZI 总内存增加约 520 bytes，主要来自第二个 512 B TX ring。
- 尚未真机验证。重点测试：USART1 日志发送、USART2 AT 发送、两个串口同时发送、
  logger_task 等待期间 monitor_task 是否持续运行、USART1 TX 完成信号是否稳定。


## 31. 2026-11-08 串口实例与日志职责分层

### 31.1 本轮实现

- `Hardware/usart.c/h` 不再定义 `esp_usart` / `ch340_usart` 实例，也不再包含日志队列和 `usart_print`。
- `bsp/board.c` 定义两个板级串口实例，并提供：
  - `board_uart_esp()`
  - `board_uart_log()`
- `board_init()` 统一完成 USART1/USART2 初始化和中断配置。
- `Hardware/usart.c` 在 `usart_init()` 中登记 USART1/USART2 上下文，ISR 通过已登记句柄访问对应端口。
- 新增 `app/log_service.c/h`，日志队列、`usart_print()`、`log_task()` 和日志丢弃计数全部迁入日志服务。
- `bsp/esp_at.c` 通过 `board_uart_esp()` 获取 ESP 串口句柄，不再调用 `usart_init()` 或 `usart_interrupt_init()`。
- `User/main.c` 创建 `log_task()`，不再直接引用 USART 驱动内部的日志任务。
- Keil 工程已加入 `app/log_service.c/h`。

### 31.2 分层结果

```text
board.c
  -> 定义板级 UART 实例和引脚/IRQ
  -> 初始化 USART1/USART2

Hardware/usart.c
  -> 通用 USART 驱动
  -> RX/TX ring
  -> USART1/2 中断上下文登记

app/log_service.c
  -> 日志队列
  -> logger_task
  -> usart_print

bsp/esp_at.c
  -> AT 协议和状态机
  -> 通过 board_uart_esp() 使用 USART2
```

### 31.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=33978 RO-data=16274 RW-data=1336 ZI-data=12968`。
- 相比上一版（Code=33790、RO-data=16274、RW-data=1336、ZI-data=12952）：
  约增加 188 bytes Code、16 bytes ZI-data。
- 尚未真机验证。重点测试：USART1 日志、USART2 AT、双串口同时发送、启动阶段日志、
  logger_task 被阻塞时 monitor_task 是否持续运行。

### 31.4 当前边界

- USART2 RX ring 仍由通用驱动层持有，尚未抽象成多端口 RX 上下文。
- 日志队列和 logger_task 已移到服务层，但 `usart_print()` 名字沿用，调用点无需改。
- 两个串口共用发送算法，不共用 TX ring 或完成信号量。
- 日志队列仍是 6 条、96 B 的有界队列。


## 32. 2026-11-08 传感器数据所有权统一

### 32.1 本轮实现

- 新增 `app/sensor_service.c/h`。
- `sensor_sample_t` 和单元素传感器邮箱从 `app/mloop.h`、`User/main.c` 迁入服务层。
- 提供：
  - `sensor_service_init()`
  - `sensor_publish()`
  - `sensor_get_latest()`
- `dht11_task` 只发布完整传感器快照，不再直接调用 AT 模块。
- OLED、ST7789 和 AT 模块统一通过 `sensor_get_latest()` 获取数据。
- 删除 AT 模块内部的 `g_mqtt_temperature`、`g_mqtt_humidity`、
  `g_mqtt_sensor_valid` 和 `esp_at_mqtt_update_sensor()`。
- MQTT 报文构建现在读取同一份 `sensor_sample_t` 快照。

### 32.2 数据流

```text
DHT11 task
  -> sensor_publish(sample)

sensor_service
  -> 单元素 Queue / xQueueOverwrite / xQueuePeek

OLED task
ST7789 task
AT task
  -> sensor_get_latest(sample)
```

### 32.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34014 RO-data=16262 RW-data=1336 ZI-data=12960`。
- 相比串口分层后（Code=33978、RO-data=16274、RW-data=1336、ZI-data=12968）：
  约增加 36 bytes Code，RO/ZI 小幅下降。
- Keil 工程已加入 `app/sensor_service.c/h`。
- 尚未真机验证。重点测试：DHT11 采样后 OLED/TFT/MQTT 数据一致性、
  无效样本处理、传感器队列初始化和 MQTT 上报内容。

### 32.4 下一步边界

- `g_wifi_sate`、`g_matt_set_ota_led_state` 和 key 事件仍由跨模块全局状态提供。
- 可继续拆分为 system state / event service。
- 传感器服务目前仍是单生产者、多消费者 peek 模式，适用于“只关心最新值”的场景。


## 33. 2026-11-08 系统状态服务

### 33.1 本轮实现

- 新增 `app/system_state.c/h`。
- `wifi_state_t` 从 `bsp/esp_at.h` 移到系统状态服务。
- 删除 `g_wifi_sate` 和 `g_matt_set_ota_led_state` 两个跨模块全局变量。
- `system_state` 保存：
  - WiFi 状态
  - OTA_LED 状态
- 提供：
  - `system_state_set_wifi()`
  - `system_state_get_wifi()`
  - `system_state_set_ota_led()`
  - `system_state_get_ota_led()`
  - `system_state_get()`
- AT 模块更新状态，LED 和 ST7789 通过 getter 读取。
- 系统状态读写使用 FreeRTOS 临界区保护，保证多字段快照一致。
- `User/main.c` 在板级初始化前调用 `system_state_init()`。
- Keil 工程加入 `system_state.c/h`。

### 33.2 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34134 RO-data=16262 RW-data=1336 ZI-data=12960`。
- 相比传感器服务后（Code=34014、RO-data=16262、RW-data=1336、ZI-data=12960）：
  约增加 120 bytes Code，RO/RW/ZI 不变。
- 尚未真机验证。重点测试：WiFi 状态变化、OTA_LED 按键下发、LED 状态更新、
  彩屏 WiFi 图标刷新和状态快照一致性。

### 33.3 当前边界

- `key_user.display` / 按键事件仍然由全局 key 对象承载，下一步可以继续拆成 key event service。
- `system_state_get()` 已提供完整快照，但当前调用点主要使用单项 getter。
- WiFi 状态变化和 MQTT ready 仍由 AT 状态机内部判断，MQTT ready 暂未放入 system_state。


## 34. 2026-11-08 当前最新状态与接手入口

> 本节是当前源码状态汇总；若与前文冲突，以本节和当前源码为准。

### 34.1 当前 Git 状态

- 分支：`main`
- 最新提交：
  - `d8cebae refactor: 统一系统状态服务`
  - `d319ef9 refactor: 统一传感器数据服务`
  - `d03033f refactor: 分离串口实例与日志服务层`
  - `8c4e988 refactor: 将异步TX引擎复用到USART1`
  - `d3fa7d3 feat: 将USART1日志改为队列任务`
  - `5ae47bc feat: 使用TX环形缓冲异步发送USART2命令`
  - `93f3403 style: 统一项目源码中文注释`
  - `0369d59 refactor: 拆分串口接收层与AT解析层`
  - `9cca93f refactor: 使用任务通知位判断AT响应`
  - `22f1f1b feat: 使用事件组驱动显示刷新`
  - `ac07708 feat: 使用任务通知唤醒AT并移除事件组实验`
- 当前未提交文件：
  - `Start/core_cm3.h`（用户原有修改，不要覆盖）
  - `project.uvprojx`（用户原有工程/编译器配置修改，不要覆盖）
  - `build_log*.txt`（未跟踪构建日志）
- `project.uvprojx` 中 `log_service.c/h`、`sensor_service.c/h`、`system_state.c/h` 的工程条目已提交。

### 34.2 当前任务与优先级

当前 `User/main.c` 创建 8 个应用任务：

| 任务 | 优先级 | 栈（words） | 当前职责 |
|---|---:|---:|---|
| `dht11_task` | 5 | 128 | 采样并发布传感器快照 |
| `AT_task` | 4 | 160 | RX 解析、AT 状态机、MQTT |
| `key_task` | 4 | 96 | 按键轮询和调试 |
| `oled_task` | 3 | 96 | OLED 显示 |
| `st7789_task` | 3 | 128 | TFT 显示 |
| `led_task` | 1 | 64 | LED 状态更新 |
| `logger_task` | 1 | 128 | USART1 日志发送 |
| `moniter_task` | 0 | 96 | heartbeat 和看门狗 |

另有 FreeRTOS idle 任务。`RT_STATUS_SLOTS=10` 覆盖当前 9 个任务对象。

### 34.3 当前分层

```text
bsp/board.c
  -> 板级 USART 实例、引脚、IRQ 和串口初始化

Hardware/usart.c
  -> 通用 USART 驱动
  -> RX ring
  -> 每个端口独立 TX ring + tx_done 信号量
  -> USART1/USART2 中断上下文登记

app/log_service.c
  -> 日志队列、丢弃计数、logger_task、usart_print

app/sensor_service.c
  -> sensor_sample_t 单元素邮箱
  -> sensor_publish / sensor_get_latest

app/system_state.c
  -> WiFi 状态、OTA_LED 状态
  -> 临界区保护的 getter/setter

bsp/esp_at.c
  -> AT 协议、状态机、MQTT
  -> 通过 board_uart_esp() 使用 USART2
```

### 34.4 当前已消除的旧状态

- 已删除 `rx_flag`、`rx_err_flag`、`rx_prompt_flag`。
- 已删除 `rxbuf`、`rx_len`、`rx_line_start`。
- 已删除 `rx_mqtt_flag`，MQTT 单缓冲归 `esp_at.c`。
- 已删除 `g_sensor_queue` 的外部引用，传感器邮箱归 `sensor_service.c`。
- 已删除 `g_mqtt_temperature`、`g_mqtt_humidity`、`g_mqtt_sensor_valid`。
- 已删除 `g_wifi_sate`、`g_matt_set_ota_led_state`。
- `usart_print` 已从 USART 驱动移到 `app/log_service.c`。

### 34.5 当前构建基线

- Target：`Target_AC6`
- 最新构建：0 Error、0 Warning
- Program Size：
  `Code=34134 RO-data=16262 RW-data=1336 ZI-data=12960`
- 构建日志：
  `build_log_system_state.txt`
- 当前项目使用 ArmClang V6.7（以最新 build log 为准）。

### 34.6 当前尚未处理

- 按键事件仍使用 `key_user.active` / `key_user.display` / `key_ota.active` 全局状态。
- `system_state` 还没有包含 MQTT ready。
- USART2 RX ring 仍是单端口实现，尚未抽象成通用多端口 RX 上下文。
- `usart_print()` 名字仍沿用，但实现已属于日志服务。
- 尚未做真机回归验证；编译成功不能替代硬件时序、串口和网络异常验证。

### 34.7 下一个建议

优先做 `key_service`：

```text
key_task
  -> key_service_post(KEY_USER_PRESS / KEY_OTA_PRESS)

oled_task
  -> key_service_take()
```

目标是删除 OLED 对 `key_user.display` 的直接依赖，让按键事件有明确的消费者和队列语义。


## 35. 2026-11-09 按键事件解耦与 app_events 服务化

### 35.1 本轮实现

- `key_task` 中的 PA6 调试翻转已删除，按键任务只保留扫描和事件路由。
- `Hardware/key` 不再保存应用状态：
  - 删除 `key_t.active`；
  - 删除 `key_t.display`；
  - `key_t` 只保留引脚、消抖状态；
  - `key_press()` 改为在检测到一次完整按下并松开时返回 `true`。
- 用户键通过单次事件位传递：
  - 新增 `APP_EVT_KEY_USER_PRESS`；
  - 新增原子接口 `app_events_take()`，一次操作完成检查和清除；
  - `key_task` 只设置 `APP_EVT_KEY_USER_PRESS | APP_EVT_OLED_DIRTY`；
  - OLED 只在刷新入口消费该事件，不再调用 `board_key_user()`；
  - OLED 写失败时重新置位事件，由下一次兜底刷新重试。
- OTA 键的调试动作已移出 `key_task`：
  - 新增 `app/debug_action.c/h`；
  - `key_task` 只负责把 OTA 按下路由到 `debug_action_dump_runtime()`；
  - 栈水位和 CPU 占用率的具体打印实现不再属于按键扫描逻辑。
- `app_events` 实现已从 `User/main.c` 移到 `app/app_events.c`：
  - `User/main.c` 只负责初始化和任务启动；
  - 按键、传感器、显示模块统一依赖 `app_events.h`。

### 35.2 事件语义

```text
用户键按下
  -> key_task 设置 APP_EVT_KEY_USER_PRESS
  -> 同时设置 APP_EVT_OLED_DIRTY
  -> oled_task 唤醒并 take 事件
  -> 本次刷新显示 Up

连续按键
  -> 同一个 bit 已置位，不再额外计数
  -> OLED 最多处理一次
```

这是容量为 1 的事件缓存，不使用队列。该语义适合当前“最多显示一次 Up”的需求；
如果以后要求每次按键都必须执行一次动作，才需要改成计数事件或队列。

### 35.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34250 RO-data=16262 RW-data=1336 ZI-data=12960`。
- 构建日志：`build_log_key_final.txt`。
- 相比按键事件刚完成时（Code=34250）减少约 52 bytes，RAM 不变；PA6 调试翻转已删除。

### 35.4 当前边界

- 用户键事件按设计会合并，无法统计 OLED 刷新前连续按了几次。
- OTA 键是同步调试动作，没有事件位和队列，只有一个消费者。
- PA6 调试翻转已删除，key_task 不再承担示波器测量动作。
- 本轮按键路径已完成真机验证：Up 只显示一次、下一帧清除、OTA 打印正常。
- 当前工作区仍混有用户原有的 `Start/core_cm3.h` 和 `project.uvprojx` 修改，提交时必须筛掉无关内容。

### 35.5 下一个建议

下一步拆分时间和天气数据所有权：

```text
esp_at.c 解析 AT 响应
  -> cloud_data_service_publish_time()
  -> cloud_data_service_publish_weather()

ST7789 显示任务
  -> cloud_data_service_get_time()
  -> cloud_data_service_get_weather()
```

目标是把 `esp_time_t`、`esp_cloud_t` 和对应队列从 `bsp/esp_at` 移到应用层服务，
让显示层不再为了读时间/天气而依赖 AT 协议模块。


## 36. 2026-11-09 时间与天气数据服务化

### 36.1 本轮实现

- 新增 `app/cloud_data_service.c/h`。
- 把应用数据从 AT 协议模块移出：
  - `esp_time_t` -> `cloud_time_t`；
  - `esp_cloud_t` -> `cloud_weather_t`；
  - `ESP_CITY_*` -> `CLOUD_CITY_*`；
  - 删除 `esp_at_get_time()` / `esp_at_get_cloud()`；
  - 删除 `esp_at.c` 内部的 `g_time_queue` / `g_cloud_queue`。
- AT 模块只负责解析和发布：
  - `esp_at.c` 解析成功后调用 `cloud_data_publish_time()`；
  - 天气解析成功后调用 `cloud_data_publish_weather()`；
  - 发布成功后才设置 `APP_EVT_TFT_DIRTY`。
- ST7789 显示任务改为消费应用服务：
  - `cloud_data_get_time()`；
  - `cloud_data_get_weather()`。
- `User/main.c` 在 `board_init()` 前调用 `cloud_data_service_init()`。

### 36.2 数据流

```text
ESP-AT 响应
  -> esp_at.c 解析
  -> cloud_data_service 发布最新快照

ST7789 显示任务
  -> cloud_data_service_get_time()
  -> cloud_data_service_get_weather()
```

时间、天气各使用长度 1 的队列邮箱（`xQueueOverwrite` + `xQueuePeek`），
只保留最新值，允许多个消费者读取同一份快照。

### 36.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34350 RO-data=16262 RW-data=1336 ZI-data=12960`。
- 构建日志：`build_log_cloud_data.txt`。
- 相比按键里程碑（Code=34198）增加约 152 bytes，RAM 不变。

### 36.4 当前边界

- `esp_at.c` 仍负责 AT 状态机、MQTT 恢复和云端数据解析；
- 时间和天气服务只保存最新快照，不保存历史；
- 本轮尚未做真机回归，重点验证时间刷新、天气城市/温度/图标刷新、
  解析失败时旧快照保留、AT/MQTT 主流程不受影响；
- `bsp/esp_at.h` 仍保留 AT 接收事件类型和协议接口。

### 36.5 下一个建议

先完成本轮真机回归并提交。通过后，再评估是否把 MQTT ready 纳入
`system_state`，或继续拆分 `esp_at.c` 内部的 MQTT 状态；当前不要同时改动
AT 状态机和数据服务。


## 37. 2026-11-09 MQTT ready 纳入系统状态

### 37.1 本轮实现

- `system_state_t` 新增 `bool mqtt_ready`。
- 新增：
  - `system_state_set_mqtt_ready()`；
  - `system_state_get_mqtt_ready()`。
- `system_state_init()` 将 MQTT ready 初始化为 `false`。
- 删除 `esp_at.c` 内部的 `g_mqtt_ready`。
- AT 模块在 MQTT 恢复完成、恢复请求和重建退避时更新统一系统状态。
- 周期 MQTT 上报和 WiFi 状态周期检查改为读取 `system_state_get_mqtt_ready()`。

### 37.2 状态边界

```text
esp_at.c
  -> 解析/判断 MQTT 连接状态
  -> system_state_set_mqtt_ready()

其他模块
  -> system_state_get_mqtt_ready()
  -> system_state_get(&snapshot)
```

本轮只迁移状态所有权，没有改变 MQTT 恢复流程、重试间隔和上报逻辑。
当前还没有 LED 或显示消费者使用 `mqtt_ready`，接口先作为统一系统状态的一部分保留。

### 37.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34386 RO-data=16262 RW-data=1336 ZI-data=12960`。
- 构建日志：`build_log_mqtt_state.txt`。
- 相比时间/天气服务提交（Code=34350）增加约 36 bytes，RAM 不变。

### 37.4 当前边界

- MQTT 恢复状态机仍完全位于 `esp_at.c`；
- `mqtt_ready` 暂无显示或 LED 消费者；
- 本轮尚未做真机回归，重点验证 MQTT 初次连接、断线恢复、
  上报暂停/恢复和 PC 下行回执不受影响。

### 37.5 下一个建议

先真机验证 MQTT 初次连接和恢复流程。通过后，再决定是否新增 MQTT 状态
显示消费者，或继续拆分 `esp_at.c` 内的 MQTT 恢复状态机；不要在没有状态
消费者的前提下继续扩大 UI 改动。


## 38. 2026-11-09 时间/天气解析层拆分

### 38.1 本轮实现

- 新增 `app/cloud_data_parser.c/h`。
- 把纯文本/JSON 解析从 AT 状态机移出：
  - `cloud_data_parse_time(response, out)`；
  - `cloud_data_parse_weather(response, out)`。
- `esp_at.c` 不再包含天气字段扫描和解析实现，只负责：
  - 取得完整 AT 响应；
  - 调用解析器；
  - 发布到 `cloud_data_service`；
  - 发布成功后设置 TFT 脏位。
- 解析失败不会覆盖 `cloud_data_service` 中上一份有效快照。
- Keil 两个 Target 都已加入 `cloud_data_parser.c/h`。

### 38.2 分层

```text
esp_at.c
  -> AT 状态机和完整响应

cloud_data_parser.c
  -> 纯文本/JSON 字段解析

cloud_data_service.c
  -> 最新时间/天气快照

ST7789
  -> 读取快照并刷新
```

### 38.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34410 RO-data=16262 RW-data=1336 ZI-data=12968`。
- 构建日志：`build_log_cloud_parser.txt`。
- 相比 MQTT 状态提交（Code=34386、ZI=12960）增加约 24 bytes Code、8 bytes ZI。

### 38.4 当前边界

- `esp_at.c` 仍保留 WiFi/MQTT 状态解析、AT ACK 解析和 MQTT 恢复状态机；
- 解析器仍然依赖应用层云数据结构和日志接口；
- 本轮尚未做真机回归，重点验证时间刷新、天气字段、非法字段拒绝和旧快照保留。

### 38.5 下一个建议

先验证时间/天气解析。通过后，下一步可以评估把 AT ACK / 异步事件解析
从 `esp_at.c` 再收口一层；MQTT 恢复命令发送与 ACK 归属仍强耦合，继续拆分前
需要先稳定传输层和 ACK 边界。


## 39. 2026-11-09 模块收敛与 esp_at 边界审计

### 39.1 为什么收敛

第 38 节曾把时间/天气解析拆到 `cloud_data_parser.c/h`。复查后确认这是过度拆分：

- 解析只有一个消费者；
- 没有独立状态；
- 和 `cloud_data_service` 属于同一数据域；
- 只增加了文件数量和公开接口，没有降低跨模块依赖。

因此第 39 节覆盖第 38 节的模块边界。

### 39.2 本轮实现

- 删除 `app/cloud_data_parser.c/h`。
- 解析实现并回 `cloud_data_service.c`，改为文件内 `static` 函数。
- `cloud_data_service` 对外只增加两个业务接口：
  - `cloud_data_ingest_time_response(response)`；
  - `cloud_data_ingest_weather_response(response)`。
- `esp_at.c` 不再直接调用解析函数或发布队列，只把完整响应交给 ingest 接口。
- Keil 两个 Target 已移除 `cloud_data_parser.c/h` 文件项。
- 新增边界审计文档：
  `docs/superpowers/specs/2026-11-09-esp-at-boundary-audit.md`。

### 39.3 当前数据流

```text
esp_at.c
  -> g_at_response
  -> cloud_data_ingest_time_response()
  -> cloud_data_ingest_weather_response()

cloud_data_service.c
  -> 内部解析
  -> 最新快照队列

ST7789
  -> cloud_data_get_time()
  -> cloud_data_get_weather()
```

### 39.4 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34462 RO-data=16262 RW-data=1336 ZI-data=12968`。
- 构建日志：`build_log_cloud_consolidate.txt`。
- 相比第 38 节拆分版（Code=34410），Code 增加约 52 bytes；
  这是 ingest 封装与模块合并后的结果，RAM 不变。

### 39.5 当前模块原则

暂停继续增加 app 小模块。新增模块至少满足一条：

- 拥有独立状态；
- 有多个消费者；
- 隔离明确的外部协议；
- 显著减少依赖或便于测试。

### 39.6 下一阶段

下一步不再新增 app 模块，而是在 `esp_at.c` 内部整理职责：

1. AT 命令发送、响应清理和 ACK 归属；
2. WiFi 事件/状态处理；
3. MQTT 下行事件和回执；
4. MQTT 恢复状态机；
5. 周期命令和 `AT_flow_task` 编排。

在 AT 传输接口稳定前，不直接把 MQTT 恢复状态机拆成独立文件。


## 40. 2026-11-09 统一 AT 命令启动路径

### 40.1 本轮实现

- 删除 `mqtt_clear_command_flags()`；它和 `clear_at_response_events()` 功能重复。
- 在 `esp_at.c` 内部新增静态辅助函数 `at_send_command()`：
  - 清理上一笔 ACK/ERROR/prompt；
  - 清理 `g_at_response_len`；
  - 发送 AT 命令；
  - 按需记录 `g_wait_start`。
- 所有同步 AT 命令启动点统一经过该入口：
  - 启动流程 `AT_SEND`；
  - 周期命令；
  - MQTT 状态查询；
  - MQTT 重新订阅；
  - MQTT 完整重建；
  - WiFi 重连；
  - MQTT 属性回执。
- 状态切换仍留在原调用点，`esp_at.h` 对外接口不变。

### 40.2 为什么这样做

之前同一组操作在多处手工重复：

```text
clear_at_response_events();
usart_send_string(...);
g_wait_start=xTaskGetTickCount();
```

一旦某个路径漏清旧 ACK 或漏记等待起点，就可能把上一条命令的 OK/ERROR
错误归属给新命令。现在命令事务入口只有一个，后续拆 AT/MQTT 时边界更清楚。

### 40.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34310 RO-data=16262 RW-data=1336 ZI-data=12968`。
- 构建日志：`build_log_at_command_path.txt`。
- 相比模块收敛版（Code=34462）减少约 152 bytes，RAM 不变。

### 40.4 当前边界

- `esp_at.c` 仍持有 `g_at_events`、`g_at_response`、`g_wait_start` 和状态机；
- MQTT 恢复状态机尚未迁移；
- 本轮只统一命令启动，不改变命令表、超时值、重试节奏和 MQTT 状态转换。

### 40.5 下一个建议

下一步继续在 `esp_at.c` 内部收口 ACK 等待/错误归属的读取逻辑，仍不新增文件；
等发送、清响应、等待 ACK、处理 ERROR 四个边界稳定后，再评估 MQTT 恢复模块化。


## 41. 2026-11-10 统一 AT 事件消费入口

### 41.1 本轮实现

- 在 `esp_at.c` 内部新增 `at_take_event(mask)`：
  - 返回本次取到的 ACK/ERROR/prompt 位；
  - 同时清除这些位；
  - 不内置固定优先级，保留调用点原有判断顺序。
- 所有直接的事件读取和清理统一改为 `at_take_event()`：
  - `esp_at_parse_at_ack()`；
  - MQTT 查询/订阅/重建；
  - 启动流程；
  - 周期命令；
  - WiFi 重连；
  - MQTT 属性回执。
- `clear_at_response_events()` 也改为通过同一个消费入口清除 ACK/ERROR/prompt。
- 事件生产端仍直接置位 `g_at_events`，因为生产端在 AT 任务内部，不需要额外抽象。

### 41.2 保留的优先级

统一接口没有改变各状态机的判断顺序：

- prompt 命令：先看 prompt，并丢弃同时存在的 ACK；
- `AT_ACK_OK_OR_ERR`：先看 ERROR；
- 普通命令：先消费 ACK，再解析响应；
- 异常处理：ACK 优先于 ERROR。

这样既统一了消费入口，也避免为了“整齐”而改变原有行为。

### 41.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34214 RO-data=16262 RW-data=1336 ZI-data=12968`。
- 构建日志：`build_log_at_event_consumer.txt`。
- 相比统一命令启动版（Code=34310）减少约 96 bytes，RAM 不变。

### 41.4 当前边界

- `g_at_events` 仍由 AT 任务独占，ISR 不直接访问；
- 事件生产端仍直接置位；
- MQTT 恢复状态机仍留在 `esp_at.c`；
- 本轮没有改变命令表、超时值和重试节奏。

### 41.5 下一个建议

AT 命令的开始和结果消费两端已经统一。下一步可以在 `esp_at.c` 内部继续整理
“等待结果/超时判断”的重复逻辑，仍不新增文件；等 WiFi、MQTT 和周期命令都
通过同一套事务边界后，再评估 MQTT 恢复模块化。


## 42. 2026-11-10 拆分异常处理并统一超时判断

### 42.1 本轮实现

- 在 `esp_at.c` 内部新增：
  - `at_time_elapsed(start_tick, timeout_ms)`；
  - `at_command_timed_out(timeout_ms)`。
- 所有 AT 命令等待和自定义等待都使用统一超时入口。
- 原来的 `run_exception_condition()` 拆成三个内部处理函数：
  - `at_process_wifi_reconnect()`；
  - `at_process_mqtt_reply_wait()`；
  - `at_process_mqtt_downlink()`。
- `run_exception_condition()` 只保留原来的调用顺序：
  - WiFi 重连；
  - MQTT 回执等待；
  - MQTT 恢复；
  - PC 下发回执。
- MQTT 回执等待状态从函数内静态变量提升为文件内结构体
  `g_mqtt_reply_wait`，便于发送阶段和等待阶段共享。

### 42.2 为什么这样做

拆分前，一个函数同时持有：

- WiFi 断线宽限和主动重连；
- MQTT 属性回执等待；
- MQTT 恢复调用；
- PC 下发后的回执发送。

这会导致很难判断当前 AT 串口被哪一类事务占用。拆分后状态所有权明确，
并且不改变调用顺序、超时值和事件优先级。

### 42.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34246 RO-data=16262 RW-data=1336 ZI-data=12960`。
- 构建日志：`build_log_at_exception_split.txt`。
- 相比统一事件消费版（Code=34214、ZI=12968）增加约 32 bytes Code，
  ZI 减少 8 bytes。

### 42.4 当前边界

- WiFi、MQTT 回执、MQTT 恢复仍在同一个 `esp_at.c`；
- 拆分只是内部函数边界，没有改变 AT 协议流程；
- 下一步仍需先稳定 `AT_flow_task` 的编排和 MQTT 恢复接口，再考虑模块化。

### 42.5 下一个建议

继续在 `esp_at.c` 内部整理 `AT_flow_task()`：把异步事件处理、启动流程、
异常处理和周期命令调度分开，仍不新增文件，也不移动 MQTT 恢复状态机。


## 43. 2026-11-11 拆分 AT_flow_task 编排

### 43.1 本轮实现

`AT_flow_task()` 拆成以下内部函数：

- `at_report_event_drop()`：事件队列丢包日志；
- `at_process_async_events()`：WiFi 异步状态和 MQTT 断开事件；
- `at_capture_pc_downlink()`：捕获 PC 下发解析结果；
- `at_process_active_periodic()`：处理当前活动的周期命令；
- `at_process_mqtt_disconnect()`：把 MQTT 断开通知转成恢复请求；
- `at_schedule_periodic_command()`：按周期表启动下一条命令。

`AT_flow_task()` 现在只保留原有顺序：

```text
丢包日志
  -> 异步事件
  -> 启动流程未完成则执行启动流程
  -> 捕获 PC 下发
  -> 活动周期命令
  -> MQTT 断开通知
  -> 异常/恢复处理
  -> 周期命令调度
```

### 43.2 为什么这样做

原函数同时处理事件队列、启动流程、PC 下发、活动周期、MQTT 恢复和周期调度。
拆开后每一段职责单一，排查“AT 串口当前被谁占用”时可以直接定位到对应阶段。

本轮没有改变：

- 调用顺序；
- 超时值；
- ACK/ERROR/prompt 优先级；
- 周期命令启动规则；
- MQTT 恢复流程。

### 43.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34326 RO-data=16262 RW-data=1336 ZI-data=12960`。
- 构建日志：`build_log_at_flow_split.txt`。
- 相比异常处理拆分版（Code=34246）增加约 80 bytes Code，RAM 不变。

### 43.4 当前边界

- 所有新函数仍是 `esp_at.c` 内部静态函数；
- 未新增文件；
- `run_mqtt_recovery()` 仍留在 `esp_at.c`；
- AT 事务开始、事件消费、超时判断和任务编排现在已分层。

### 43.5 下一个建议

下一步可以在 `esp_at.c` 内部整理 MQTT 恢复状态机与 WiFi/AT 传输之间的接口，
先明确“恢复状态机需要哪些 AT 操作”，再决定是否值得拆到独立模块。


## 44. 2026-11-11 统一 AT 命令时间基准

### 44.1 本轮实现

- `at_send_command()` 删除 `record_wait_start` 参数。
- 每条同步 AT 命令发送后都统一更新 `g_wait_start`。
- WiFi 重连命令不再维护 `reconnect_start`，改用 `at_command_timed_out(3000U)`。
- MQTT 属性回执不再维护 `started_at`：
  - 删除 `at_mqtt_reply_wait_t`；
  - 只保留 `g_mqtt_reply_waiting`；
  - 超时改用 `at_command_timed_out(1500U)`。
- WiFi 断线宽限仍保留 `down_since` 和 `at_time_elapsed()`：
  - 它不是 AT 命令等待；
  - 起点是 WiFi 断开，而不是命令发送。

### 44.2 设计依据

当前 `AT_flow_task()` 保证同一时刻最多一笔同步 AT 命令在等待 ACK/ERROR，
因此所有命令共用 `g_wait_start` 是成立的。这样避免了每个命令状态机各自维护
等待起点，也避免遗漏更新时间戳。

`g_wait_start` 只表示“当前 AT 命令开始时间”；WiFi 自动重连宽限属于普通
定时器，不混入该变量，避免破坏语义。

### 44.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34254 RO-data=16262 RW-data=1336 ZI-data=12944`。
- 构建日志：`build_log_single_at_timestamp.txt`。
- 相比 AT 任务编排版（Code=34326、ZI=12960）：
  Code 减少约 72 bytes，ZI 减少 16 bytes。

### 44.4 当前边界

- 单时间基准依赖“同一时刻只有一个同步 AT 命令”的约束；
- 如果以后允许并发 AT 事务，需要改为显式 `at_transaction_t` 或将等待起点传给调用方；
- MQTT 恢复状态机仍在 `esp_at.c`。

### 44.5 下一个建议

暂时停止继续拆小结构，优先评估是否真正需要 MQTT 独立模块。只有确认 AT
传输层需要多个并发事务或独立测试时，再引入事务对象；否则继续拆只会增加抽象。


## 44. 2026-11-11 统一异步事件宏与 MQTT 断开锁存

### 44.1 本轮实现

- 所有 ESP 异步事件字符串统一使用宏：
  - `ESP_EVT_MQTT_DISCONNECTED`；
  - `ESP_EVT_WIFI_CONNECTED`；
  - `ESP_EVT_WIFI_GOT_IP`；
  - `ESP_EVT_WIFI_DISCONNECT`。
- `esp_at_is_async_line()` 和 `at_process_async_events()` 都使用同一组宏。
- `g_mqtt_disc_evt` 改名为 `g_mqtt_disconnect_pending`，明确它是延迟锁存，
  而不是普通系统状态。

### 44.2 为什么不直接调用 mqtt_recovery_request()

MQTT 断开事件在 `at_process_async_events()` 中收到，但此时不能立刻启动恢复：

- 启动流程可能尚未完成；
- 当前可能有活动周期命令仍占用 AT 串口；
- `run_boot_flow()` 成功结束会调用 `mqtt_recovery_complete()`。

因此事件先锁存，等到 `AT_flow_task()` 完成启动和活动命令仲裁后，由
`at_process_mqtt_disconnect()` 在安全点调用 `mqtt_recovery_request()`。
直接调用会改变启动阶段的恢复语义，所以本轮保留延迟处理。

### 44.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34254 RO-data=16262 RW-data=1336 ZI-data=12944`。
- 构建日志：`build_log_async_event_macros.txt`。
- 与当前基线相比尺寸不变，只改善命名和事件字符串一致性。

### 44.4 当前边界

- MQTT 断开仍是单 bit 锁存，多次断开事件合并为一次恢复请求；
- WiFi 事件直接用 `system_state` 更新，不额外锁存；
- 异步事件匹配仍区分 WiFi 的完整字符串匹配和 MQTT 前缀匹配。

### 44.5 下一个建议

下一步可以让 `at_process_async_events()` 返回本轮是否出现 MQTT 断开事件，
但仍然只在 `AT_flow_task()` 的安全点触发恢复，不再新增全局状态。


## 45. 2026-11-11 MQTT 断开锁存下沉与 AT 关键日志

### 45.1 MQTT 断开锁存

- 删除文件级 `g_mqtt_disconnect_pending`。
- `at_process_async_events()` 改为返回本轮是否收到 MQTT 断开事件。
- `AT_flow_task()` 内部使用 `static uint8_t mqtt_disconnect_pending` 保存延迟事件。
- 仍然只在启动流程和活动 AT 命令结束后调用 `mqtt_recovery_request()`。
- 锁存生命周期和消费者现在都归属于同一个函数，避免文件级隐藏状态。

### 45.2 AT 接收日志

新增 `at_log_rx_line()`，所有 ESP 返回行通过异步日志队列输出：

```text
[AT RX] ...
[AT RX+] ...     /* 长行后续分块 */
```

- 单次日志队列消息上限仍为 96 B；
- 长行最多打印 4 个 72 B 分块，超过时输出 truncated；
- `+CWSTATE:` 后的 SSID 被脱敏，只保留 WiFi 状态号；
- prompt `>` 也会记录。

### 45.3 MQTT 上报/下发日志

- MQTT 上报构建成功后输出安全摘要：

```text
[MQTT TX] id=... temp=... humi=... bytes=...
```

- 不打印完整 MQTT 主题、产品/设备 ID 或凭据。
- PC 下发解析成功后输出：

```text
[MQTT RX] ota_led=...
```

### 45.4 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=34654 RO-data=16274 RW-data=1336 ZI-data=13096`。
- 构建日志：`build_log_at_logging.txt`。
- 相比上一提交增加约 400 bytes Code，ZI 增加约 152 bytes。

### 45.5 当前边界

- 日志仍然走 6 条消息的有界队列，长响应突发时可能丢弃；
- 日志不含完整 AT 命令，避免泄露 WiFi/MQTT 凭据；
- MQTT 断开锁存仍会合并多次断开通知；
- 日志内容需要在真机上确认不会明显影响 AT 响应时序。

### 45.6 下一个建议

下一步优先生成一次真机 AT/MQTT 日志样本，确认：

- `[AT RX]` 是否足够完整；
- 日志队列是否频繁丢包；
- 长 HTTP 天气响应是否截断过度；
- MQTT 上报摘要是否与实际云端数据一致。


## 46. 2026-11-11 语义化 AT/MQTT 日志

### 46.1 本轮调整

- 删除 `at_log_rx_line()` 和原始 AT 行回显。
- 日志按归属统一为三类：
  - `[AT]`：STM32 主动发送的 AT 语义动作；
  - `[ESP ACK]`：同步命令的 ESP 响应；
  - `[ESP RX]`：ESP 异步上报/MQTT 下发。
- AT 发送动作使用语义标签，不打印完整命令：
  - `ping esp`；
  - `wifi join ap`；
  - `configure ntp`；
  - `mqtt connect broker`；
  - `mqtt subscribe property`；
  - `check weather info`；
  - `publish sensor report` 等。
- ESP 响应日志包含关键结果：
  - `wifi state=...`；
  - `mqtt state=...`；
  - `mqtt connected`；
  - `ok` / `error`；
  - `time updated` / `weather updated`。
- 异步日志包含：
  - `wifi connected` / `wifi got ip` / `wifi disconnected`；
  - `mqtt disconnected`；
  - `mqtt downlink received`；
  - `ota_led=...`。
- MQTT 上报摘要仍输出 ID、温湿度值和命令长度，不打印主题/凭据。
- `g_mqtt_disconnect_pending` 已变为 `AT_flow_task()` 内部静态锁存；
  `at_process_async_events()` 通过返回值报告断开事件。

### 46.2 安全边界

- 不打印完整 `AT+CWJAP`、MQTT token、产品/设备 ID 或完整 MQTT topic；
- `+CWSTATE` 只保留 WiFi 状态号，不打印 SSID；
- MQTT 下发只打印解析后的 `ota_led`，不打印原始 topic。

### 46.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=35214 RO-data=16670 RW-data=1336 ZI-data=13096`。
- 构建日志：`build_log_semantic_logs_final.txt`。
- 相比上一提交增加约 560 bytes Code、396 bytes RO-data，RAM 不变。
- 额外 RO-data 主要来自语义日志字符串。

### 46.4 当前边界

- 日志仍使用 6 条消息的有界异步队列；
- 高频日志可能被丢弃，但不会阻塞 AT 任务；
- 语义标签依赖命令表索引，后续增删命令时必须同步更新标签映射。

### 46.5 下一个建议

先抓取一次完整真机日志，检查：

- WiFi 连接/重连的 `[AT]`、`[ESP ACK]`、`[ESP RX]` 是否能串成完整流程；
- MQTT 查询/订阅/重建/上报/下发日志是否可读；
- 日志队列是否出现明显丢包；
- 语义标签是否覆盖所有新增命令。


## 47. 2026-11-11 ST7789 MQTT 状态指示

### 47.1 本轮实现

- ST7789 顶栏新增 MQTT 状态文字：
  - `MQTT ON`：绿色；
  - `MQTT OFF`：红色。
- 显示位置：
  - `MQTT_STATUS_X=72`；
  - `MQTT_STATUS_Y=16`；
  - 位于 WiFi 图标右侧、顶部天气左侧。
- `st7789_task` 读取 `system_state_get_mqtt_ready()`：
  - 仅状态变化时重绘，避免每秒重复写同一区域。
- `esp_at.c` 新增 `esp_at_set_mqtt_ready()`：
  - 调用 `system_state_set_mqtt_ready()`；
  - 状态变化时设置 `APP_EVT_TFT_DIRTY`，使显示立即刷新。
- 未新增文件或图片资源，复用 `font_8x16`。

### 47.2 数据流

```text
esp_at.c
  -> esp_at_set_mqtt_ready()
  -> system_state_set_mqtt_ready()
  -> 状态变化时 APP_EVT_TFT_DIRTY

st7789_task
  -> system_state_get_mqtt_ready()
  -> 只在变化时绘制 MQTT ON/OFF
```

### 47.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=35338 RO-data=16674 RW-data=1340 ZI-data=13100`。
- 构建日志：`build_log_mqtt_indicator.txt`。
- 相比上一提交增加约 124 bytes Code、4 bytes RO/RW/ZI。

### 47.4 当前边界

- MQTT 状态只表示 `system_state` 中的 ready 标志，不代表此时正在上报；
- 状态文字依赖顶栏布局，后续改版需要同步坐标；
- 未做真机视觉确认，重点检查文字是否与 WiFi 图标/顶部天气重叠。

### 47.5 下一个建议

真机确认 `MQTT ON/OFF` 的显示位置和颜色后，下一步可考虑：
- 给 WiFi 和 MQTT 状态增加统一的状态区；
- 或在 MQTT OFF 时增加短暂的重连提示动画。


## 48. 2026-11-11 日志队列丢包可见

### 48.1 本轮实现

- 在 `moniter_task` 每秒检查一次 `log_drop_count()`。
- 丢包计数变化时输出：

```text
[LOG] dropped=<本次新增> total=<累计>
```

- 使用已有 `log_drop_count()`，不新增文件和模块。
- 报告只在计数变化时输出，避免每秒刷屏。

### 48.2 为什么这样做

语义日志已经是 WiFi/MQTT/AT 调试的主要证据。日志队列使用非阻塞发送，
队列满时会静默丢弃；如果没有丢包上报，缺失日志可能被误判为事件没有发生。
现在丢包会在监控周期中显式暴露。

### 48.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=35402 RO-data=16690 RW-data=1340 ZI-data=13148`。
- 构建日志：`build_log_drop_monitor.txt`。
- 相比 MQTT 状态指示版（Code=35338、ZI=13100）增加约 64 bytes Code，
  ZI 增加约 48 bytes。

### 48.4 当前边界

- 丢包报告本身也走日志队列，极端满载时报告也可能被延迟或丢弃；
- 计数变化才打印，稳态不会重复提示；
- 下一步需要在真机高频日志场景下确认报告是否及时出现。


## 49. 2026-11-11 启动期日志丢包优化

### 49.1 真机现象

启动阶段出现一次：

```text
[LOG] dropped=11 total=11
```

后续周期日志不再丢包，问题集中在启动命令连续切换时的日志突发。

### 49.2 本轮调整

- 删除重复日志：
  - 删除 `[boot]step:n`；
  - 删除 `[periodic]active_idx:n`；
  - 删除 MQTT 上报摘要后的第二次裸输出；
  - 删除旧的 `[MQTT_rec]mqtt disconnect`。
- 日志队列从 6 条 x 96 B 调整为 8 条 x 72 B：
  - 语义日志都较短；
  - 队列存储占用基本不变；
  - 多两个缓冲槽，降低启动突发时的丢包概率。
- 保留 `[LOG] dropped=... total=...` 监控。

### 49.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=35282 RO-data=16650 RW-data=1340 ZI-data=13100`。
- 构建日志：`build_log_log_burst_fix.txt`。
- 相比 MQTT 指示版（Code=35338、RO=16674）减少约 56 bytes Code、24 bytes RO-data。

### 49.4 当前边界

- 8 条队列仍然是有限缓冲，极端高频日志仍可能丢包；
- 本轮尚未再次抓取启动日志，需要确认是否彻底消除启动期 11 条丢包；
- 若仍丢包，优先继续削减启动日志或提高 logger_task 优先级，不盲目扩大队列占用 RAM。

### 49.5 下一个建议

重新上电抓一次完整启动日志，确认：

- `[LOG] dropped` 不再出现；
- 启动阶段 `[AT]` / `[ESP ACK]` / `[ESP RX]` 顺序完整；
- 队列容量调整没有导致日志截断。


## 50. 2026-11-11 logger_task 优先级修正

### 50.1 真机现象

日志队列调整为 8 条 x 72 B 后，启动阶段仍偶尔出现：

```text
[LOG] dropped=3 total=3
```

把 `logger_task` 优先级从 1 改为 2 后，启动阶段不再丢日志。

### 50.2 原因

启动阶段 AT 任务连续推进命令，短时间内产生多条 `[AT]` / `[ESP ACK]` 日志。
`logger_task` 优先级 1 时，经常要等到所有更高优先级任务都让出 CPU 才执行，
队列在真正排空前就填满。

提升到 2 后：

- 仍低于 AT(4)、按键(4)、显示(3)、DHT11(5)；
- 高于 LED(1) 和监控任务(0)；
- AT 任务等待 ACK 时，logger_task 有更多机会及时发送日志。

因此没有扩大队列 RAM，也消除了启动丢包。

### 50.3 当前配置

```text
logger_task priority = 2
LOG_QUEUE_LENGTH = 8
LOG_MESSAGE_MAX = 72
```

### 50.4 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 构建日志：`build_log_logger_priority.txt`。
- 当前任务优先级：
  - DHT11 5；
  - AT 4；
  - key 4；
  - OLED/TFT 3；
  - logger 2；
  - LED 1；
  - monitor 0。

### 50.5 当前边界

- logger 优先级 2 仍不会抢占 AT/显示任务，只在它们阻塞时运行；
- 这是调度优先级的修正，不是队列扩容；
- 后续若日志量继续增加，应先确认 `[LOG] dropped` 是否再次出现。


## 51. 2026-11-11 构建日志忽略规则

- `.gitignore` 增加 `build_log*.txt`。
- 现有构建日志保留在本地磁盘，不删除。
- 后续 `git status` 不再显示这些构建产物，减少误暂存和 diff 噪声。
- `Start/core_cm3.h` 和 `project.uvprojx` 的本地修改继续保持未提交状态。


## 52. 2026-11-11 esp_mqtt 边界设计

- 新增设计文档：
  `docs/superpowers/specs/2026-11-11-esp-mqtt-boundary-design.md`。
- 设计结论：
  - 不只搬 `run_mqtt_recovery()`，而是把 MQTT 命令表、恢复状态机、上报和下发作为
    一个 MQTT 域整体迁移；
  - `esp_at.c` 保留 AT 事务、WiFi、响应缓冲和启动编排；
  - 第一阶段只计划新增 `bsp/esp_mqtt.c/h` 一对文件；
  - MQTT 模块不得直接访问 `g_at_events`、`g_at_response`、`g_wait_start`。
- 当前只是设计，尚未开始迁移实现。


## 53. 2026-11-11 AT 事务接口正式化

### 53.1 本轮实现

- `bsp/esp_at.h` 新增 AT 事务类型和接口：
  - `at_tx_event_t`；
  - `at_tx_start()`；
  - `at_tx_take_event()`；
  - `at_tx_timed_out()`；
  - `at_tx_response()`。
- 原有发送入口改为 `at_tx_start()`，保留语义日志标签。
- 内部事件消费者继续使用私有 `at_take_event()`，公开接口只暴露结果类型。
- 外部模块不再需要直接访问：
  - `g_at_events`；
  - `g_at_response`；
  - `g_wait_start`。
- 本阶段没有创建 `esp_mqtt.c/h`。

### 53.2 边界

```text
esp_at.c
  -> AT 事务发送/事件消费/超时/响应

未来 esp_mqtt.c
  -> 只依赖 at_tx_* 接口
```

### 53.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=35286 RO-data=16646 RW-data=1340 ZI-data=13100`。
- 构建日志：`build_log_at_tx_interface.txt`。

### 53.4 下一步

进入 `esp_mqtt` 迁移第 2 步：新增 `bsp/esp_mqtt.c/h`，先迁移 MQTT 命令表、
恢复状态和重试计数；AT 事务接口保持只读依赖。


## 54. 2026-11-11 esp_mqtt 模块迁移

### 54.1 本轮实现

- 新增 `bsp/esp_mqtt.c/h`。
- 迁移 MQTT 命令表：
  - MQTT cleanup；
  - MQTT user config；
  - token prompt；
  - token；
  - broker connect；
  - subscribe。
- 迁移 MQTT 启动配置流程：
  - `esp_at.c` 完成 WiFi/时间命令后调用 `esp_mqtt_boot_poll()`；
  - MQTT 初始化完成后由 MQTT 模块设置 `mqtt_ready`。
- 迁移 MQTT 恢复状态机：
  - query/rebuild 状态；
  - 重试计数；
  - 自动重连宽限；
  - 重建退避。
- `esp_at.c` 通过 `esp_mqtt_request_recovery()` 和 `esp_mqtt_poll()` 与 MQTT 模块交互。
- MQTT 模块不直接访问 `g_at_events`、`g_at_response`、`g_wait_start`。

### 54.2 数据流

```text
esp_at.c
  -> AT 事务和 WiFi/时间启动
  -> esp_mqtt_boot_poll()
  -> esp_mqtt_poll()

esp_mqtt.c
  -> at_tx_* 发送和领取 AT 结果
  -> system_state_set_mqtt_ready()
  -> APP_EVT_TFT_DIRTY
```

### 54.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=35638 RO-data=16650 RW-data=1340 ZI-data=13108`。
- 构建日志：`build_log_esp_mqtt_module.txt`。

### 54.4 当前边界

- MQTT 上报构建、MQTT 下行解析和属性回执仍留在 `esp_at.c`；
- WiFi 控制仍在 `esp_at.c`；
- MQTT 启动和恢复两个状态机目前共享 `esp_mqtt.c` 内部命令表；
- 尚未做真机回归，重点验证启动 MQTT 配置、断线恢复、查询/订阅/重建和日志顺序。

### 54.5 下一个建议

进入第 3 步：迁移 MQTT 上报构建、下行解析和属性回执，继续不把 AT 内部变量暴露给 MQTT 模块。


## 55. 2026-11-12 修复 LED 任务日志栈溢出

### 55.1 现场与根因

- PC 通过 MQTT 下发 OTA_LED=1；
- LED 已点亮，但没有输出 `OTA_LED_on`；
- `vApplicationStackOverflowHook()` 的 `pcTaskName` 为 `led_task`；
- 栈溢出 hook 停住后不再喂狗，IWDG 约 10 秒后复位；
- `[wd] reset by iwdg` 是复位来源证据；
- `watch_dog_init()` 在检测并打印 IWDG 标志后立即调用 `RCC_ClearFlag()`，
  因此启动完成后直接看 `RCC_CSR` 看不到 IWDGRSTF 是正常的。

确认过程：

- 注释掉 LED 分支的 `usart_print("OTA_LED_on\n")` 后不再溢出；
- 单步确认死在 `led_task -> usart_print -> xQueueGenericSend`；
- `led_task` 仅分配 64 words；
- 原 `usart_print()` 在调用者栈上声明 `log_message_t message`（约 74 B），
  反汇编显示该函数约有 104 B 栈帧，再叠加 `xQueueGenericSend` 调用帧。

因此不是递归，也不是 MQTT 解析问题，而是 LED 任务第一次执行日志分支时栈被压穿。

### 55.2 修复

- 在 `app/log_service.c` 增加服务内部静态 `g_log_staging`；
- `usart_print()` 不再在调用者栈上分配 `log_message_t`；
- 使用临界区串行化 staging buffer 的复制和入队；
- 日志仍通过原来的 8 x 72 B 有界队列发送；
- 修复后 `usart_print()` 反汇编只剩寄存器压栈，没有原来的 `SUB sp,#0x50` 大栈帧。

### 55.3 边界

- `usart_print()` 现在必须在任务或初始化上下文调用，不能从 ISR 调用；
- 静态 staging buffer 占用约 74 B RAM，ZI 增加；
- 日志队列满时仍会丢弃并报告 `[LOG] dropped=...`；
- 需要真机验证 MQTT 下发 OTA_LED 时不再进入 overflow hook，并确认 LED 日志正常输出。

### 55.4 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning。
- 当前 Program Size：
  `Code=35650 RO-data=16654 RW-data=1340 ZI-data=13180`。
- 构建日志：`build_log_log_stack_fix.txt`。

### 55.5 下一个建议

真机复测 MQTT 下发 OTA_LED 路径，重点确认：

- `led_task` 不再触发 `vApplicationStackOverflowHook`；
- `OTA_LED_on` / `OTA_LED_0ff` 能正常输出；
- `[LOG]` 丢包计数保持稳定；
- 在相同 OTA_LED 路径下，`led_task` 栈高水位保持为正且不继续下降。


## 56. 2026-11-12 栈高水位单位与当前状态补充

### 56.1 高水位单位

`uxTaskGetStackHighWaterMark()` 返回的是剩余 **words**，不是 bytes。

当前 Cortex-M3 上：

```text
1 word = 4 bytes
30 words 剩余 = 120 bytes 剩余
```

这表示任务栈最深时仍有约 120 bytes，不是“省了 120 bytes”。

`led_task` 分配栈为：

```text
64 words = 256 bytes
```

若高水位显示 30 words，则历史峰值使用约：

```text
64 - 30 = 34 words = 136 bytes
```

### 56.2 74 B 结构体与反汇编差值

修复前的 `log_message_t` 大小约：

```text
uint16_t length + char text[72] = 74 bytes
```

但编译器为 `usart_print()` 生成的栈帧是：

```text
PUSH {r4-r8,lr}      24 bytes
SUB sp, sp, #0x50    80 bytes
合计约 104 bytes
```

修复后反汇编只剩：

```text
PUSH {r4-r8,lr}      24 bytes
```

也就是主要省掉了约 80 bytes 的调用者任务栈，而不是结构体大小的 74 bytes；
`xQueueGenericSend()` 自身的调用栈仍存在。

高水位 36 和 30 的差异也不能直接解释为“省了 120 bytes”：

- 36/30 都是剩余 words；
- 两次测量必须来自完全相同的 OTA_LED 路径才有可比性；
- 旧值可能来自未执行日志分支的正常路径，不能代表修复前日志路径的峰值。

### 56.3 静态内存变化

- `g_log_staging` 位于 `app/log_service.c` 的 `.bss`；
- map 记录大小约 74 bytes；
- 这部分 RAM 从调用者任务栈转移到了日志服务静态内存；
- 因此 ZI-data 会增加，但 `led_task` 不再承担 74/80 bytes 的日志消息栈帧。

### 56.4 RCC_CSR 标志

`Hardware/watch_dog.c` 在启动时：

1. 检测 `RCC_FLAG_IWDGRST`；
2. 打印 `[wd] reset by iwdg`；
3. 调用 `RCC_ClearFlag()`。

所以启动完成后直接查看 `RCC->CSR`，IWDGRSTF 已经为 0 是正常的；
`[wd] reset by iwdg` 日志才是复位来源的现场证据。

### 56.5 当前构建与工作区

- 提交：`652a62a fix: 修复日志入队导致的 LED 栈溢出`；
- Program Size：
  `Code=35650 RO-data=16654 RW-data=1340 ZI-data=13180`；
- 当前未提交本地文件仍为：
  - `Start/core_cm3.h`；
  - `project.uvprojx`。

## 57. 2026-11-12 真机验证通过并完成 esp_mqtt 上报/下行迁移

### 57.1 真机验证收尾

- 用户确认 §55.5 的 OTA_LED 真机复测通过；
- LED 栈溢出修复不再处于“等待真机验证”状态；
- 本次未回填具体日志内容或栈高水位数值，后续如需形成完整证据链应补记。

### 57.2 本轮实现

- `bsp/esp_mqtt.c` 接管 MQTT 上报构建：
  - 上报消息 ID；
  - 传感器快照读取和数值范围检查；
  - OneNET 属性上报 AT 命令构建；
  - 上报命令缓冲。
- `bsp/esp_mqtt.c` 接管 MQTT 下行和属性回执：
  - 下行行缓冲；
  - 属性 `id` / `OTA_LED` 解析；
  - `system_state_set_ota_led()` 更新；
  - 属性回执命令构建、ACK 等待、错误和超时处理。
- `bsp/esp_at.c` 只保留：
  - AT 行组装；
  - 识别 `+MQTTSUBRECV`；
  - 调用 `esp_mqtt_on_downlink()` 把完整行交给 MQTT 模块。
- `esp_mqtt_poll()` 现在按“回执等待 -> 恢复状态机 -> 回执发送”的顺序推进，
  保持原任务调度边界。
- MQTT 模块仍未直接访问 `g_at_events`、`g_at_response`、`g_wait_start`。

### 57.3 当前边界

- 只缓存一笔待回执下行；上一笔未完成时，新下行记录
  `mqtt downlink busy` 并丢弃，避免覆盖原 `id`；
- 属性回执超时仍为 1500 ms，失败后请求 MQTT 恢复；
- 属性解析仍按当前 OneNET 报文中的 `"id":"..."` 和 `"OTA_LED":n` 格式；
- 未引入动态内存，新增缓冲均为静态 `ZI`；
- 第三阶段代码尚未做真机回归。

### 57.4 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning；
- 当前 Program Size：
  `Code=35610 RO-data=16722 RW-data=1340 ZI-data=12844`；
- 构建日志：`Objects/project.build_log.htm`。

### 57.5 下一个建议

真机回归第三阶段改造，重点确认：

- 冷启动后 MQTT 启动配置和订阅正常；
- 周期温湿度上报格式与 OneNET 接收正常；
- PC 下发 `OTA_LED=1/0` 时 LED、日志和属性回执均正常；
- 属性回执 ACK 未触发错误恢复；
- WiFi 断线重连和 MQTT 查询/订阅/重建仍正常；
- `[LOG] dropped`、看门狗和任务栈高水位稳定。

## 58. 2026-11-12 修复按键诊断突发导致日志丢包

### 58.1 真机现象

- 正常业务和 MQTT 回归无问题；
- 只有按键触发运行时诊断时出现一次：
  `[LOG] dropped=11 total=11`。

### 58.2 根因

一次诊断输出共 19 条日志：

- 栈水位标题 1 条；
- 8 个任务水位 8 条；
- CPU 占用标题 1 条；
- 8 个任务 + idle 的 CPU 占用 9 条。

日志队列只有 8 个槽位，`key_task` 优先级为 4，`logger_task` 优先级为 2；
诊断函数连续调用非阻塞 `usart_print()`，前 8 条入队后队列立即满，
剩余 11 条被丢弃。`dropped=11` 与日志条数精确吻合。

### 58.3 修复

- `app/log_service.c/h` 新增 `usart_print_wait(string, timeout_ms)`：
  - 队列满时 `vTaskDelay(1)` 让出 CPU；
  - 等 `logger_task` 排空后再重试；
  - 超过 20 ms 仍无法入队时才增加丢包计数；
  - 共享 staging buffer 的复制和入队仍在同一临界区内完成。
- 仅诊断路径改用有界等待：
  - `debug_action.c` 的两条标题；
  - `main.c` 的 8 条任务栈水位；
  - `rt_time_stats.c` 的 CPU 占用行。
- 普通业务日志仍使用非阻塞 `usart_print()`，不改变正常运行时的实时性。

### 58.4 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning；
- 当前 Program Size：
  `Code=35764 RO-data=16712 RW-data=1340 ZI-data=12844`；
- 构建日志：`Objects/project.build_log.htm`。

### 58.5 下一个建议

重新烧录后连续触发多次按键诊断，确认：

- 栈水位和 CPU 占用信息完整输出；
- `[LOG] dropped` 不再增加；
- `key_task` 和 `logger_task` 栈高水位保持稳定；
- MQTT 周期上报和下行回执不受诊断等待影响。

### 58.6 真机结论与未初始化退化路径简化

- 用户真机连续触发按键诊断，确认日志不再丢失，水位和 CPU 占用信息完整；
- 用户删除了 `usart_print()` / `usart_print_wait()` 在日志队列未创建时
  直接调用 `usart_send_string()` 的阻塞退化路径；
- 当前初始化顺序为 `board_init() -> log_service_init()`，且队列创建失败会由
  `configASSERT()` 拦截，后续任务才开始调用日志接口，因此该退化路径不是必需；
- 删除后构建：0 Error、0 Warning；
- 当前 Program Size：
  `Code=35744 RO-data=16716 RW-data=1340 ZI-data=12844`；
- 构建日志：`Objects/project.build_log.htm`。

## 59. 2026-11-12 统一有界字符串格式化

### 59.1 本轮实现

- 将以下文件中的 `sprintf()` 替换为 `snprintf(..., sizeof(buffer), ...)`：
  - `Hardware/OLED.c`
  - `User/main.c`
  - `app/mloop.c`
  - `bsp/esp_at.c`
  - `bsp/rt_time_stats.c`
- 保持原有格式字符串和输出内容不变，只增加目标缓冲区长度限制。

### 59.2 为什么这样做

- 工程使用 `snprintf()` 的主要目的是防止格式输出超过目标缓冲区；
- 不能把 `snprintf()` 当成性能优化：由于多了长度参数和截断检查，
  它通常不会比 `sprintf()` 更快，个别实现甚至更慢；
- 这里接受额外开销，是为了换取明确的内存安全边界。

### 59.3 验证与边界

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning；
- 当前 Program Size：
  `Code=35744 RO-data=16716 RW-data=1340 ZI-data=12844`；
- 构建日志：`Objects/project.build_log.htm`；
- `Start/core_cm3.h` 和 `project.uvprojx` 仍作为独立工具链/工程配置修改保留，
  未混入本轮字符串格式化提交。

## 60. 2026-11-12 抽出 esp_wifi 模块

### 60.1 本轮实现

- 新增 `bsp/esp_wifi.c/h`；
- 迁移 `AT+CWSTATE?` 响应解析、WiFi 状态更新和状态变化事件到
  `esp_wifi_parse_state()`；
- 迁移 WiFi 异步事件处理到 `esp_wifi_on_async_event()`：
  - `WIFI CONNECTED`；
  - `WIFI GOT IP`；
  - `WIFI DISCONNECT`；
- 迁移 WiFi 主动重连状态机到 `esp_wifi_poll()`：
  - 断线宽限 20 s；
  - 主动发送 `AT+CWJAP`；
  - 3 s ACK/ERROR/超时处理；
- `esp_at.c` 现在只负责：
  - AT 行组装和异步行分类；
  - AT 事务接口；
  - 启动流程；
  - 周期命令调度；
  - WiFi 重连优先于 MQTT 恢复的异常处理顺序。

### 60.2 边界

- `esp_wifi.c` 不直接访问 `g_at_events`、`g_at_response`、`g_wait_start`；
- WiFi 启动命令仍留在 `esp_at.c` 的启动表中；
- 主动重连命令由 `esp_wifi.c` 持有，与启动表中的参数保持一致；
- 模块没有引入动态内存，统计状态仍是静态变量；
- 代码尚未做真机回归。

### 60.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning；
- 当前 Program Size：
  `Code=35932 RO-data=16740 RW-data=1340 ZI-data=12844`；
- 构建日志：`Objects/project.build_log.htm`。

### 60.4 下一个建议

真机回归时重点确认：

- 冷启动后 WiFi 正常连接并显示 IP 状态；
- 断开路由器后 ESP 自动重连，20 s 宽限后 STM32 主动重连；
- 重连成功、失败和超时日志顺序不变；
- WiFi 恢复后 MQTT 查询/订阅/重建正常；
- 按诊断键时 `[LOG] dropped` 不再增加；
- 各任务栈高水位和堆余量稳定。

### 60.5 真机回归结论

- 用户确认 WiFi 模块拆分后的真机回归通过；
- 冷启动连接、断线重连、WiFi 恢复后的 MQTT 查询/订阅/重建均正常；
- 按键诊断打印水位时日志不再丢失；
- `esp_wifi` 阶段代码不再是“尚未真机验证”状态。

## 61. 2026-11-12 固化 ArmClang V6.7 构建基线

### 61.1 本轮实现

- 提交 `Start/core_cm3.h` 的 AC6 兼容修改：
  - 为 `__ARMCC_VERSION >= 6010000` 定义 `__ASM` / `__INLINE`；
  - 让 CMSIS intrinsic 分支同时覆盖 ArmClang 6；
- 固化 `project.uvprojx` 的当前工程配置：
  - `Target_AC6` 使用 `V6.7`；
  - 保留 `image.c/h`、字体和天气图标的当前文件顺序；
  - 保留当前 Keil 生成的工程元数据。

### 61.2 为什么这样做

- 当前通过真机验证的固件就是用 ArmClang V6.7 构建的；
- 如果继续把工程文件留在未提交状态，后续 diff 会混入工具链噪声，
  其他人也无法确定应使用 V6.23 还是 V6.7；
- `Start/core_cm3.h` 的 AC6 兼容分支是 V6.7 正常编译的必要条件，
  不应继续作为隐藏的本地修改。

### 61.3 当前基线

- 编译器：ArmClang V6.7（AC6）；
- Target：`Target_AC6`；
- 最新构建：0 Error、0 Warning；
- Program Size：
  `Code=35932 RO-data=16740 RW-data=1340 ZI-data=12844`；
- 构建日志：`Objects/project.build_log.htm`。

## 62. 2026-11-12 AT 层移除 MQTT 事件字符串识别

### 62.1 本轮实现

- 将 `+MQTTDISCONNECTED` 的定义和识别从 `esp_at.c` 移到 `esp_mqtt.c`；
- 将 `+MQTTSUBRECV` 的识别和下行分发从 `esp_at.c` 移到
  `esp_mqtt_on_line()`；
- `esp_at.c` 的异步事件处理现在只调用：
  - `esp_wifi_on_async_event()`；
  - `esp_mqtt_on_async_event()`；
- `esp_at.c` 的异步行分类只调用：
  - `esp_wifi_is_async_line()`；
  - `esp_mqtt_is_async_line()`；
- `esp_at.c` 不再包含 MQTT 事件字符串或下行前缀。

### 62.2 当前边界

- WiFi/MQTT 事件字符串和业务状态已归属各自模块；
- `esp_at.c` 仍保留启动命令表、周期命令表和通用的
  `AT_ACK_WIFI_STATE` / `AT_ACK_MQTT_CONNECT` 事务类型；
- 如果要把 AT 做成严格的“纯传输层”，下一步需要把 WiFi 启动/周期查询和
  MQTT 连接 ACK 的语义解析进一步迁入对应模块；
- 本轮不改变启动顺序、周期、超时和重试参数。

### 62.3 构建验证

- 使用 `UV4 -b` 构建 `Target_AC6`：0 Error、0 Warning；
- 当前 Program Size：
  `Code=35928 RO-data=16756 RW-data=1340 ZI-data=12844`；
- 构建日志：`Objects/project.build_log.htm`。
