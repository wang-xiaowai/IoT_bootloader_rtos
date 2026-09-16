# OTA 按键进入 PC 本地救援实施计划

1. 在 `app/mloop.c` 引入 `ota_request.h`，让 OTA 按键事件调用现有的安全请求写入与复位接口。
2. 在 `key_task()` 中只消费一次 `key_ota.active`；若请求写入失败，记录错误码并继续运行。
3. 删除 `key_ota.display` 的生产和 OLED 中 `Op` 的消费逻辑，保留普通用户键显示。
4. 将 `User/main.c` 的临时请求页诊断开关恢复为关闭，避免正式固件保留诊断轮询。
5. 为 Keil `Target_AC6` 配置 After Build/Rebuild，固定导出 App 工程的 `Objects/app_payload.bin`。
6. 在 Boot 工程中保留用户已设置的 COM4；修改 `upgrade_send.py`，默认读取固定 payload，并使用脚本顶部的手动版本号在内存中构造 OTA 包。
7. 检查差异只包含目标修改，运行可用的 Python 单元测试，并完整构建 App 的 `Target_AC6`。
8. 核对构建日志中的 ArmClang 版本、0 error/0 warning、程序大小和 After Build 导出的 payload 时间戳；真机按键、约 4 秒切换及串口升级由用户接板验证。
