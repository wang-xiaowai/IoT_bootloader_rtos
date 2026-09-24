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

## 第三阶段：`eSetBits` 与 `xTaskNotifyWait()`

- 第二阶段的 TIM2 ISR 计数通知实验在进入本阶段时移除，避免 `vTaskNotifyGiveFromISR()` 的计数语义与事件位语义共用同一个通知槽位；已验证实现保留在 Git 历史中。
- 恢复一个普通发送任务，优先级为 2；等待任务优先级恢复为 1。发送任务每隔 1 s 连续使用 `eSetBits` 发送 `EVENT_A=(1UL<<0)` 和 `EVENT_B=(1UL<<1)`。
- 因发送任务优先级高于等待任务，第一次通知只会把等待任务加入 Ready，发送任务可在被抢占前继续设置第二个事件位，使通知值累计为 `EVENT_A|EVENT_B`。
- 等待任务调用 `xTaskNotifyWait(EVENT_B, EVENT_A, &events, portMAX_DELAY)`：入口尝试清除 B，出口清除 A。
- 第一次唤醒时通知已处于 `taskNOTIFICATION_RECEIVED`，所以入口清位被跳过；`events` 先取得 A、B 均置位的完整快照，随后出口只清除 A，TCB 中暂时保留 B。
- 函数返回前通知状态恢复为 `taskNOT_WAITING_NOTIFICATION`。等待任务下一轮调用时没有 pending 通知，因此这次入口清位生效，清除遗留的 B，然后任务进入阻塞。
- 增加 Watch 调试量记录两次发送结果、`xTaskNotifyWait()` 返回值、返回快照和成功接收次数。观察 TCB 内部值时断点应分别放在第一次 Wait 返回后和下一轮入口清位之后。
- `configMAX_PRIORITIES` 恢复为 6，因为本阶段合法任务优先级重新落在 0～5 范围内。

### 第三阶段预期结果

1. 两次 `eSetBits` 后，通知值为 `0b0011`，不会像 `eIncrement` 那样变成数值 2。
2. 第一次 Wait 的返回值为 `pdTRUE`，返回快照为 `0b0011`。
3. 第一次 Wait 执行出口清位后，TCB 通知值为 `0b0010`。
4. 第二轮 Wait 执行入口清位后，TCB 通知值为 0，随后任务阻塞。

## 第四阶段：通知值覆盖策略对照

- 第三阶段的 `eSetBits` 实验由本阶段替换，已验证实现保留在 Git 历史中，不让事件位语义与单值传递语义混用。
- 继续使用优先级 2 的发送任务和优先级 1 的等待任务，保证发送任务连续完成两次写入后，等待任务才有机会读取通知值。
- 发送任务交替执行两种测试模式，并用全局调试量记录当前模式以及两次 `xTaskNotify()` 的返回值。
- `eSetValueWithoutOverwrite` 模式依次发送 100 和 200。预期第一次返回 `pdPASS`，第二次因已有待消费通知而返回 `pdFAIL`，旧值 100 保持不变。
- `eSetValueWithOverwrite` 模式依次发送 100 和 200。预期两次均返回 `pdPASS`，第二次把尚未消费的 100 覆盖为 200。
- 等待任务统一调用 `xTaskNotifyWait(0U, 0xFFFFFFFFU, &value, portMAX_DELAY)`：入口不清位，返回完整32位快照，成功接收后清空通知值。
- Watch 观察量包括测试模式、两次发送结果、Wait 返回结果、接收值和成功接收次数。

### 第四阶段预期结果

1. `WithoutOverwrite`：两次发送结果依次为 `pdPASS`、`pdFAIL`，接收值为 100。
2. `WithOverwrite`：两次发送结果均为 `pdPASS`，接收值为 200。
3. `WithoutOverwrite` 失败只拒绝新值，不会清除旧值或取消原有的 pending 通知。
4. 数值 0 也是合法通知数据；是否存在待处理通知由 `ucNotifyState` 判断，而不是由 `ulNotifiedValue` 是否为零判断。

## 边界

任务通知的接收目标固定为一个任务，不能代替需要多接收者、结构体消息队列、Mutex 所有权或优先级继承的场景。
