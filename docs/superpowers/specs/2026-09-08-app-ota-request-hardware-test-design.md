# App OTA 请求写入真机诊断设计

## 目标

在不连接 MQTT、不执行软件复位、不启动完整 OTA 的前提下，验证 App 新增的
`ota_request_write()` 能在真机上擦除请求页、写入 `0xA5A5A5A5` 并回读成功。

## 诊断入口

在 `User/main.c` 增加默认关闭的 `APP_OTA_REQUEST_WRITE_TEST` 编译开关。开关打开时，
App 正常运行已有主循环，并额外轮询一个 `volatile` RAM 触发变量。J-Link 写入约定触发值
后，诊断入口只执行一次，并保存以下数据：

- `before`：调用前请求页首字。
- `result`：`ota_request_write()` 返回的枚举值。
- `after`：调用后请求页首字。
- `done`：最后置 1，表示前三项数据已经完整。

诊断入口不调用 `ota_request_write_and_reset()`，因此写入魔数后 CPU 不会复位，也不会进入
Boot 下载流程。

## 真机数据流

```text
烧入诊断 App
    -> J-Link 写 RAM trigger
    -> App 读取请求页 before
    -> ota_request_write()
    -> App 保存 result 和 after
    -> J-Link 读取 RAM 与 Flash
    -> J-Link 明确擦除 0x08003C00~0x08003FFF
    -> 恢复正式 App
```

## 镜像与恢复

诊断 App 和恢复用正式 App 都必须使用 AC6 `fromelf --bin` 生成 payload，再用 Boot 工程的
打包工具生成包含 256 字节包头的完整镜像。禁止用 J-Link `loadfile project.axf`，避免 AC6
`.data` 装载问题。

诊断镜像只用于本次实验。实验结束后关闭诊断开关、强制 Rebuild、检查最新 map，再烧入
无诊断调用的正式镜像。请求页必须使用 J-Link 明确的页擦除命令清空，不能再使用同一会话
的 `w4` 结果判断 MCU 擦除是否持久。

## 成功标准

1. 调用前 `before=0xFFFFFFFF`。
2. `result=OTA_REQUEST_OK=0`。
3. 调用后 `after=0xA5A5A5A5`，直接回读请求页一致。
4. App 区之外只有请求页发生变化；事务页原有 `VALID` 记录保持不变。
5. 清理后请求页恢复全 `0xFFFFFFFF`。
6. 正式 App 恢复后 PC 位于 App 地址范围，`IPSR=0`。

## 边界

- 不接 MQTT、ESP32-C3 或按键。
- 不调用软件复位，不触发 Boot 完整升级。
- 不修改事务页，不擦除 App 以外的任何页面。
- 诊断变量只在编译开关打开时进入镜像，正式构建中应被移除。
