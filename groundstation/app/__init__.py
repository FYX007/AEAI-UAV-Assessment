"""AEAI 地面站 —— 小车遥测显示与点击下发.

模块划分（与 docs/通信协议.md 对应）：
    app/protocol.py   帧编解码 + CRC16，与固件 App/Src/protocol.c 逐字节一致
    app/transport.py  传输抽象：串口 / TCP / 模拟器（界面层不关心底层是哪种）
    app/worker.py     独立线程收数据 -> 队列，绝不阻塞 UI
    app/state_model.py 最新位姿 + 轨迹环形队列 + 健康指标
    app/view/         视图层：地图、雷达、控制面板、主窗口
"""

__version__ = "0.1.0"
