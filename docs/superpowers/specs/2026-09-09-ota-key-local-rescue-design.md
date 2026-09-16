# OTA 按键进入 PC 本地救援设计

## 目标

App 正常运行时，短按 PC13 上的 OTA 按键，App 擦写专用 OTA 请求页；只有请求魔数写入并回读成功后才执行软件复位。Boot 检测请求后先尝试 C3 查询，C3 无响应时切换到 USART1 的 PC 本地救援协议并持续等待 `upgrade_send.py` 下发固件。

本次只接入按键触发入口，并删除 OTA 按键原有的 OLED 提示。Boot、固件传输协议、固件包格式和普通用户按键行为均不修改。

## 现有基础

- `Hardware/key.c` 已定义 `key_ota`，使用 PC13、上拉输入、低电平按下。
- `key_press()` 已实现按下消抖，并在按键释放时设置一次 `key_ota.active`。
- `key_task()` 每 10 ms 调用一次，当前会把 OTA 按键事件转换成 `key_ota.display`。
- `ota_request_write_and_reset()` 已实现请求页擦除、两个半字写入、回读校验和软件复位；写入失败时返回具体错误码，不会复位。
- Boot 检测到请求魔数后会尝试 C3 拉取；三次 INFO 查询均失败后进入 PC AA55 救援循环并无限期等待。

## 方案

### 按键触发

在 `app/mloop.c` 引入 `ota_request.h`。`key_task()` 继续使用原有 `key_press(&key_ota)` 消抖逻辑。当 `key_ota.active` 置位时：

1. 立即清除 `key_ota.active`，保证事件只消费一次。
2. 调用 `ota_request_write_and_reset()`。
3. 写入成功时函数内部执行 `NVIC_SystemReset()`，正常情况下不会返回。
4. 若函数返回，说明请求页写入或回读失败；打印包含枚举错误码的简短日志，App 继续运行，禁止在请求无效时盲目复位。

OTA 触发直接放在 `key_task()`，不新增全局请求标志。当前调用只发生一次，且成功后系统立即复位，额外状态机不会提供收益。

### OLED 清理

删除 OTA 按键的显示数据流：

- 不再设置 `key_ota.display`。
- 从 `oled_task()` 删除 OTA 显示缓存、OTA 显示事件读取，以及 `"Op"` 的绘制分支。
- 保留 `key_user.display` 和 `"Up"` 的现有显示行为。

`key_t.display` 字段仍被普通用户按键使用，因此不从结构体中删除。

### PC 操作时序

当前 C3 传输角色和 PC 救援角色都临时复用 USART1。为避免 STMOTA 文本查询与 AA55 二进制帧竞争，操作顺序固定为：

1. 短按 OTA 键并松开。
2. App 写请求成功后软件复位。
3. 等待约 4 秒，使 Boot 完成三次 C3 INFO 查询并进入本地救援循环。
4. 运行 `python D:\jieli_project\boot\upgrade_send.py`。

进入本地救援循环后 Boot 会持续等待，因此脚本无需提前启动。

### 固件文件与版本

- Keil `Target_AC6` 在 After Build/Rebuild 中调用 ArmClang `fromelf`，每次成功构建后固定覆盖 App 工程的 `Objects/app_payload.bin`。
- `upgrade_send.py` 默认读取这个原始 payload；脚本在内存中添加 256 字节包头并完成校验后直接发送，不额外保存完整 OTA 包。
- COM 口、payload 路径和固件版本均放在发送脚本顶部；固件版本由用户每次手动加 1。
- 命令行参数仍可覆盖默认串口、波特率和 payload 路径，从而保留临时切换能力。

## 验证

1. 使用 Keil `Target_AC6` 完整构建，确认 ArmClang 6.23、0 error、0 warning。
2. 普通用户按键仍能显示 `Up`，OTA 按键不再显示 `Op`。
3. 短按 OTA 键后确认 MCU 软件复位，并在约 4 秒后进入 PC 救援等待。
4. 确认 Keil 构建后 `app_payload.bin` 的时间戳更新，再无参数运行 `upgrade_send.py`；脚本应显示手动设置的版本，并确认 START、全部 DATA 和 END 均收到 ACK，随后进入新 App。
5. 人为使请求页写入失败时，确认 App 不复位且输出错误码。该异常项若真机不便注入，至少通过代码路径和构建检查确认失败分支保留。

## 不在本次范围内

- 不修改 Boot 的 C3 优先策略或超时时间。
- 不添加上电救援窗口、长按判断或二次确认。
- 不接入 MQTT OTA 指令。
- 不实现自动递增固件版本。
- 不改动 ESP32-C3 固件或把 C3 通道迁移到 USART2。
