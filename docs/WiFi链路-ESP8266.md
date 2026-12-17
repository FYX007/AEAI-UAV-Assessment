# WiFi 链路（ESP8266）接线与联调

> 目标：**不依赖路由器**，小车自己开热点，地面站连上去收发遥测/指令。
> 现场答辩时这一点很重要——考场不一定有可用 WiFi。

---

## 1. 拓扑（已默认 AP 模式，`ESP_WIFI_AP = 1`）

```
        ┌──────────────── 小车 ────────────────┐
        │  STM32F103C8 ── USART2 ── ESP8266     │
        │   PA2/PA3     115200      │           │
        └───────────────────────────┼───────────┘
                                    │ 开热点 "AEAI-CAR" / 12345678
                                    │ ESP 自己的 IP = 192.168.4.1
                                    ▼
                        ┌───────────────────────┐
                        │  笔记本（地面站）      │
                        │  WiFi 连 "AEAI-CAR"   │
                        │  拿到 IP = 192.168.4.2 │
                        │  跑 TCP Server :8899   │
                        └───────────────────────┘
                                    ▲
                     ESP 作为 TCP Client 主动连 192.168.4.2:8899
```

关键点：**ESP 是 Client，PC 是 Server**（与 `app_config.h` 里 `TCP_SERVER_IP = 192.168.4.2` 一致，
不需要改配置）。ESP 开热点后默认 DHCP 从 `192.168.4.2` 开始分配，所以第一个连上的设备就是 `.2`。

> 若你只有一个设备连热点，PC 一定是 `192.168.4.2`；若手机也连了热点抢到 `.2`，
> PC 会变成 `.3`，此时把 `TCP_SERVER_IP` 改成实际 IP 重烧即可。

---

## 2. 接线（以 ESP-01 / ESP-01S 为例）

| ESP8266 引脚 | 接到 | 说明 |
|---|---|---|
| `VCC` | **独立 3.3 V**（≥500 mA） | **千万不要**从 ST-Link 的 3.3 V 取电 |
| `GND` | 板 `GND` | 必须共地 |
| `TXD` | 板 `PA3`（USART2_RX） | 交叉：模块发 → 单片机收 |
| `RXD` | 板 `PA2`（USART2_TX） | 交叉：单片机发 → 模块收 |
| `CH_PD`（EN） | 板 `PB1` | 高电平使能；也可直接接 3.3 V |
| `RST` | 板 `PB0` | 低电平复位；也可直接接 3.3 V |
| `GPIO0` | **悬空** | 拉低会进下载模式，程序起不来 |
| `GPIO2` | 悬空 | — |

- ESP8266 的 `RXD` **不耐 5 V**；STM32 输出是 3.3 V，直连安全。
- 若要 5 V 供电的模块（NodeMCU、ESP-12F 底板），它们自带 LDO，直接 5 V 供电，信号线仍是 3.3 V。

---

## 3. 供电（最常见的坑）

ESP8266 发射瞬间电流可达 **300~400 mA**，供电不足的表现是"模块反复重启"，
现象是串口里 `[esp] state` 一直循环、`esp` 永远是 0。

推荐链路：

```
12 V 电池 → LM2596 降到 5 V → AMS1117-3.3（800 mA）→ ESP8266 VCC
                                       │
                                 100 µF 电解 + 0.1 µF 陶瓷 到 GND（紧贴模块）
```

绝对不要：

- 从 ST-Link 的 3.3 V 取电（限流 ~100 mA）；
- 从蓝板的 3.3 V 引脚取电（走 USB 供电时同样不够）；
- 只用一个 10 µF 电容。

---

## 4. 上电后的自检顺序

固件为 ESP 加了**状态机打印**，调试串口（USART1，115200）会看到：

```
[esp] state 0 -> 1      # RESET → 等 "ready"（模块上电/复位后自己打印）
[esp] state 1 -> 2      # ATE0
[esp] state 2 -> ...    # CWMODE=2（AP 模式）
[esp] state .. -> ..    # CWSAP 设热点
[esp] state .. -> ..    # CIPMUX=0
[esp] state .. -> ..    # CIPSTART 连 192.168.4.2:8899
[esp] state .. -> 7     # READY（数据态）
```

用 `stat` 查看：

```
[stat] imu=1 esp=1 mode=IDLE frames=0 crc=0     ← esp=1 表示链路已就绪
```

---

## 5. 地面站设置

1. 笔记本 WiFi 连 **`AEAI-CAR`**（密码 `12345678`），确认拿到 `192.168.4.2`；
2. 启动地面站：`cd groundstation && python main.py`；
3. 右侧面板：
   - **类型**：`TCP Server（等小车连入）`
   - **地址**：`0.0.0.0`
   - **端口**：`8899`
4. 点「连接」，等小车连入；状态栏会显示 `链路：正常 xx.x Hz`。

### Windows 防火墙

首次监听 8899 时 Windows 会弹窗，**必须选"允许专用网络"**。
若当时点了取消：`控制面板 → Windows Defender 防火墙 → 允许应用通过防火墙`，
给 `python.exe` 勾上专用网络；或临时关掉防火墙测试。

---

## 6. 故障排查

| 现象 | 原因 | 处理 |
|---|---|---|
| `esp` 恒为 0，`[esp] state` 停在 `0 -> 1` | 模块没出 `ready`：供电不足 / 波特率不对 / TX-RX 没交叉 | 量 VCC 是否稳在 3.3 V；试 9600 波特率；对调 PA2/PA3 |
| 状态在 0/1 之间反复 | 供电跌落（模块重启） | 换独立 LDO + 加 100 µF |
| 到 CIPSTART 后回 ERROR | PC 还没连热点，或 PC 的 IP 不是 192.168.4.2 | 先连热点；用 `ipconfig` 看 IP；必要时改 `TCP_SERVER_IP` |
| 地面站显示已连接但没有数据 | 端口被防火墙拦 / 协议不匹配 | 放行 8899；确认 `frames` 在涨 |
| `frames` 涨但 `crc` 也涨 | 波特率或数据位不对 | 确认 ESP 串口 115200 8N1 |
| 连上后频繁掉线 | WiFi 干扰 / 供电再次跌落 | 换信道（`AT+CWSAP` 的第 3 个参数 5→1/6/11）；加强供电 |

---

## 7. 切回 STA 模式（加入已有路由器）

把 `firmware/Core/Inc/app_config.h` 里改成：

```c
#define ESP_WIFI_AP   0
#define WIFI_SSID     "你的路由器名"
#define WIFI_PASSWORD "你的密码"
#define TCP_SERVER_IP "笔记本在路由器下的 IP"
```

然后重烧。适合有稳定路由器的实验室环境。

---

## 8. 实测记录与最终配置（2026-12-13 晚）

### 8.1 最终拓扑：STA 加入手机热点（不用切电脑网络）

`c
#define ESP_WIFI_AP             0
#define WIFI_SSID               "YOUR_WIFI_SSID"      /* 手机热点/路由器名 */
#define WIFI_PASSWORD           "YOUR_WIFI_PASSWORD"
#define TCP_SERVER_IP           "192.168.1.100" /* 笔记本在该热点下的 IP */
`

- ESP-01S 固件：**AT v1.2.0.0 (Jul 1 2016)**；
- 笔记本与 ESP 在同一手机热点下，地面站跑 **TCP Server / 0.0.0.0 / 8899**。

### 8.2 关键：必须用透传模式才有 20 Hz

命令模式（每帧 AT+CIPSEND 往返）实测只有 **~6.9 Hz**：

`
[probe] frames=174 types={1: 173, 5: 1} elapsed=25.0s   → 6.9 Hz
`

改成透传（AT+CIPMODE=1）后：

`
[probe] frames=376 types={1: 359, 5: 17} elapsed=30.2s  → 20.2 Hz
`

**状态机顺序（AT v1.2 要求 CIPMODE 在 CIPSTART 之前）**：

`
ATE0 → AT+GMR → CWMODE → CWJAP(STA) → CIPMUX=0 → CIPMODE=1 → CIPSTART → CIPSEND → '>' → READY(透传)
`

两个坑（都已修复）：

1. **AT+CIPSEND 的 > 提示符不带换行** —— 行解析器永远碰不到，必须在字节流里识别；
2. AT+CIPMODE=1 **必须在 CIPSTART 之前**发，顺序反了 AT+CIPSEND 会回 ERROR。

### 8.3 双向验证

`
小车 → PC : 20 Hz TELEMETRY (0x01) + 1 Hz HEARTBEAT (0x05)
PC → 小车 : TARGET (0x02) → ACK ack_type=0x02 seq=42 status=OK
断链        : 1 s 无帧 → mode=EMERGENCY（安全停驻）
恢复        : 收到 HEARTBEAT → mode=IDLE（地面站已补 1 Hz 心跳）
`

### 8.4 新增命令：运行时改服务器 IP

手机热点每次给的 IP 可能变，不用重烧：

`	ext
srv 192.168.1.100       # 改 TCP 服务器地址并重连
esp                     # 查看 AT 状态机当前状态
`

### 8.5 已知限制

| 项 | 说明 |
|---|---|
| ESP8266 只支持 2.4 GHz | 5 GHz 热点连不上 |
| 手机热点需 WPA2 | WPA3-only 时旧 AT 固件可能连不上 |
| TCP 服务器 IP 变化 | 用 srv <ip> 或改 TCP_SERVER_IP 重烧 |
| 校园网 i-HDU | AT v1.2 连不上（5 GHz / WPA3 / 认证），已实测 |

### 8.6 敏感信息提醒

已把仓库里的 WIFI_SSID / WIFI_PASSWORD / TCP_SERVER_IP 换成占位符；自己跑之前填回真实值即可。
---

## 9. 又一个坑：ESP 每 ~24 s 重启一次（不是供电问题）

现象：串口里每隔一段时间出现一次模块启动日志（74880 波特率乱码 → 
eady → ATE0 → AT+GMR
→ 重新 CWJAP），同时 WIFI DISCONNECT/CONNECTED、大量 usy p... 刷屏；
但实测 3.3 V 电压始终 ≥3.2 V（多数时间 3.34 V）。

### 9.1 根因（固件状态机 bug）

esp_poll() 顶部的"命令超时"逻辑在 **READY（数据态）也会生效**：

- READY 下 s_cmd_sent 恒为 1，s_state_ms 不再更新；
- 于是 elapsed = now - s_state_ms 一直增大 → 每 3 s 触发一次 s_retry++；
- 累计 **8 次**（24 s）后执行 esp_goto(ESP_ST_RESET) → **拉低 PB0 20 ms 复位模块**；
- 模块重启 → 走一遍 
eady → ATE0 → ... → CIPSTART，周期正好 ≈ 24~30 s。

所以"每过一段时间重启"是**我们自己的固件在周期性复位模块**，不是电源问题。

### 9.2 修复

1. esp_poll() 开头：若 s_state == ESP_ST_READY 直接处理并返回，**不走命令超时/重试**；
2. usy p... 只延长本次等待（不重发命令、不刷屏）；
3. 实测：修复后连续 60 s 无 [rst] / oot 行，esp=1 state=11，rames 单调增长。

### 9.3 顺带

- 既然电压没问题，之前"供电不足"的判断可以收回；但 470 µF + 0.1 µF 旁路电容仍建议保留；
- 如果你看到 usy p... 刷屏，那是旧固件在重发 AT 命令，升级后就没有了。