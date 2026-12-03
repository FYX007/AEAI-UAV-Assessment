"""坐标变换（全项目**唯一**的一对函数，别处不许再写反变换）.

方案文档里那条“必须守住的约定”：
    坐标变换只保留一对 world_to_screen / screen_to_world，
    正反各写一套必然对不上，典型症状是“点哪儿车往反方向跑”。

本文件把所有换算集中在这里，并显式处理：
    1. y 轴翻转（屏幕像素向下为正，世界里 y 向上为正）；
    2. 量程/比例尺（mm -> px）；
    3. 视图中心偏移。

用法：
    view = WorldTransform(width, height, center=(0, 0), scale=0.1, y_up=True)
    px, py = view.world_to_screen(x_mm, y_mm)
    x_mm, y_mm = view.screen_to_world(px, py)
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Tuple


@dataclass
class WorldTransform:
    """世界(mm) <-> 屏幕(px) 的仿射变换（等比缩放 + 平移 + y 翻不翻转）."""

    width: int
    height: int
    center_x_mm: float = 0.0
    center_y_mm: float = 0.0
    scale: float = 0.1              # 每 mm 对应多少像素（0.1 = 1 mm -> 0.1 px）
    y_up: bool = True               # True: 世界 y 向上为正

    # ---------- 屏幕 <-> 世界 ----------
    def world_to_screen(self, x_mm: float, y_mm: float) -> Tuple[float, float]:
        px = self.width * 0.5 + (x_mm - self.center_x_mm) * self.scale
        dy = (y_mm - self.center_y_mm) * self.scale
        py = self.height * 0.5 - dy if self.y_up else self.height * 0.5 + dy
        return px, py

    def screen_to_world(self, px: float, py: float) -> Tuple[float, float]:
        x_mm = (px - self.width * 0.5) / self.scale + self.center_x_mm
        dy = (self.height * 0.5 - py) if self.y_up else (py - self.height * 0.5)
        y_mm = dy / self.scale + self.center_y_mm
        return x_mm, y_mm

    # ---------- 便捷换算 ----------
    def mm_to_px(self, mm: float) -> float:
        return mm * self.scale

    def px_to_mm(self, px: float) -> float:
        return px / self.scale

    def fit_range(self, half_range_mm: float) -> None:
        """按「半量程」自动定比例尺，保证圆形量程完整落在画布内."""
        half_px = min(self.width, self.height) * 0.5 - 12.0
        if half_range_mm > 0:
            self.scale = half_px / half_range_mm


def polar_to_xy(radius_mm: float, bearing_deg: float) -> Tuple[float, float]:
    """雷达视图用：极坐标(量程, 方位角) -> 世界坐标(mm)（逆时针为正）."""
    rad = math.radians(bearing_deg)
    return radius_mm * math.cos(rad), radius_mm * math.sin(rad)


def xy_to_polar(x_mm: float, y_mm: float) -> Tuple[float, float]:
    """世界坐标 -> (量程, 方位角)，与 polar_to_xy 严格互逆."""
    return math.hypot(x_mm, y_mm), math.degrees(math.atan2(y_mm, x_mm))


# --------------------------------------------------------------------------
# 地图视图的坐标换算
# --------------------------------------------------------------------------
# 地图视图用 pyqtgraph 的 PlotWidget，其数据空间**直接就是世界 mm**，
# 所以这里不自己再写一套变换，只把 ViewBox 的 mapSceneToView / mapFromView
# 包装成唯一的入口，保证点击坐标和绘图坐标永远出自同一个变换。
def plot_scene_to_world(plot_item, scene_pos) -> Tuple[float, float]:
    """鼠标场景坐标 -> 世界坐标 (mm)."""
    point = plot_item.getViewBox().mapSceneToView(scene_pos)
    return float(point.x()), float(point.y())


def plot_world_to_scene(plot_item, x_mm: float, y_mm: float):
    """世界坐标 (mm) -> 场景坐标（画自定义图元时用）."""
    from PySide6.QtCore import QPointF

    return plot_item.getViewBox().mapFromView(QPointF(x_mm, y_mm))
