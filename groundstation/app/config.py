"""全局配置：默认参数集中在这里，界面上的「设置」都落在这个对象上."""

from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path

# CSV 固定落盘目录：与从哪个目录启动无关，永远是 groundstation/logs
_LOG_DIR = str(Path(__file__).resolve().parent.parent / "logs")


@dataclass
class LinkConfig:
    """链路配置."""

    kind: str = "sim"          # sim | tcp_client | tcp_server | serial
    # TCP
    host: str = "0.0.0.0"      # tcp_server 监听地址 / tcp_client 目标地址
    port: int = 8899
    # 串口（有线兜底：USB-TTL 直连）
    serial_port: str = "COM3"
    baudrate: int = 115200


@dataclass
class ViewConfig:
    """视图与量程."""

    range_mm: int = 3000            # 地图/雷达默认量程 ±3000 mm
    trail_max_points: int = 2000    # 轨迹点上限（超出丢最旧，防卡顿）
    refresh_hz: int = 30            # 统一重绘频率（20~30 Hz，不跟数据逐帧重绘）
    show_radar: bool = True         # True: 雷达视图；False: 笛卡尔地图
    y_axis_left_positive: bool = True   # y 轴向上为正（屏幕像素是向下的，需翻转）


@dataclass
class AppConfig:
    link: LinkConfig = field(default_factory=LinkConfig)
    view: ViewConfig = field(default_factory=ViewConfig)
    # 健康指标
    link_timeout_ms: int = 1000     # 1 s 未收帧判定断链
    log_csv: bool = True            # 是否把遥测落盘（复盘用）
    log_dir: str = _LOG_DIR


CONFIG = AppConfig()
