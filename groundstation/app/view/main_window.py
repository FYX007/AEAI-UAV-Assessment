"""主窗口：把「采集线程 / 状态 / 视图」拼起来，并用 QTimer 统一重绘.

关键设计（对应方案文档 §4.2 “界面不卡顿”）：
    * 数据到达只更新 AppState，不触发任何重绘；
    * 一个 30 Hz 的 QTimer 统一取快照 -> 刷新两个视图 + 指标，
      所以即使遥测 20 Hz、突发送达也不会把 UI 拖慢。
"""

from __future__ import annotations

from typing import Optional

from PySide6.QtCore import Qt, QTimer
from PySide6.QtWidgets import (QHBoxLayout, QLabel, QMainWindow, QSplitter,
                               QStackedWidget, QStatusBar, QWidget)

from .. import protocol as proto
from ..config import AppConfig
from ..logger import CsvLogger
from ..state_model import AppState
from ..transport import create_transport
from ..worker import LinkThread
from .map_view import MapView
from .panel import ControlPanel
from .radar_view import RadarView


class MainWindow(QMainWindow):
    def __init__(self, cfg: AppConfig) -> None:
        super().__init__()
        self.cfg = cfg
        self.state = AppState(cfg)
        self.worker: Optional[LinkThread] = None
        self.logger = CsvLogger(cfg.log_dir)
        self._seq = 0

        self.setWindowTitle("AEAI 地面站 —— 小车遥测 / 点击下发")
        self.resize(1180, 720)

        # ---------------- 视图区 ----------------
        self.radar = RadarView(range_mm=cfg.view.range_mm)
        self.map = MapView(range_mm=cfg.view.range_mm)
        self.stack = QStackedWidget()
        self.stack.addWidget(self.radar)     # index 0
        self.stack.addWidget(self.map)       # index 1
        self.stack.setCurrentIndex(0 if cfg.view.show_radar else 1)

        self.panel = ControlPanel(cfg)

        splitter = QSplitter(Qt.Horizontal)
        splitter.addWidget(self.stack)
        splitter.addWidget(self.panel)
        splitter.setStretchFactor(0, 4)
        splitter.setStretchFactor(1, 1)
        splitter.setSizes([900, 280])

        central = QWidget()
        layout = QHBoxLayout(central)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.addWidget(splitter)
        self.setCentralWidget(central)

        # ---------------- 状态栏 ----------------
        self.lbl_link = QLabel("链路：未连接")
        self.status = QStatusBar()
        self.status.addWidget(self.lbl_link)
        self.setStatusBar(self.status)

        # ---------------- 信号 ----------------
        self.panel.connectRequested.connect(self._on_connect)
        self.panel.disconnectRequested.connect(self._on_disconnect)
        self.panel.stopRequested.connect(self._on_stop)
        self.panel.clearTrailRequested.connect(self._on_clear)
        self.panel.rangeChanged.connect(self._on_range)
        self.panel.viewModeChanged.connect(self._on_view_mode)
        self.panel.logToggled.connect(self._on_log_toggle)
        self.panel.targetRequested.connect(self._on_target)
        self.radar.targetClicked.connect(self._on_target)
        self.map.targetClicked.connect(self._on_target)

        # ---------------- 统一重绘 ----------------
        self.timer = QTimer(self)
        self.timer.timeout.connect(self._refresh)
        self.timer.start(max(10, int(1000 / max(1, cfg.view.refresh_hz))))

    # ---------------- 链路控制 ----------------
    def _on_connect(self, conf: dict) -> None:
        self._on_disconnect()
        self.cfg.link.kind = conf["kind"]
        self.cfg.link.host = conf["host"]
        self.cfg.link.port = conf["port"]
        self.cfg.link.serial_port = conf["serial_port"]
        self.cfg.link.baudrate = conf["baudrate"]

        try:
            transport = create_transport(self.cfg.link)
        except Exception as exc:
            self.status.showMessage("创建链路失败：%s" % exc, 5000)
            return

        self.worker = LinkThread(transport, self.state, self.cfg)
        self.worker.statusText.connect(self._on_link_status)
        self.worker.errorText.connect(lambda t: self.status.showMessage(t, 6000))
        self.worker.framesReady.connect(self._on_frames)
        self.worker.start()
        self.panel.set_connected(True, "连接中：%s" % transport.name)

        if self.cfg.log_csv and not self.logger.is_open:
            path = self.logger.open()
            self.status.showMessage("遥测落盘：%s" % path, 4000)

    def _on_disconnect(self) -> None:
        if self.worker is not None:
            self.worker.stop()
            self.worker = None
        self.panel.set_connected(False, "未连接")
        self.lbl_link.setText("链路：未连接")

    def _on_link_status(self, text: str) -> None:
        self.lbl_link.setText("链路：%s" % text)
        self.status.showMessage(text, 4000)

    # ---------------- 数据 ----------------
    def _on_frames(self, frames: list) -> None:
        for frame in frames:
            if frame.ftype == proto.TYPE_TELEMETRY:
                try:
                    self.logger.write(proto.Telemetry.unpack(frame.payload))
                except ValueError:
                    pass

    def _on_target(self, x_mm: int, y_mm: int) -> None:
        if self.worker is None:
            self.status.showMessage("未连接：目标点未下发", 3000)
            return
        self._seq = (self._seq + 1) & 0xFF
        payload = proto.Target(x_mm=x_mm, y_mm=y_mm, v_max_mmps=0).pack()
        self.worker.send(proto.build_frame(proto.TYPE_TARGET, self._seq, payload))
        self.state.set_target(x_mm, y_mm)
        self.panel.set_target_fields(x_mm, y_mm)
        self.status.showMessage("下发目标点 (%d, %d) mm" % (x_mm, y_mm), 2000)

    def _on_stop(self) -> None:
        if self.worker is None:
            return
        self._seq = (self._seq + 1) & 0xFF
        self.worker.send(proto.build_frame(proto.TYPE_STOP, self._seq))
        self.state.clear_target()
        self.status.showMessage("已发送停车指令", 2000)

    def _on_clear(self) -> None:
        self.state.clear_trail()

    def _on_range(self, value: int) -> None:
        self.cfg.view.range_mm = value
        self.radar.set_range(value)
        self.map.set_range(value)

    def _on_view_mode(self, radar: bool) -> None:
        self.cfg.view.show_radar = bool(radar)
        self.stack.setCurrentIndex(0 if radar else 1)

    def _on_log_toggle(self, on: bool) -> None:
        self.cfg.log_csv = bool(on)
        if on and not self.logger.is_open:
            self.status.showMessage("遥测落盘：%s" % self.logger.open(), 4000)
        elif not on and self.logger.is_open:
            self.logger.close()

    # ---------------- 刷新 ----------------
    def _refresh(self) -> None:
        snap = self.state.snapshot()
        self.radar.update_view(snap)
        self.map.update_view(snap)
        self.panel.update_health(snap)
        if snap["link_ok"]:
            self.lbl_link.setText("链路：正常  %.1f Hz" % snap["fps"])
        else:
            self.lbl_link.setText("链路：无数据（>%d ms）" % self.cfg.link_timeout_ms)

    # ---------------- 退出 ----------------
    def closeEvent(self, event) -> None:  # noqa: N802
        self._on_disconnect()
        self.logger.close()
        super().closeEvent(event)
