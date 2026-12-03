"""极坐标雷达视图（QPainter 手绘，风格对齐任务书图 1 的雷达显示终端）.

为什么要单独写一个雷达视图：
考核只要求「图形化呈现位置/姿态/速度/轨迹」，但雷达视图更直观地体现
「量程 + 方位角」，也方便答辩时讲清楚极坐标与笛卡尔坐标的换算（coords.py）。
"""

from __future__ import annotations

import math
from typing import List, Optional, Tuple

from PySide6.QtCore import QPointF, Qt, Signal
from PySide6.QtGui import QBrush, QColor, QFont, QPainter, QPen, QPolygonF
from PySide6.QtWidgets import QSizePolicy, QWidget

from .. import protocol as proto
from .coords import WorldTransform, polar_to_xy, xy_to_polar


class RadarView(QWidget):
    """圆形雷达：同心量程环 + 30° 方位刻度 + 轨迹 + 车体三角 + 目标点."""

    targetClicked = Signal(int, int)

    def __init__(self, range_mm: int = 3000, parent=None) -> None:
        super().__init__(parent)
        self.range_mm = range_mm
        self.setMinimumSize(320, 320)
        self.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Expanding)
        self.setAutoFillBackground(False)
        self._snapshot: dict = {}
        self._transform = WorldTransform(640, 640, scale=0.1)
        self._recalc()

    # ---------------- 几何 ----------------
    def _recalc(self) -> None:
        self._transform.width = max(1, self.width())
        self._transform.height = max(1, self.height())
        self._transform.center_x_mm = 0.0
        self._transform.center_y_mm = 0.0
        self._transform.y_up = True
        self._transform.fit_range(self.range_mm)

    def resizeEvent(self, event) -> None:  # noqa: N802 - Qt 命名
        super().resizeEvent(event)
        self._recalc()

    def set_range(self, range_mm: int) -> None:
        self.range_mm = range_mm
        self._recalc()
        self.update()

    def update_view(self, snapshot: dict) -> None:
        self._snapshot = snapshot
        self.update()

    # ---------------- 交互 ----------------
    def mousePressEvent(self, event) -> None:  # noqa: N802
        if event.button() != Qt.LeftButton:
            return
        pos = event.position()
        x_mm, y_mm = self._transform.screen_to_world(pos.x(), pos.y())
        if math.hypot(x_mm, y_mm) > self.range_mm * 1.05:
            return                      # 环外的点击不算
        self.targetClicked.emit(int(round(x_mm)), int(round(y_mm)))

    # ---------------- 绘制 ----------------
    def paintEvent(self, event) -> None:  # noqa: N802
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing, True)
        p.fillRect(self.rect(), QColor("#0b0f13"))

        cx, cy = self._transform.width * 0.5, self._transform.height * 0.5
        radius_px = self._transform.mm_to_px(self.range_mm)

        # 量程环
        for frac in (0.25, 0.5, 0.75, 1.0):
            pen = QPen(QColor("#1f3b2d") if frac < 1.0 else QColor("#2e6b4f"))
            pen.setWidthF(1.2 if frac < 1.0 else 1.8)
            p.setPen(pen)
            r = radius_px * frac
            p.drawEllipse(QPointF(cx, cy), r, r)

        # 30° 方位刻度
        p.setPen(QPen(QColor("#1f3b2d"), 1.0))
        for deg in range(0, 360, 30):
            x2, y2 = polar_to_xy(self.range_mm, deg)
            px, py = self._transform.world_to_screen(x2, y2)
            p.drawLine(QPointF(cx, cy), QPointF(px, py))

        # 量程文字
        p.setPen(QPen(QColor("#6f8f83")))
        p.setFont(QFont("Consolas", 8))
        for frac in (0.5, 1.0):
            p.drawText(int(cx) + 4, int(cy - radius_px * frac) - 4,
                       "%d mm" % int(self.range_mm * frac))

        snap = self._snapshot
        trail: List[Tuple[float, float]] = snap.get("trail") or []

        # 轨迹
        if len(trail) >= 2:
            p.setPen(QPen(QColor(63, 169, 245, 190), 1.6))
            prev = None
            for (x_mm, y_mm) in trail:
                pt = QPointF(*self._transform.world_to_screen(x_mm, y_mm))
                if prev is not None:
                    p.drawLine(prev, pt)
                prev = pt

        tele: Optional[proto.Telemetry] = snap.get("telemetry")
        target = snap.get("target")

        # 目标点 + 连线
        if target is not None:
            tx, ty = float(target[0]), float(target[1])
            tp = QPointF(*self._transform.world_to_screen(tx, ty))
            p.setPen(QPen(QColor(239, 71, 111), 1.2, Qt.DashLine))
            if tele is not None:
                p.drawLine(QPointF(*self._transform.world_to_screen(tele.x_mm, tele.y_mm)), tp)
            p.setBrush(QBrush(QColor("#ef476f")))
            p.drawEllipse(tp, 4.5, 4.5)

        if tele is None:
            p.end()
            return

        # 车体：带朝向的三角形 + 速度矢量
        car = QPointF(*self._transform.world_to_screen(tele.x_mm, tele.y_mm))
        yaw = math.radians(tele.yaw_deg)
        size = 9.0
        tip = QPointF(car.x() + size * math.cos(yaw), car.y() - size * math.sin(yaw))
        left = QPointF(car.x() + size * 0.7 * math.cos(yaw + math.radians(140)),
                       car.y() - size * 0.7 * math.sin(yaw + math.radians(140)))
        right = QPointF(car.x() + size * 0.7 * math.cos(yaw - math.radians(140)),
                        car.y() - size * 0.7 * math.sin(yaw - math.radians(140)))
        p.setPen(QPen(QColor("#ffd166"), 1.2))
        p.setBrush(QBrush(QColor(255, 209, 102, 200)))
        p.drawPolygon(QPolygonF([tip, left, right]))

        if abs(tele.v_mmps) > 5:
            v_end = polar_to_xy(tele.v_mmps * 0.5, tele.yaw_deg)
            vp = QPointF(*self._transform.world_to_screen(tele.x_mm + v_end[0],
                                                          tele.y_mm + v_end[1]))
            p.setPen(QPen(QColor("#06d6a0"), 2.0))
            p.drawLine(car, vp)

        # 读数
        p.setPen(QPen(QColor("#cfe3da")))
        p.setFont(QFont("Consolas", 9))
        r_mm, bearing = xy_to_polar(tele.x_mm, tele.y_mm)
        p.drawText(8, 16, "RANGE %d mm" % self.range_mm)
        p.drawText(8, 32, "R=%d mm  B=%d deg" % (int(r_mm), int(bearing)))
        p.drawText(8, 48, "HDG=%d.%02d deg" % (int(tele.yaw_deg),
                                               int(abs(tele.yaw_deg) * 100) % 100))
        p.drawText(8, 64, "V=%d mm/s  %s" % (tele.v_mmps, tele.mode_name))
        p.end()
