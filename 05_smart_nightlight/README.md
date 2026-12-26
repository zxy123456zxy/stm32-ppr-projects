# STM32F103C8T6 智能光控夜灯与状态机监控器

基于 **STM32F103C8T6（标准外设库 SPL）** 实现的裸机前后台（中断 + 主循环状态机）实战项目。通过 **EXTI4 外部中断**捕获按键事件、**光敏传感器 DO 上拉消抖**检测环境明暗、**C 枚举有限状态机（FSM）**决策夜灯开关，并由 **硬件 I2C2 驱动 0.96 寸 OLED** 与 **USART1 串口日志**同步监控系统状态。

---

## 一、核心特性与架构

- **前后台非阻塞架构**：`SysTick` 轮询 `COUNTFLAG` 提供精准 `10ms` 节拍（不占 `SysTick_Handler` 中断），主循环按拍推进心跳灯、按键后台消抖、光敏消抖与状态机迁移。
- **EXTI4 外部中断 + 后台消抖**：`EXTI4_IRQHandler` 仅执行查标志、递增中断计数、置位标志与清挂起位；主循环 `KeyExti_PollPressed()` 以 `20ms` 重采样确认 + `200ms` 冷却期滤除机械弹跳，并统计原始 `IRQ` 次数便于直观对比消抖效果。
- **光敏 DO 高阻/上拉映射与消抖**：`PA0` 配置 `GPIO_Mode_IPU` 防止 LM393 开漏输出呈高阻态时引脚悬空；连续 `5` 拍（`50ms`）采样一致才确认明暗翻转，避免临界光线频闪。
- **3 态 C 枚举有限状态机（FSM）**：`AUTO`（自动光控）→ `ON`（手动常亮）→ `OFF`（手动常灭）循环切换，状态机与 OLED/串口完全解耦。
- **硬件 I2C2 防卡死 OLED 监控**：复用带超时退出与 9 脉冲总线恢复的 `i2c2_bus`/`oled` 驱动，OLED 离线时自动降级不阻塞主循环。

---

## 二、硬件接线说明

- **主控芯片**：STM32F103C8T6（72MHz 主频，20KB SRAM，64KB Flash）
- **工具链**：Keil MDK 5（Armcc V5.06）+ STM32F10x SPL

| 外设/模块 | STM32 引脚 | 外部连接 | 模式与电平约定 |
| --- | --- | --- | --- |
| 光敏模块 DO | `PA0` | 光敏模块 `DO`（`VCC→3.3V`、`GND→GND`） | `GPIO_Mode_IPU` 上拉输入；遮光变暗为高电平（`Bit_SET`） |
| 外接夜灯 LED | `PA1` | LED 正极接 `PA1`，负极接 `GND` | `GPIO_Mode_Out_PP` 推挽输出；高电平点亮 |
| 轻触按键 | `PA4` | 按键一端接 `PA4`，另一端接 `GND` | `GPIO_Mode_IPU` + `EXTI_Line4` 下降沿触发，抢占优先级 `5` |
| 系统心跳灯 | `PC13` | 板载 LED 阴极 | `GPIO_Mode_Out_OD`（2MHz），低电平点亮，每 `500ms` 翻转 |
| `USART1` 日志 | `PA9`(TX) / `PA10`(RX) | USB-TTL `RXD`/`TXD`（交叉）+ 共 `GND` | `115200 8N1`，事件驱动单行状态日志 |
| `I2C2` OLED | `PB10`(SCL) / `PB11`(SDA) | 0.96 寸 SSD1306 OLED（`3.3V`/`GND`） | `GPIO_Mode_AF_OD`，`100kHz`，8 位写地址 `0x78` |

---

## 三、OLED 监控面板与串口日志

OLED 4 行实时监控布局：

```text
MODE:AUTO
LIGHT:BRIGHT
LAMP:OFF SW:0
TOG:0   IRQ:0
```

- `MODE`：当前状态机模式（`AUTO` / `ON` / `OFF`）
- `LIGHT`：消抖后的环境光线（`DARK` / `BRIGHT`）
- `LAMP` / `SW`：`PA1` 夜灯开关状态 / 按键累计模式切换次数
- `TOG` / `IRQ`：夜灯累计翻转次数 / `EXTI4` 硬件中断原始触发次数

串口日志示例（`115200 8N1`）：

```text
=== STM32 Smart Nightlight FSM Ready ===
OLED: ONLINE (I2C2 PB10/PB11)
Pins: LDR=PA0, LAMP=PA1, KEY=PA4(EXTI4), HB=PC13
[EVT:BOOT] MODE=AUTO LIGHT=BRIGHT LAMP=OFF SW=0 TOG=0 IRQ=0
[EVT:LIGHT] MODE=AUTO LIGHT=DARK LAMP=ON SW=0 TOG=1 IRQ=0
[EVT:KEY] MODE=ON LIGHT=DARK LAMP=ON SW=1 TOG=1 IRQ=2
```

---

## 四、模块结构

| 文件 | 职责 |
| --- | --- |
| `Hardware/night_led.h/.c` | `PA1` 外接夜灯推挽输出驱动 |
| `Hardware/ldr_sensor.h/.c` | `PA0` 光敏 DO 上拉读取与 `50ms` 消抖 |
| `Hardware/key_exti.h/.c` | `PA4` `EXTI4` 下降沿中断捕获与后台 `20ms` 确认/`200ms` 冷却消抖 |
| `Hardware/nightlight_fsm.h/.c` | 3 态有限状态机（`AUTO`/`FORCE_ON`/`FORCE_OFF`）与切换计数 |
| `Hardware/i2c2_bus.h/.c` & `oled.h/.c` | 硬件 `I2C2` 防卡死驱动与 SSD1306 OLED 显示 |
| `Hardware/usart1.h/.c` & `led.h/.c` | `USART1` 日志输出与 `PC13` 板载心跳灯 |
| `User/main.c` | `SysTick` `10ms` 节拍调度、OLED 4 行界面拼装与事件日志 |

---

## 五、快速编译与运行

1. 使用 Keil MDK 5 打开 `02_smart_nightlight.uvprojx`。
2. 按 `F7` 编译，确认 `0 Error(s), 0 Warning(s)`。
3. 通过 ST-Link 按 `F8` 下载到 STM32F103C8T6，打开串口助手（`115200 8N1`）即可观察事件日志与 OLED 面板联动。
