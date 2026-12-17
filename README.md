# AEAI-UAV-Assessment —— 地面小车—地面站遥控系统

AEAI 具身智能部「无人机方向嵌入式软件组」终轮考核仓库。
载体是一台两轮差速小车 + 一台 PC 地面站：小车用 IMU 航向闭环 + 编码器航迹推算保证位姿可信，
用定长帧 + CRC16 + 心跳保证回传可靠；地面站图形化呈现位姿/姿态/速度/轨迹，点击图上任意一点即令小车前往。

> 当前状态：**已完成实测验收** —— 5 m 直线 6 次最大横向偏移 **34 mm（δ=0.401°）**；
> 遥测 20 Hz 连续 10 min 无断帧/CRC 0；点击前往 5 个目标点全部到位；原地转向已改角速率闭环。
> 详见 [docs/测试记录.md](docs/测试记录.md)。

## 目录结构

```
.
├── firmware/            # 小车端 STM32F103C8T6 固件（Keil MDK 工程，自包含库）
│   ├── AEAI_Car.uvprojx # 双击打开 / 命令行 -b 编译
│   ├── Core/            # main.c、app_config.h（引脚映射与全部可调参数）
│   ├── App/             # 协议、控制、状态机、航迹推算、链路
│   ├── Drivers/         # 电机、编码器、MPU6050、软 I2C、串口 DMA、ESP8266
│   ├── Libraries/       # CMSIS + ST 标准外设库（SPL），随仓库一起提交
│   └── User/            # stm32f10x_conf.h / 中断服务
├── groundstation/       # PC 地面站（Python + PySide6 + pyqtgraph）
│   ├── main.py          # 入口
│   ├── app/             # 协议、传输抽象、状态、视图、CSV 日志
│   └── tools/           # 协议自检脚本（无需硬件/无需 Qt）
├── docs/                # 通信协议、硬件接线、算法说明、测试记录
├── media/               # 演示视频/截图（视频较大，建议放网盘并在 README 里留链接）
└── README.md
```

## 关键指标（来自任务书）

| 考核项 | 本质要求 | 目标 |
|---|---|---|
| 小车搭建 | 差速底盘，能调速/转向/启停/直线保持 | 直行 5 m 横向偏移 **< 87 mm（δ<1.0°）** |
| 数据采集回传 | 位置、姿态、速度实时上报 | **≥10 Hz**，连续无断帧，帧带校验（本仓库取 20 Hz + CRC16） |
| 地面站 | 图形化显示位姿与轨迹 | 刷新 **≥20 FPS**（本仓库 QTimer 30 Hz 统一重绘） |
| 交互 | 点击任意位置即令小车前往 | 端到端延迟 **< 300 ms** |
| 工具与提交 | VSCode + GitHub + 验证视频 | 仓库可编译、README 完整、视频演示全流程 |

## 快速开始

### 1) 小车端固件（Keil MDK）

环境：Keil MDK 5.24+、ARM Compiler 5（AC5）、`Keil.STM32F1xx_DFP` 2.x（只需设备/Flash 算法，
本仓库已把 CMSIS 与 SPL 源码放进 `firmware/Libraries`，**换电脑不用装库**）。

```powershell
# 图形界面：双击 firmware/AEAI_Car.uvprojx
# 命令行编译（推荐用来做回归）：
& 'D:\Tool\Keil5 MDK\UV4\UV4.exe' -b 'firmware\AEAI_Car.uvprojx' -j0 -o 'firmware\build.log'
```

编译产物：`firmware/Objects/AEAI_Car.axf`、`AEAI_Car.hex`。
下载：`Options for Target -> Debug` 选 ST-Link / DAP-Link（工程已预置 ST-Link），按 F8 下载。

### 2) 地面站

```powershell
cd groundstation
python -m pip install -r requirements.txt
python main.py            # 默认「模拟器」链路，没有硬件也能演示
```

无硬件自检（纯标准库，秒级）：

```powershell
python tools/protocol_selftest.py
```

### 3) 一键回归（编译 + 全部自检）

```powershell
.\check_all.ps1                                  # 用默认的 Keil 路径与 python
.\check_all.ps1 -Uv4 'D:\Keil_v5\UV4\UV4.exe' -Python 'py -3.12'   # 路径不同时这样传
```

它会依次做：调试器驱动自检 → 固件编译（0 error/0 warning）→ 协议自检 → 链路闭环自检 → 导入静态检查。

烧录报 `not found` / `invalid debug dll` 时，先退出 Keil，再执行 `.\fix_keil_stlink.ps1`。
换板子（C8 ↔ RCT6）时执行 `.\switch_mcu.ps1 -Mcu C8` 或 `-Mcu RC`，自动对齐器件/宏/启动文件/Flash 算法。

### 4) 接真车

1. 固件里改 `Core/Inc/app_config.h` 的 `WIFI_SSID / WIFI_PASSWORD / TCP_SERVER_IP / TCP_SERVER_PORT`；
2. 地面站「类型」选 `TCP Server（等小车连入）`，端口与固件一致（默认 8899），点「连接」；
3. 小车连上后，遥测自动开始刷新，点击雷达/地图任意位置即下发目标点。

## 硬件

| 器件 | 选型 | 说明 |
|---|---|---|
| 控制板 | **STM32F103C8T6**（实际板；任务书推荐下限为 RCT6） | 64 KB Flash / 20 KB RAM，72 MHz；当前固件 34.4 KB / 4.8 KB |
| 驱动 | L298N | PWM 16 kHz（避开人耳啸叫），两路 PWM + 四个方向脚 |
| 电机 | JGB520-333rpm 带编码器 ×2 | 编码器接定时器编码器模式（4 倍频） |
| 姿态 | MPU6050（软 I2C） | 自写一阶互补滤波得到航向；静止 2 s 零偏标定 |
| 通信 | ESP8266（AT，WiFi-TCP） | USART2 + DMA；心跳 1 s，超时自动停车 |
| 供电 | 12 V 电池 → L298N + 5 V/3.3 V 降压 | 必须共地；电机侧并大电容抑制换向尖峰 |

引脚分配、接线表见 [docs/硬件接线.md](docs/硬件接线.md)。

## 文档

- [docs/通信协议.md](docs/通信协议.md) —— **唯一事实来源**，固件与地面站必须同步
- [docs/接线表-逐设备.md](docs/接线表-逐设备.md) —— **按设备查线**：每个模块每根线接哪个引脚（含电压/电流警告、反查表）
- [docs/硬件接线.md](docs/硬件接线.md) —— 按 STM32 引脚看：占用总览（21/51）、空闲引脚与冲突提示
- [docs/串口无输出排查.md](docs/串口无输出排查.md) —— 烧录成功但串口没字：LED 二分 + 接线/工具检查表
- [docs/WiFi链路-ESP8266.md](docs/WiFi链路-ESP8266.md) —— AP 模式拓扑、接线、供电与地面站设置
- [docs/电池与供电.md](docs/电池与供电.md) —— 3S 电池 + BMS 保护锁定解锁、台面供电方案
- [docs/烧录与调试.md](docs/烧录与调试.md) —— 下载器配置、ST-Link 驱动路径、常见烧录报错对照表
- [docs/电机与编码器自检.md](docs/电机与编码器自检.md) —— `motor test` 自检：方向判定、编码器反相/无信号、死区标定
- [docs/里程计标定流程.md](docs/里程计标定流程.md) —— 手推 2 m 标定 MM_PER_COUNT（WiFi/串口两种读法）
- [docs/12V联调与直线测试.md](docs/12V联调与直线测试.md) —— 接 12V 后的标准操作：死区复测→直线×5→点击前往
- [docs/桌面联调剧本.md](docs/桌面联调剧本.md) —— **没有电池/车架空时**的桌面验证流程（1.5 h 走完 5 个阶段）
- [docs/算法说明.md](docs/算法说明.md) —— 三层串级 PID、航迹推算、互补滤波
- [docs/测试记录.md](docs/测试记录.md) —— 各项指标的实测记录表（已填实测）
- [docs/发布与仓库改名.md](docs/发布与仓库改名.md) —— GitHub 改名、分支/tag、推送前自检、提交邮件模板

## 里程碑（对齐方案文档 §6）

| 阶段 | 内容 | 状态 |
|---|---|---|
| 1 | 底盘与驱动：正反转、PWM 调速、编码器读数 | 代码就绪，待上机验证 |
| 2 | 通信打通：帧收发 + CRC + 上位机显示 | 代码就绪（模拟器已验证协议闭环） |
| 3 | 控制闭环：速度环 → 航向环 → 直线测试 | PID 骨架就绪，待整定 |
| 4 | 位姿估计：里程计 + IMU 输出 x/y/yaw | 代码就绪，待标定 `MM_PER_COUNT` |
| 5 | 地面站：实时显示 + 轨迹 + 点击下发 | 就绪（模拟器可完整演示） |
| 6 | 收尾：长跑（已通过）、录视频、整理仓库 | 视频待补 |

## 提交

- 仓库地址：<https://github.com/FYX007/AEAI-UAV-Assessment>
- 验证视频链接：（待补，放 B 站/网盘后填这里）
- 按任务书要求把项目 URL 发送至 `3412142826@qq.com`。
