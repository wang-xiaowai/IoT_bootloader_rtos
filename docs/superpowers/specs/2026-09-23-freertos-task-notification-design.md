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

## 第二阶段：ISR 通知实验

- 复用 `bsp/rt_time_stats.c` 中已有的 TIM2 更新中断，不新增外设，也不占用 USART2 接收路径。
- TIM2 计数频率为 1 MHz、周期为 65536，因此每约 65.536 ms 进入一次更新中断；每累计 16 次更新才发送一次任务通知，通知周期约为 1.049 s，避免高频唤醒干扰业务任务。
- TIM2 的 NVIC 抢占优先级保持为 10。该数值不高于 `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY=5` 所限定的最高 API 调用优先级，因此可以合法调用 FreeRTOS `FromISR` API。
- ISR 使用局部变量 `BaseType_t xHigherPriorityTaskWoken = pdFALSE`，调用 `vTaskNotifyGiveFromISR()` 后，在中断退出路径调用 `portYIELD_FROM_ISR(xHigherPriorityTaskWoken)`。
- 增加全局调试量，分别记录 ISR 通知次数以及 `xHigherPriorityTaskWoken` 被置为 `pdTRUE` 的次数，避免只通过单次断点扰动时序来判断结果。
- 第二阶段不创建 `notify_send_task`，避免任务发送和 ISR 发送同时修改同一个通知槽位；只保留 `notify_wait_task`。
- 将 `configMAX_PRIORITIES` 从 6 调整为 7，使合法任务优先级范围由 0～5 扩展为 0～6；`notify_wait_task` 设为优先级 6，高于当前最高业务任务优先级 5，使 TIM2 ISR 唤醒它时应稳定得到 `xHigherPriorityTaskWoken=pdTRUE`。
- 等待端继续使用 `ulTaskNotifyTake(pdTRUE, portMAX_DELAY)`。预期每次正常返回 1；若调试暂停导致多个 TIM2 更新在任务消费前累计，允许返回大于 1，并以 TCB 中实际通知值为准。

### 第二阶段验证点

1. TIM2 中断优先级满足 FreeRTOS `FromISR` API 的调用约束，运行时不触发中断优先级断言。
2. 每到第 16 次 TIM2 更新，通知值加一，阻塞中的等待任务进入 Ready。
3. 因等待任务优先级高于被中断的普通任务，`xHigherPriorityTaskWoken` 被置为 `pdTRUE`。
4. `portYIELD_FROM_ISR()` 只挂起 PendSV；真正的上下文切换发生在 TIM2 ISR 退出之后。
5. 等待任务读取并清零通知值，然后再次进入无限期通知等待。

## 边界

任务通知的接收目标固定为一个任务，不能代替需要多接收者、结构体消息队列、Mutex 所有权或优先级继承的场景。
