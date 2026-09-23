# FreeRTOS 任务通知实验设计

## 目标

用两个纯软件任务观察任务通知的发送、累计、阻塞、唤醒和抢占过程，并与已经学习过的二值信号量、计数信号量进行对比。重点确认任务通知直接使用目标任务 TCB 中的通知值和通知状态，不需要额外创建 `Queue_t`。

## 范围

- 在本地分支 `learn/freertos-task-notify` 上进行，不推送 GitHub。
- 直接替换 `User/main.c` 中现有的普通队列实验，不同时运行两套实验代码。
- 不改动传感器最新值队列及现有业务任务。
- 第一阶段只做任务到任务通知；完成后再扩展到 ISR 通知。

## 第一阶段结构

- `notify_wait_task` 保存为全局任务句柄，并通过 `ulTaskNotifyTake(pdTRUE, portMAX_DELAY)` 阻塞等待。
- `notify_send_task` 每隔 1 秒调用一次 `xTaskNotifyGive()`，目标是等待任务句柄。
- 发送任务优先级为 2，等待任务优先级为 1，先观察“被唤醒后只进入 Ready”的路径。
- 使用全局调试变量保存发送结果、Take 返回的通知计数和成功唤醒次数。
- `main()` 不再创建实验队列；任务通知所需存储来自目标任务的 TCB。

## 验证阶段

1. 单次 Give：每次 `ulTaskNotifyTake()` 返回 1。
2. 连续 Give 4 次且使用 `pdTRUE`：通知值累计，Take 一次返回累计值并清零。
3. 连续 Give 4 次且使用 `pdFALSE`：每次 Take 只将通知值减 1，直至清零后再次阻塞。
4. 提高等待任务优先级：观察发送端唤醒等待者后请求 PendSV，并可能在发送 API 返回前被抢占。

## 源码观察点

- 目标 TCB 的 `ulNotifiedValue[0]` 和 `ucNotifyState[0]`。
- `xTaskGenericNotify()` 中通知值修改、通知状态更新和等待任务解除阻塞。
- `ulTaskGenericNotifyTake()` 中清零、减一和阻塞等待路径。
- 后续 ISR 阶段的 `vTaskNotifyGiveFromISR()`、`xHigherPriorityTaskWoken` 和 PendSV 请求。

## 边界

任务通知的接收目标固定为一个任务，不能代替需要多接收者、结构体消息队列、Mutex 所有权或优先级继承的场景。
