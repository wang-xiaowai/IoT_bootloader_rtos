# App 侧 OTA 请求模块设计

## 本阶段目标

在 App 工程中增加一个独立模块，使 App 能安全地向 Boot 的请求页写入升级魔数，并在
确认写入成功后软件复位。本阶段只实现和编译该模块，不连接 MQTT、按键或自动任务，
因此不会改变现有 App 的运行行为。

## Flash 约定

- 请求页：`0x08003C00~0x08003FFF`，共 1KB。
- 请求魔数：`0xA5A5A5A5`。
- App 起始地址仍为 `0x08004100`，模块禁止擦写 App 区和 Boot 事务页。
- 以上地址必须与 Boot 工程的 `User/flash.h` 保持一致。

## 接口

模块放在 `bsp/ota_request.c` 和 `bsp/ota_request.h`，只加入当前使用的
`Target_AC6`。

```c
ota_request_result_t ota_request_write(void);
ota_request_result_t ota_request_write_and_reset(void);
```

`ota_request_write()` 负责擦除请求页、按 STM32F1 的两个 16 位半字写入魔数、重新锁定
Flash，并回读完整 32 位值。它使用枚举区分擦除失败、低半字失败、高半字失败和回读
失败，不能只返回一个含义模糊的布尔值。

`ota_request_write_and_reset()` 先调用前一个函数。只有返回成功才调用
`NVIC_SystemReset()`；失败时不复位并把具体错误返回给调用者，防止设备进入一个没有
有效请求的 Boot 周期。

## 数据流

```text
上层确认 C3 已缓存完整新固件
        -> 擦除 0x08003C00 请求页
        -> 写低 16 位 0xA5A5
        -> 写高 16 位 0xA5A5
        -> 回读 0xA5A5A5A5
        -> 软件复位
        -> Boot 检测请求并开始升级
```

## 错误与安全处理

- 每次 Flash 操作前解锁并清除旧状态标志，所有返回路径都重新上锁。
- 任一步失败都立即停止，绝不执行软件复位。
- 回读不一致视为失败，即使库函数报告 `FLASH_COMPLETE`。
- 本阶段没有调用点，不进行真机写页；下一阶段再增加临时的本地触发入口进行硬件验证。

## 验证标准

1. `Target_AC6` 完整构建为 0 error、0 warning。
2. 最新 map 中两个接口位于 App Flash，模块没有占用 Boot/request/transaction 地址。
3. App 镜像仍不超过链接区域上限 `0xBF00`。
4. 因为本阶段没有调用点，链接器可能移除未引用函数；若发生这种情况属于正常结果，
   下一阶段加入临时触发入口后再确认最终函数地址。
