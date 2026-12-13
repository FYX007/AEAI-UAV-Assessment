# 小车端固件（STM32F103RCT6 / Keil MDK）

## 打开与编译

- 双击 `AEAI_Car.uvprojx`（Keil MDK 5.24+，ARM Compiler 5）。
- 命令行回归编译：

```powershell
& 'D:\Tool\Keil5 MDK\UV4\UV4.exe' -b 'firmware\AEAI_Car.uvprojx' -j0 -o 'firmware\build.log'
```

工程要点：

| 项 | 值 |
|---|---|
| Device | STM32F103RC（高密度，256 KB Flash / 48 KB RAM） |
| 预定义宏 | `USE_STDPERIPH_DRIVER, STM32F10X_HD, HSE_VALUE=8000000` |
| 启动文件 | `Libraries/CMSIS/startup/startup_stm32f10x_hd.s` |
| 输出 | `Objects/AEAI_Car.axf` + `AEAI_Car.hex` |
| 调试器 | 预置 ST-Link；用 DAP-Link 时在 `Options -> Debug` 里改选 |

> 本工程**不使用** Keil 的 RTE 组件（不依赖 pack 里的 Startup/HAL），CMSIS 与 SPL 源码都在
> `Libraries/` 下随仓库提交，换台电脑只装 DFP 的 Flash 算法即可编译。
>
> ⚠️ 踩坑记录：如果照抄 Keil 自带示例工程（`Boards/.../Blinky`）再改器件，编译时会报
> `uses RTOS support that is part of a Legacy Pack` 并直接 abort —— 因为示例里的 RTE
> 组件表（含 CMSIS-RTOS）与本机安装的 pack 对不上。本工程的 `.uvprojx` 是**手写**的、
> 完全不引用 RTE，因此不受影响。若你日后用 `Manage Project Items` 增删文件，请**不要**
> 勾选 RTE 组件页里的任何组件。

## 源码地图

```
Core/Inc/app_config.h     ← 所有引脚映射 + 全部可调参数（改这里就够，别散落改）
Core/Src/main.c           ← 初始化 + 时间片任务注册 + 主循环

App/
  protocol.c/h            定长帧编解码 + CRC16 + 解析状态机
  link.c/h                链路层：串口搬运、ESP 状态机、指令分派、20 Hz 遥测
  control.c/h             三层串级控制（位置环 / 航向环 / 速度环）
  odom.c/h                航迹推算（编码器速度 + IMU 航向）
  pid.c/h                 通用 PID（积分限幅 + 输出限幅）
  fsm.c/h                 状态机 IDLE / MANUAL / GOTO / EMERGENCY
  scheduler.c/h           协作式时间片调度（非阻塞）

Drivers/
  motor.c/h               L298N：PWM + 方向 + 死区补偿 + 斜坡限幅
  encoder.c/h             定时器编码器模式 + M 法测速
  imu.c/h                 MPU6050 驱动（静止零偏标定）
  imu_fusion.c/h          一阶互补滤波 + ZUPT
  i2c_soft.c/h            软件 I2C
  uart_port.c/h           串口 DMA 环形缓冲（收发都不阻塞）
  esp8266.c/h             AT 指令状态机（WiFi-TCP，含 +IPD 解析、断线重连）
  delay.c/h               SysTick 1 ms 时基

User/
  stm32f10x_conf.h        标准外设库裁剪
  stm32f10x_it.c          中断服务（本工程仅 SysTick）
```

## 调试串口命令行（`App/Src/cli.c`）

USART1（PA9/PA10，115200，8N1）连 USB-TTL，任意串口助手都能用（记得勾"发送新行"）：

| 命令 | 作用 |
|---|---|
| `help` | 命令表 |
| `stat` | 一行汇总：imu/esp/模式/帧数/CRC/位姿/轮速/脉冲总数 |
| `enc` | 左右累计脉冲 + 10 ms 窗口速度（**标定每米脉冲就看它**） |
| `enc reset` | 累计脉冲与 odom 清零 |
| `imu` | 应答状态 + yaw/roll/pitch + 陀螺 Z |
| `pose` | x/y/yaw/v/w |
| `yaw0` | 航向置零 + odom/脉冲清零（起步或标定前用） |
| `pwm <L> <R>` | 直接给占空比 -1000~+1000（**仅 `APP_BENCH_MODE=1`**；5 s 无新指令自动停车） |
| `stop` | 立即停车 |
| `pid <id> <val>` | 在线改参数（id 1–5，val 为 Q8.8；见协议文档 §4.3） |
| `mode` | 打印状态机模式 |
| `motor test` | **电机方向 + 编码器自检**（逐轮正反转，自动判定） |
| `motor dead` | 起转占空比扫描（校准 `MOTOR_DEADZONE`） |

> 控制台输出全为 **ASCII**：中文进入字符串字面量会让 Keil AC5 报
> `warning #870-D: invalid multibyte character sequence`，串口助手里也会乱码。

## 电机/编码器自检（`motor test`）

轮子架空后，串口里敲 `motor test`：程序会让左右轮各正/反转 900 ms，读编码器增量并判定
`OK / ENC REVERSED / NO ENC SIGNAL / INCONSISTENT`，同时给出修复建议。详见
`../docs/电机与编码器自检.md`。安全设计：3 s 倒计时、30% 占空比、45 s 超时、`stop` 随时中止。

## 桌面调试模式（`APP_BENCH_MODE`）

没有动力电池、或车架空时把它置 **1**：

| 行为 | `=0`（装车/验收） | `=1`（桌面） |
|---|---|---|
| 控制环输出到电机 | 正常 | **屏蔽**（`motor_set` 变空函数，轮子不会乱转） |
| `pwm` 指令 | 拒绝执行 | 可用（走 `motor_set_bench`，5 s 超时保护） |
| IMU / 编码器 / 遥测 / 命令行 | 正常 | 正常 |

两种取值都已验证 0 error 0 warning；配套流程见 `../docs/桌面联调剧本.md`。

## 编码器标定（不用电池就能做）

1. `yaw0` → 手推车走 5 m → `enc` 读两侧累计脉冲；
2. `mm/count = 5000 / ((L+R)/2)`，填进 `app_config.h` 的 `MM_PER_COUNT_MEASURED`（0.0f = 用理论值）；
3. 重新编译后推 2 m 用 `pose` 复核（应 ≈2000 mm）。

## 时间片任务表（`main.c`）

| 任务 | 周期 | 作用 |
|---|---|---|
| `task_motor` | 1 ms | 占空比斜坡 + 写 PWM |
| `task_imu` | 10 ms | 读 MPU6050 + 互补滤波 |
| `task_encoder` | 10 ms | M 法测速（10 ms 窗口） |
| `task_control` | 20 ms | 航迹推算 + 三层控制 |
| `link_task_20hz` | 50 ms | 遥测上报 |
| `task_health` | 500 ms | 调试口打印健康信息 |
| `cli_watchdog` | 100 ms | 桌面模式 `pwm` 指令 5 s 超时自动停车 |
| `link_poll` | 主循环每圈 | 串口搬运 + 命令行 + ESP AT 状态机 + 心跳监护 |

## 首次上机检查清单

1. `app_config.h` 里按实际接线核对引脚（默认值见 `../docs/硬件接线.md`）；
2. 标定 `ENC_PPR / ENC_GEAR_RATIO / WHEEL_DIAMETER_MM`（推车 5 m 反算）；
3. 改 WiFi/TCP 参数：`WIFI_SSID / WIFI_PASSWORD / TCP_SERVER_IP / TCP_SERVER_PORT`；
4. 上电后**静止 2 s**（`imu_init` 会做零偏标定，此时别动车）；
5. 调试串口（PA9，115200）看 `==== AEAI car boot ====` 与健康信息。

## 待办（骨架留的 TODO）

- [ ] 电机方向/编码器符号按实车确认；
- [ ] 速度环/航向环 PID 实车整定，把结果回填 `app_config.h`；
- [ ] ESP8266 实际 AT 固件版本差异适配（回显/回包顺序）；
- [ ] 若改用透传模式（`AT+CIPMODE=1`），把 `esp_send` 的 CIPSEND 分支换成直接写串口。
