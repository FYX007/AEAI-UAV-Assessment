"""地图视图：笛卡尔网格 + 轨迹 + 车体（带朝向）+ 速度矢量 + 目标点 + 点击下发.

绘图用 pyqtgraph（轨迹点几千个也不卡），数据空间就是世界坐标 mm，
所以「点击 -> 世界坐标」只有一条路径：coords.plot_scene_to_world()。
"""

from __future__ import annotations

import math
from typing import List, Optional, Tuple

import pyqtgraph as pg
from PySide6.QtCore import Qt, Signal
from PySide6.QtGui import QColor

from .. import protocol as proto
from . import coords


class MapView(pg.PlotWidget):
    """笛卡尔地图."""

    targetClicked = Signal(int, int)       # 世界坐标 (mm)

    def __init__(self, range_mm: int = 3000, parent=None) -> None:
        super().__init__(parent=parent)
        self.range_mm = range_mm
        self.setBackground("#101418")
        self.showGrid(x=True, y=True, alpha=0.25)
        self.setAspectLocked(True)
        self.setMenuEnabled(False)
        self.setMouseEnabled(x=True, y=True)     # 允许滚轮缩放 / 拖动平移
        self.setXRange(-range_mm, range_mm, padding=0)
        self.setYRange(-range_mm, range_mm, padding=0)
        self.getPlotItem().setLabel("bottom", "X / mm")
        self.getPlotItem().setLabel("left", "Y / mm")

        # 原点十字
        self.addItem(pg.InfiniteLine(pos=0, angle=0,
                                     pen=pg.mkPen("#243040", width=1)))
        self.addItem(pg.InfiniteLine(pos=0, angle=90,
                                     pen=pg.mkPen("#243040", width=1)))

        self._trail_item = pg.PlotDataItem(pen=pg.mkPen("#3fa9f5", width=2))
        self.addItem(self._trail_item)

        self._car_marker = pg.ScatterPlotItem(size=13, symbol="t",
                                              brush=pg.mkBrush("#ffd166"),
                                              pen=pg.mkPen("#aa7a10"))
        self.addItem(self._car_marker)

        self._heading_line = pg.PlotDataItem(pen=pg.mkPen("#ffd166", width=2))
        self.addItem(self._heading_line)

        self._vel_line = pg.PlotDataItem(pen=pg.mkPen("#06d6a0", width=2,
                                                      style=Qt.DashLine))
        self.addItem(self._vel_line)

        self._target_marker = pg.ScatterPlotItem(size=15, symbol="star",
                                                 brush=pg.mkBrush("#ef476f"),
                                                 pen=pg.mkPen("#8d1f38"))
        self.addItem(self._target_marker)

        self._target_line = pg.PlotDataItem(pen=pg.mkPen("#ef476f", width=1,
                                                         style=Qt.DashLine))
        self.addItem(self._target_line)

        self._preview_marker = pg.ScatterPlotItem(size=10, symbol="o",
                                                  brush=pg.mkBrush(255, 255, 255, 90),
                                                  pen=pg.mkPen("#ffffff"))
        self.addItem(self._preview_marker)
        self._preview_xy: Optional[Tuple[float, float]] = None

        self.scene().sigMouseClicked.connect(self._on_mouse_clicked)

    # ---------------- 点击 ----------------
    def _on_mouse_clicked(self, event) -> None:
        vb = self.getViewBox()
        if not vb.sceneBoundingRect().contains(event.scenePos()):
            return
        x_mm, y_mm = coords.plot_scene_to_world(self, event.scenePos())
        # 合法性裁剪：超出量程的点击直接忽略（对应协议 §4.2 的越界拒绝）
        if abs(x_mm) > self.range_mm * 1.5 or abs(y_mm) > self.range_mm * 1.5:
            return
        self._preview_xy = (x_mm, y_mm)
        self._preview_marker.setData([x_mm], [y_mm])
        self.targetClicked.emit(int(round(x_mm)), int(round(y_mm)))

    # ---------------- 刷新 ----------------
    def update_view(self, snapshot: dict) -> None:
        trail: List[Tuple[float, float]] = snapshot.get("trail") or []
        if trail:
            xs = [p[0] for p in trail]
            ys = [p[1] for p in trail]
            self._trail_item.setData(xs, ys)
        else:
            self._trail_item.setData([], [])

        tele: Optional[proto.Telemetry] = snapshot.get("telemetry")
        if tele is None:
            self._car_marker.setData([], [])
            self._heading_line.setData([], [])
            self._vel_line.setData([], [])
            self._target_marker.setData([], [])
            self._target_line.setData([], [])
            return

        x, y = float(tele.x_mm), float(tele.y_mm)
        self._car_marker.setData([x], [y])

        yaw_rad = math.radians(tele.yaw_deg)
        head_len = max(120.0, self.range_mm * 0.06)
        self._heading_line.setData(
            [x, x + head_len * math.cos(yaw_rad)],
            [y, y + head_len * math.sin(yaw_rad)])

        # 速度矢量：长度按 v * 0.5 s
        if abs(tele.v_mmps) > 5:
            v_len = tele.v_mmps * 0.5
            self._vel_line.setData(
                [x, x + v_len * math.cos(yaw_rad)],
                [y, y + v_len * math.sin(yaw_rad)])
        else:
            self._vel_line.setData([], [])

        target = snapshot.get("target")
        if target is not None:
            tx, ty = float(target[0]), float(target[1])
            self._target_marker.setData([tx], [ty])
            self._target_line.setData([x, tx], [y, ty])
        else:
            self._target_marker.setData([], [])
            self._target_line.setData([], [])

    def set_range(self, range_mm: int) -> None:
        self.range_mm = range_mm
        self.setXRange(-range_mm, range_mm, padding=0)
        self.setYRange(-range_mm, range_mm, padding=0)
