# 地面站（Python + PySide6 + pyqtgraph）

## 运行

```powershell
cd groundstation
python -m pip install -r requirements.txt
python main.py
```

默认链路是**模拟器**：没有硬件也能看到小车在地图/雷达上运动、点击能下发目标点并收到 ACK，
用来先把界面和交互验收掉，再换真链路。

## 无硬件自检（三个级别，都在 tools/ 下）

```powershell
python tools/protocol_selftest.py   # 协议层：CRC 向量、组帧/拆帧、坏帧丢弃、坐标互逆
python tools/link_selftest.py       # 链路层：模拟车 -> 解析 -> 状态 -> 下发 -> 运动 -> ACK（约 9 s）
python tools/check_imports.py       # 静态检查：所有 `from ..` 相对导入能否解析（不需要装 Qt）
python tools/gui_smoketest.py       # 界面层：离屏起窗口、连模拟器、点一下、检查 ACK（需装依赖）
```

## 链路类型

| 类型 | 用途 | 配置 |
|---|---|---|
| `模拟器` | 无硬件演示 / 界面回归 | 无需配置 |
| `TCP Server` | **默认**：地面站监听，小车 ESP8266 连入 | 地址 `0.0.0.0`，端口 8899 |
| `TCP Client` | 小车开 Server，地面站主动连 | 地址填小车 IP，端口与固件一致 |
| `串口` | 有线兜底：USB-TTL 直连 | 选 COM 口 + 115200 |

## 模块划分

```
main.py                 入口
app/config.py           全局配置（链路/量程/刷新率/日志）
app/protocol.py         帧编解码 + CRC16（与固件逐字节一致，不依赖 Qt）
app/transport.py        传输抽象：串口 / TCP Client / TCP Server / 模拟器
app/worker.py           QThread：读链路 -> 解析 -> 信号发回 UI
app/state_model.py      位姿 + 轨迹环形队列 + 健康指标（线程安全）
app/logger.py           遥测 CSV 落盘（logs/）
app/simulator.py        虚拟小车（20 Hz 自发遥测，收到目标点会真的动）
app/view/coords.py      ★唯一坐标变换对：world_to_screen / screen_to_world
app/view/map_view.py    笛卡尔地图（pyqtgraph）：轨迹/朝向/速度矢量/目标点/点击下发
app/view/radar_view.py  雷达视图（QPainter）：量程环 + 方位刻度 + 读数
app/view/panel.py       连接配置、量程、视图切换、急停、日志、健康指标
app/view/main_window.py 组装 + 30 Hz 统一重绘
tools/protocol_selftest.py 协议自检（纯标准库）
tools/link_selftest.py     链路闭环自检（模拟车，纯标准库）
tools/check_imports.py     相对导入静态检查（纯标准库）
tools/gui_smoketest.py     界面离屏冒烟测试（需 PySide6）
```

## 两条硬性约定

1. **采集线程绝不碰界面**：`worker.py` 只更新 `state_model`，界面由 `QTimer`（30 Hz）统一重绘。
   否则每条数据触发一次重绘，必然卡顿（方案文档 §4.2）。
2. **坐标变换只有一对函数**：全部在 `app/view/coords.py` 里。
   正反各写一套必然对不上，典型症状是“点哪儿车往反方向跑”（方案文档 §4.3）。
   地图视图直接用 pyqtgraph 的 ViewBox 作为唯一变换，点击换算走 `coords.plot_scene_to_world()`。

## 健康指标（答辩时的“数据可靠”证据）

面板右下角实时显示：帧率、帧计数、CRC 错误数、累计收字节、最近一条 ACK、
链路是否在 1 s 内收到数据（对应固件心跳超时保护）。

## 待办

- [ ] 用真车联调后，把 `logs/` 里的 CSV 画成图放进 `../media/`
- [ ] 需要的话补：多点航点队列、框选放大、参数在线整定滑条（协议 `0x03` 已就绪）
