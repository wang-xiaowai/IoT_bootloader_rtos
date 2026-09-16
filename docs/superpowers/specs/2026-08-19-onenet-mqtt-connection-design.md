# OneNET MQTT 连接阶段设计

日期：2026-08-19

## 目标

在不改变现有天气、时间和显示功能的前提下，让 ESP-AT 使用 OneNET 的长 Token 完成 MQTT 配置并连接服务器。本阶段只验证设备上线，不实现温湿度发布。

## 已确认的问题

1. `AT+MQTTUSERCFG` 的空密码参数缺少双引号，命令会返回 `ERROR`。
2. OneNET Token 超过 `AT+MQTTUSERCFG` 的 64 字节密码限制，必须改用 `AT+MQTTLONGPASSWORD`。
3. 长密码命令先返回普通响应，再给出单字符提示符 `>`；现有串口接收逻辑不能可靠识别该提示符。
4. 当前启动流程在写入 Token 后结束，尚未发送 MQTT 连接命令。

## 数据流

1. Wi-Fi 和 SNTP 配置完成。
2. 发送 `AT+MQTTCLEAN=0` 清除 ESP 未断电时残留的 MQTT 会话；返回 `OK` 或 `ERROR` 都允许继续，超时则重试。
3. 发送 `AT+MQTTUSERCFG`，Client ID 使用设备名称，Username 使用产品 ID，Password 留空。
4. 发送 `AT+MQTTLONGPASSWORD=0,<token_length>`。
5. USART2 收到单字符 `>` 时设置独立提示标志，不依赖 CRLF。
6. 启动状态机检测提示标志后发送 Token 原始字符串，不追加 CRLF。
7. 收到最终 `OK` 后发送 `AT+MQTTCONN`，使用 OneNET 明文 MQTT 服务和自动重连。
8. 收到连接成功响应后结束启动流程，`boot_done` 置位。

## 状态与错误处理

- 普通 `OK`、`ERROR` 和 `>` 分别使用独立标志，避免 `OK` 提前截断提示符握手。
- 只有 `MQTTCLEAN` 使用“`OK` 或 `ERROR` 均成功”的专用响应类型，其他配置命令仍严格要求原有响应。
- 每一步保留超时重试；失败时不推进 `g_step`。
- MQTT 连接步骤只有确认连接成功后才推进。
- Token 仍只保存在本地源码中，日志和调试输出不得打印其内容。

## 验证

1. Keil 全量编译必须为 0 Error、0 Warning。
2. 调试时 `g_step` 应依次越过 MQTT 用户配置、长密码提示、Token 写入和 MQTT 连接。
3. `boot_done` 最终应为 1。
4. OneNET 控制台中的设备应显示在线。
