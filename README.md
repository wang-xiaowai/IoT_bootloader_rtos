# 裸机物联网 OTA 项目（STM32 + ESP32-C3）

STM32F103 裸机协作式调度，采集温湿度、驱动 ST7789 显示、通过 OneNET MQTT 上云；板载 ESP32-C3 运行自定义 ESP-AT 固件，作为联网与固件缓存的中间层，支撑"下发固件 → ESP 缓存 → STM32 Boot 拉取升级"的单 App 区 OTA。

> 本仓库是 **App 工程**。配套的 Boot 工程和 ESP-AT 固件工程见下方"项目组成"。

## 功能现状

| 功能 | 状态 |
|---|---|
| DHT11 温湿度采集（19 ms 起始低电平拆到跨周期状态机） | 已实现 |
| ST7789 显示 + 时钟局部刷新 + SPI 热路径优化 | 已实现 |
| OLED 状态显示（显示值缓存 + 同页批量 I2C 写） | 已实现 |
| 天气查询（HTTP GET + JSON 解析 + 城市映射） | 已实现 |
| Wi-Fi 连接与主动重连 | 已实现 |
| OneNET MQTT 属性上报 | 已实现 |
| MQTT 断线分级恢复 | 已实现 |
| **串口 IAP 升级**（PC 直连，AA55 本地救援协议） | 已实现 |
| **Boot 从模拟 C3 拉取固件升级** | 已实现 |
| **PC 上传固件到 ESP 缓存并读回校验** | 已实现 |
| **PC → ESP → STM32 Boot 完整 OTA 真机链路** | 已实现（2026-09-11 真机通过） |
| **云端下发固件升级** | **未实现（当前唯一剩余部分）** |
| 旧版本回滚 | 不支持（单 App 区方案，见下） |

> 关于"云端下发"：设备侧的整条接收链路已经打通并真机验证，缺的只是**触发源**——目前触发方式是板上 PC13 OTA 按键或 PC 串口命令，接入 OneNET 平台侧命令下发后即可由云端触发同一套流程。

## 项目组成

| 目录 | 角色 |
|---|---|
| `D:\jieli_project\bootloader_ac6_test` | **App 工程（本仓库, `stm-iot-ota`）**：业务逻辑、显示、上云、OTA 请求页写入 |
| `D:\jieli_project\boot` | **Boot 工程**：上电校验 App、响应升级请求、从 ESP 拉取固件写 App 区；另含全部 PC 侧 Python 工具 |
| `D:\jieli_project\esp-at-c3-stmota` | **ESP32-C3 固件工程**：ESP-AT 基础上新增 `AT+STMOTA*` 命令与 52 KB 固件缓存分区 |

## 三条升级链路

1. **PC 本地救援** — `boot/upgrade_send.py`
   电脑通过 USART1（CH340，COM4）直接向 Boot 的 `AA55` 解析器发 START/DATA/END。用于 App 无效、且 ESP 侧没有可用缓存时的兜底。

2. **模拟 C3** — `boot/tools/stmota_mock_c3.py`
   电脑扮演 ESP32-C3，Boot 主动发 `AT+STMOTAINFO?` / READ 请求。用于脱离真实 ESP 调试 Boot 拉取逻辑。

3. **真实链路（已真机验证）** —
   `boot/stmota_upload.py` 经 ESP-AT 串口把固件分块写入 ESP 的 `stmota` 缓存区（`AT+STMOTABEGIN` / `AT+STMOTAWRITE` / `AT+STMOTACOMMIT` / `AT+STMOTAREAD`，逐块 CRC16，可全包读回比对）；触发 OTA 后 Boot 走 USART2 向 ESP 查询并拉取缓存固件，写入 App 区。

**触发方式**：短按 PC13 OTA 按键 → App 擦写升级请求页（`0x08003C00`，写入魔数并回读校验）→ 软件复位 → Boot 检测到请求后进入拉取升级流程。

## Flash 布局（单 App 区）

STM32F103：

```text
0x08000000 ~ 0x080037FF   Boot
0x08003800 ~ 0x08003BFF   升级事务记录页
0x08003C00 ~ 0x08003FFF   App 升级请求页
0x08004000 ~ 0x080040FF   256 字节固件包头
0x08004100 ~              App 向量表和 payload
```

ESP32-C3 自定义分区：`stmota` = `0x47000~0x53FFF`（52 KB，前 48 KB 存包 + 后 4 KB 有效性元数据），FATFS = `0x54000~0x5FFFF`。

**为什么没有回滚**：单 App 区方案只有一个 App 槽，升级即覆盖。未完成事务只能靠"版本 + 总长 + payload CRC32 三者一致"的 ESP 缓存恢复；缓存也丢了就只能走 PC 本地救援。

### CRC 分层（数值不等是正常的）

| 名称 | 覆盖范围 |
|---|---|
| payload CRC32 | 只覆盖 App payload |
| header CRC32 | 只覆盖包头偏移 0~251 |
| STMOTA DATA CRC16-CCITT-FALSE | 只保护单个串口数据块，用于块级拒绝与重试 |

## 硬件连接

```text
STM32 PA2 / USART2_TX  ->  ESP IO6 / RX      (AT 命令与固件传输)
STM32 PA3 / USART2_RX  <-  ESP IO7 / TX
STM32 PA9 / USART1_TX  ->  CH340 (COM4)      (仅用于 PC 本地救援)
STM32 PA10/ USART1_RX  <-  CH340 (COM4)
PC13                        OTA 触发按键
```

板载连接以原理图为准：此前的"C3 走 USART1"是 PC 模拟时期的配置，沿用会读到浮空乱码。

## 构建与使用

- **编译**：Keil MDK，Target `Target_AC6`，ArmClang 6.23（AC6），优化等级 O1。App 与 Boot 各自独立构建，均要求 0 error / 0 warning。
- **源码编码**：C 源文件为 GBK，**注释请只写 ASCII 英文**，避免中文注释在 AC6 下产生编码告警。
- **单独烧录 App 会擦除 OTA 包头**，改 App 后需按完整 OTA 流程重发。

PC 侧脚本（均在 `boot` 工程下，默认端口 COM4 / 115200）：

```bash
python upgrade_send.py --port COM4        # 本地救援升级
python stmota_upload.py --port COM4       # 上传固件到 ESP 缓存并读回校验
python tools/stmota_mock_c3.py            # 模拟 C3，供 Boot 拉取
```

发版前需手动递增 `upgrade_send.py` 中的 `VERSION`，Boot 会拒绝低于当前版本的固件。

## 文档

- `AI交接记忆.md` — **首要上下文**。工程基线、调度模型、已确认的实测数据、各阶段结论与边界。接手前先读它。
- `docs/superpowers/specs/` — 每个功能点的设计文档（含方案演进与当时为何这样选）。
- `docs/superpowers/plans/` — 实施计划。

## 注意

- 仓库内源码硬编码了 Wi-Fi、MQTT、天气 API 的配置值，**仓库必须保持 Private**。这些值已存在于 git 历史中，删除当前行不足以移除。
- 历史讨论不等于已实现；事实以当前源码和最新构建产物为准。
