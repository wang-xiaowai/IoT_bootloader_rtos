# Wi-Fi 主动重连 ACK 设计

## 目标

系统完成启动流程后，每 3 秒查询一次 Wi-Fi 状态。查询确认 ESP 没有正在连接时主动发送入网命令，并保证查询响应和重连响应分别由正确的阶段消费。热点持续不可用时不做递增退避，每次重连失败或超时后固定等待 3 秒，再次查询并按状态决定是否发起重连。

本次只修改 `bsp/esp_at.c` 中与 Wi-Fi 周期查询和主动重连有关的逻辑，不重构 USART 接收层、MQTT 恢复状态机或其他外设任务。

## 当前问题

当前周期表把 Wi-Fi 查询 ACK 改成了 `AT_ACK_WIFI_STATE_OK`，它既接受 `+CWSTATE:`，也接受普通 `OK`。查询发现断网后，代码直接发送入网命令，但仍保留原来的 `active_idx`、查询超时起点和查询超时时间。

入网命令返回 `OK` 时，全局 Wi-Fi 状态仍是断网状态，因此代码会再次进入断网分支并重复发送入网命令。与此同时，等待计时仍属于先前的查询命令，最终会出现 ACK 错配、下一条日志超时，以及热点长期不可用时错误和超时交替出现。

## 设计

不新增独立的 Wi-Fi 恢复状态机，只增加一位 `g_wifi_join_waiting` 标志，表示周期项当前正等待 MCU 主动发送的入网命令响应。`g_wifi_sate` 继续保存 ESP 查询返回的真实状态，避免把“ESP 后台正在连接”和“MCU 正在等待手动入网 ACK”混为一谈。

### 查询阶段

1. Wi-Fi 周期项仍使用只负责解析查询响应的 `AT_ACK_WIFI_STATE`。
2. 收到 `+CWSTATE:` 后更新全局 `g_wifi_sate`。
3. 如果状态为已连接，正常完成周期项；如果 MQTT 尚未就绪，则请求 MQTT 恢复。
4. 如果状态为 `WIFI_STATE_CONNECTING`，说明 ESP 已经在后台连接：本轮只完成查询并保持 MQTT 未就绪，不重复发送入网命令，避免重新启动或干扰正在进行的连接。
5. 如果状态为 `WIFI_STATE_NONE`、`WIFI_STATE_NO_IP` 或 `WIFI_STATE_DISCONNECT`：
   - 请求 MQTT 恢复，使 MQTT 立即标记为未就绪；其恢复流程会等待 Wi-Fi 重新连接；
   - 设置 `g_wifi_join_waiting`，明确后续响应属于 MCU 主动发送的入网命令；
   - 清除已经消费完毕的普通 ACK/ERROR 标志；
   - 发送启动表中已有的 Wi-Fi 入网命令，避免复制敏感配置；
   - 重新记录 `g_wait_start`，然后保持 `active_idx` 为 Wi-Fi 周期项并返回。

### 重连阶段

当 `active_idx` 是 Wi-Fi 周期项且 `g_wifi_join_waiting` 已设置时，不再按周期表的查询 ACK 解析，而是：

1. 使用 `AT_ACK_OK` 消费入网命令的成功响应。
2. 成功后清除等待标志，把状态设置为 `WIFI_STATE_CONNECTED`，更新周期时间并释放 `active_idx`；MQTT 恢复流程随后可以查询并恢复 MQTT。
3. 收到 `ERROR` 时清除等待标志，把状态设置为 `WIFI_STATE_DISCONNECT`，更新周期时间并释放 `active_idx`。
4. 使用启动表中 Wi-Fi 入网步骤的 8 秒超时时间，而不是查询命令的 2 秒超时。超时后的处理与 `ERROR` 相同。
5. 失败或超时后，Wi-Fi 周期项从完成时刻重新计时，固定 3 秒后再次查询；只有 ESP 没有处于连接中或已连接状态时才再次主动发送入网命令。

## ACK 约束

- `AT_ACK_WIFI_STATE` 只解析 `+CWSTATE:` 并更新全局 Wi-Fi 状态。
- `AT_ACK_OK` 只在 `g_wifi_join_waiting` 明确表示当前正在等待入网命令响应时消费其 `OK`。
- 删除 `AT_ACK_WIFI_STATE_OK`，不允许同一种 ACK 类型同时表示查询完成和重连完成。
- 每次只允许一条 AT 命令处于等待响应状态；等待入网命令时不调度其他周期命令或 MQTT 恢复命令。

## 中文注释

在新增的阶段标志、状态判断、重置超时起点、选择入网命令超时时间和失败后重新计时的位置添加必要中文注释。注释重点说明为什么查询 ACK 与重连 ACK 必须分阶段消费，以及为什么不能用 `WIFI_STATE_CONNECTING` 同时表示两种连接来源，不逐行翻译代码。

## 可读日志

撤销为 32 KiB Flash 限制设计的数字压缩日志，不再输出 `flow/step/ack` 数字组合。所有主动发送的 AT 命令使用脱敏名称记录，不打印包含 Wi-Fi 密码、MQTT 认证内容、Token、服务器或 API 密钥的原始命令。

日志至少包含：

- 发送：时间戳、脱敏命令名、期望 ACK 和超时时间；
- 成功：命令名、收到的 ACK 类型和耗时；
- 查询结果：Wi-Fi 或 MQTT 的可读状态名；
- 失败：命令名、`ERROR` 或 `TIMEOUT`、耗时，以及能够安全解析的错误详情；
- Wi-Fi 入网错误：只提取并解释 `+CWJAP:<code>`，不回显完整 RX 缓冲区，避免命令回显泄露网络配置。

示例格式：

```text
[AT][12340ms] SEND  cmd=CWSTATE? expect=CWSTATE timeout=2000ms
[AT][12362ms] ACK   cmd=CWSTATE? state=CONNECTING elapsed=22ms
[AT][15410ms] SEND  cmd=CWJAP expect=OK timeout=8000ms
[AT][18320ms] ERROR cmd=CWJAP detail=NO_AP_FOUND elapsed=2910ms
```

实现上使用静态脱敏命令名和 ACK 名称，不直接把命令字符串传给 `printf`。启动流程、周期查询、Wi-Fi 重连、MQTT 下行回执和 MQTT 恢复流程都使用同一套可读日志接口，避免不同流程再次出现数字含义不一致。

## 验证

1. 正常联网时，Wi-Fi 查询仍能更新全局状态，不发送额外入网命令。
2. 断开热点后，确认查询发现断网，随后只发送一次入网命令。
3. 查询返回 `CONNECTING` 时，确认不会重复发送入网命令；后续仍每 3 秒查询状态。
4. 入网成功时，确认其 `OK` 被重连阶段消费，不会再次发送入网命令，也不会产生紧随其后的查询超时。
5. 热点持续关闭时，确认每轮只出现一次明确的入网失败或超时，并在完成后固定等待 3 秒再查询和按状态重连，不再在错配的超时与错误之间跳转。
6. 检查日志能直接看出发送命令、期望 ACK、实际结果、耗时和安全的错误详情，同时不包含敏感配置。
7. 热点恢复后，确认 Wi-Fi 状态变为已连接，并继续现有 MQTT 状态查询和恢复流程。
8. 使用 `Target_AC6` 重新构建，确认 ArmClang 6.23、0 error、0 warning，并在真机日志中验证上述时序。

## 暂不包含

- USART RX 环形缓冲、消息队列或通用 AT 事务管理器。
- 基于 ESP 异步 `WIFI DISCONNECT` 消息立即触发重连。
- Wi-Fi 递增退避或其他重试周期。
- 修改 MQTT 已有的分级恢复策略。
