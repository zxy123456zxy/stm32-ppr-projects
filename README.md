# STM32F103C8T6 串口交互式 OLED 终端（M1～M5 渐进式实战）

基于 **STM32F103C8T6（标准库 SPL）** 与 **FreeRTOS V202212.00** 从零手写的渐进式嵌入式实战仓库。每个里程碑保留独立可编译的 Keil MDK 工程目录，完整记录从裸机轮询 → 外设中断 → 硬件 I2C 防卡死驱动 → FreeRTOS 多任务解耦 → 内核调度与双堆栈实验的演进过程。

---

## 一、里程碑演进总览

| 目录 | 里程碑 | 核心内容与技术要点 |
| --- | --- | --- |
| `00_m1_rebuild` | **M1 工程起跑与串口轮询回显** | `PC13` 开漏低电平点灯（备份域 2MHz）、`USART1`（115200 8N1）阻塞收发与单字符控灯/回显 |
| `01_m2_usart_cmd` | **M2 串口中断收帧与命令解析** | `USART1` `RXNE` 中断逐字节收行、`ORE` 硬件溢出与超长帧（>63B）防污染保护、命令解析模块 `cmd_parser` |
| `02_m3_oled_i2c` | **M3 硬件 I2C2 驱动 OLED** | 硬件 `I2C2`（PB10/PB11）驱动 0.96 寸 SSD1306 OLED，带超时退出与 9 脉冲 SCL 总线恢复，防未接屏/异常卡死 |
| `03_m4_freertos` | **M4 引入 FreeRTOS 多任务解耦** | 移植 FreeRTOS（5 个核心 `.c`、10KB 堆），中断通过 `FromISR` 任务通知唤醒命令任务，队列串行化 `I2C2` 刷屏，新增并发心跳任务 |
| `04_m5_delay_stack` | **M5 延时铁律与双堆栈实验** | 优先级 4 任务对比 `vTaskDelay()` 与 `volatile` 忙等饿死低优任务；抓拍并对比任务态 `PSP` 与串口中断态 `MSP`、`CONTROL`、`VECTACTIVE` |

---

## 二、硬件环境与接线说明

- **主控芯片**：STM32F103C8T6（72MHz 主频，20KB SRAM，64KB Flash）
- **工具链**：Keil MDK 5（Armcc V5.06）+ STM32F10x 标准外设库（SPL）+ FreeRTOS V202212.00

| 外设/模块 | STM32 引脚 | 外部连接 | 模式与关键约束 |
| --- | --- | --- | --- |
| 板载 LED | `PC13` | 板载 LED 阴极 | `GPIO_Mode_Out_OD`，`2MHz`，低电平点亮 |
| `USART1_TX` | `PA9` | USB-TTL `RXD`（交叉） | `GPIO_Mode_AF_PP`，`50MHz`，`115200 8N1` |
| `USART1_RX` | `PA10` | USB-TTL `TXD`（交叉） | `GPIO_Mode_IN_FLOATING`，抢占优先级 `6` |
| 参考地 | `GND` | USB-TTL `GND` | 必须共地 |
| `I2C2_SCL` | `PB10` | OLED `SCL` | `GPIO_Mode_AF_OD`，`100kHz`，8 位写地址 `0x78` |
| `I2C2_SDA` | `PB11` | OLED `SDA` | `GPIO_Mode_AF_OD`，配合 9 脉冲总线恢复 |

---

## 三、FreeRTOS 多任务架构（M4 / M5）

- **中断优先级规划**：统一 `NVIC_PriorityGroup_4`；`configMAX_SYSCALL_INTERRUPT_PRIORITY = 80`（`0x50`，逻辑优先级 `5`）；`USART1_IRQn` 抢占优先级 `6`（`>= 5`），可安全调用 `vTaskNotifyGiveFromISR()` 与 `portYIELD_FROM_ISR()`。
- **任务与通信解耦**：

| 任务名 | 优先级 | 栈深度（words） | 职责与同步方式 |
| --- | --- | --- | --- |
| `vM5StressTask`（M5） | `4` | `128` | 延时铁律对照任务：`GOOD` 模式 `vTaskDelay(100ms)` 阻塞让出 CPU；`BAD_ONCE` 模式忙等 3 秒观察低优任务饿死与自动恢复 |
| `vCmdTask` | `3` | `256` | `ulTaskNotifyTake(pdTRUE, portMAX_DELAY)` 挂起等待串口整行通知，解析命令并向 `s_oled_queue` 投递刷屏快照 |
| `vOledTask` | `2` | `256` | 调度器启动后全工程唯一操作 `I2C2` 的任务，阻塞等待深度为 `4` 的 `s_oled_queue`，避免多任务总线竞争 |
| `vHeartbeatTask` | `1` | `128` | `vTaskDelay(500ms)` 周期翻转 `PC13` 并投递状态栏更新；收到手动控灯命令自动暂停，支持 `HB ON`/`HB OFF` 切换 |

---

## 四、串口命令协议

串口助手设置 `115200 8N1`、文本模式，并勾选**发送新行**（支持 `\r\n` 或 `\n` 结尾，命令名不区分大小写）：

| 命令 | 支持阶段 | 功能说明 |
| --- | --- | --- |
| `HELP` | M2+ | 打印当前可用命令列表 |
| `LED ON` / `LED OFF` / `LED TOGGLE` | M2+ | 控制 `PC13` 板载灯（M4+ 自动暂停心跳闪烁） |
| `SHOW <text>` | M2+ | 更新保存文本并在 OLED 第 2～4 行显示（最多 47 字符） |
| `CLEAR` | M2+ | 清空 OLED 文本显示区 |
| `INFO` | M2+ | 查询当前 LED、心跳、OLED 在线状态、累计命令数与文本 |
| `HB ON` / `HB OFF` | M4+ | 开启或暂停心跳灯任务周期闪烁 |
| `EXP GOOD` / `EXP BAD` | M5 | 切换高优任务 `vTaskDelay` 正常模式或触发单次 3 秒忙等对照 |
| `EXP STACK` | M5 | 并排打印当前任务态（`PSP`）与最近一次串口中断态（`MSP`）寄存器快照 |

---

## 五、快速编译与运行

1. 使用 Keil MDK 5 打开对应里程碑目录下的 `.uvprojx` 工程（例如 `04_m5_delay_stack/04_m5_delay_stack.uvprojx`）。
2. 按 `F7` 编译，确认 `0 Error(s), 0 Warning(s)`。
3. 通过 ST-Link 按 `F8` 下载到 STM32F103C8T6，打开串口助手（`115200 8N1`，勾选发送新行）发送 `HELP` 即可交互测试。
