"""控制面板：连接配置、量程/视图切换、指令按钮、健康指标."""

from __future__ import annotations

from PySide6.QtCore import Signal
from PySide6.QtWidgets import (QCheckBox, QComboBox, QFormLayout, QGroupBox,
                               QHBoxLayout, QLabel, QLineEdit, QPushButton,
                               QRadioButton, QSpinBox, QVBoxLayout, QWidget)

from ..config import AppConfig

KIND_LABELS = [
    ("模拟器（无硬件演示）", "sim"),
    ("TCP Server（等小车连入）", "tcp_server"),
    ("TCP Client（连小车）", "tcp_client"),
    ("串口（有线兜底）", "serial"),
]


class ControlPanel(QWidget):
    """右侧操作面板."""

    connectRequested = Signal(dict)
    disconnectRequested = Signal()
    stopRequested = Signal()
    clearTrailRequested = Signal()
    rangeChanged = Signal(int)
    viewModeChanged = Signal(bool)          # True = 雷达视图
    logToggled = Signal(bool)
    targetRequested = Signal(int, int)      # 目标点输入框下发 (x_mm, y_mm)

    def __init__(self, cfg: AppConfig, parent=None) -> None:
        super().__init__(parent)
        self.cfg = cfg
        layout = QVBoxLayout(self)

        # ---------------- 链路 ----------------
        box_link = QGroupBox("链路")
        form = QFormLayout(box_link)

        self.combo_kind = QComboBox()
        for label, key in KIND_LABELS:
            self.combo_kind.addItem(label, key)
        self.combo_kind.setCurrentIndex(self._kind_index(cfg.link.kind))
        form.addRow("类型", self.combo_kind)

        self.edit_host = QLineEdit(cfg.link.host)
        form.addRow("地址", self.edit_host)

        self.spin_port = QSpinBox()
        self.spin_port.setRange(1, 65535)
        self.spin_port.setValue(cfg.link.port)
        form.addRow("端口", self.spin_port)

        self.combo_serial = QComboBox()
        self.combo_serial.setEditable(True)
        self.combo_serial.addItems(self._list_serial_ports())
        self.combo_serial.setCurrentText(cfg.link.serial_port)
        form.addRow("串口", self.combo_serial)

        self.spin_baud = QSpinBox()
        self.spin_baud.setRange(9600, 921600)
        self.spin_baud.setSingleStep(9600)
        self.spin_baud.setValue(cfg.link.baudrate)
        form.addRow("波特率", self.spin_baud)

        row = QHBoxLayout()
        self.btn_connect = QPushButton("连接")
        self.btn_disconnect = QPushButton("断开")
        self.btn_disconnect.setEnabled(False)
        row.addWidget(self.btn_connect)
        row.addWidget(self.btn_disconnect)
        form.addRow(row)
        layout.addWidget(box_link)

        self.btn_connect.clicked.connect(self._emit_connect)
        self.btn_disconnect.clicked.connect(self.disconnectRequested.emit)
        self.combo_kind.currentIndexChanged.connect(self._sync_enabled)

        # ---------------- 显示 ----------------
        box_view = QGroupBox("显示")
        form2 = QFormLayout(box_view)

        self.spin_range = QSpinBox()
        self.spin_range.setRange(500, 20000)
        self.spin_range.setSingleStep(500)
        self.spin_range.setValue(cfg.view.range_mm)
        self.spin_range.setSuffix(" mm")
        self.spin_range.valueChanged.connect(self.rangeChanged.emit)
        form2.addRow("量程", self.spin_range)

        row2 = QHBoxLayout()
        self.radio_radar = QRadioButton("雷达")
        self.radio_map = QRadioButton("地图")
        (self.radio_radar if cfg.view.show_radar else self.radio_map).setChecked(True)
        row2.addWidget(self.radio_radar)
        row2.addWidget(self.radio_map)
        self.radio_radar.toggled.connect(lambda on: self.viewModeChanged.emit(bool(on)))
        form2.addRow("视图", row2)
        layout.addWidget(box_view)

        # ---------------- 目标点（输入） ----------------
        box_tgt = QGroupBox("目标点（输入坐标）")
        form3 = QFormLayout(box_tgt)
        self.spin_tx = QSpinBox()
        self.spin_tx.setRange(-20000, 20000)
        self.spin_tx.setSingleStep(50)
        self.spin_tx.setSuffix(" mm")
        form3.addRow("X", self.spin_tx)
        self.spin_ty = QSpinBox()
        self.spin_ty.setRange(-20000, 20000)
        self.spin_ty.setSingleStep(50)
        self.spin_ty.setSuffix(" mm")
        form3.addRow("Y", self.spin_ty)
        self.btn_go = QPushButton("前往目标点")
        form3.addRow(self.btn_go)

        row_p = QHBoxLayout()
        row_p2 = QHBoxLayout()
        for _i, (_lbl, _x, _y) in enumerate((("1000,0", 1000, 0),
                                             ("0,1000", 0, 1000),
                                             ("-1000,1000", -1000, 1000),
                                             ("2000,-1500", 2000, -1500))):
            _b = QPushButton(_lbl)
            _b.setToolTip("填入并下发 %d, %d" % (_x, _y))
            _b.clicked.connect(lambda _chk=False, x=_x, y=_y: self._send_target(x, y))
            (row_p if _i < 2 else row_p2).addWidget(_b)
        form3.addRow("快捷", row_p)
        form3.addRow("", row_p2)
        layout.addWidget(box_tgt)

        self.btn_go.clicked.connect(self._emit_target)
        self.spin_tx.lineEdit().returnPressed.connect(self._emit_target)
        self.spin_ty.lineEdit().returnPressed.connect(self._emit_target)

        # ---------------- 操作 ----------------
        box_op = QGroupBox("操作")
        vop = QVBoxLayout(box_op)
        self.btn_stop = QPushButton("紧急停车 (0x06)")
        self.btn_stop.clicked.connect(self.stopRequested.emit)
        vop.addWidget(self.btn_stop)

        self.btn_clear = QPushButton("清除轨迹")
        self.btn_clear.clicked.connect(self.clearTrailRequested.emit)
        vop.addWidget(self.btn_clear)

        self.chk_log = QCheckBox("遥测落盘 CSV")
        self.chk_log.setChecked(cfg.log_csv)
        self.chk_log.toggled.connect(self.logToggled.emit)
        vop.addWidget(self.chk_log)
        layout.addWidget(box_op)

        # ---------------- 状态 ----------------
        box_stat = QGroupBox("健康指标")
        vs = QVBoxLayout(box_stat)
        self.lbl_status = QLabel("未连接")
        self.lbl_fps = QLabel("帧率：-")
        self.lbl_frames = QLabel("帧数：0   CRC 错误：0")
        self.lbl_ack = QLabel("ACK：-")
        for w in (self.lbl_status, self.lbl_fps, self.lbl_frames, self.lbl_ack):
            w.setWordWrap(True)
            vs.addWidget(w)
        layout.addWidget(box_stat)
        layout.addStretch(1)

        self._sync_enabled()

    # ---------------- 内部 ----------------
    @staticmethod
    def _kind_index(kind: str) -> int:
        for i, (_label, key) in enumerate(KIND_LABELS):
            if key == kind:
                return i
        return 0

    @staticmethod
    def _list_serial_ports() -> list:
        try:
            from serial.tools import list_ports

            return [p.device for p in list_ports.comports()] or ["COM3"]
        except Exception:
            return ["COM3"]

    def _sync_enabled(self) -> None:
        kind = self.combo_kind.currentData()
        net = kind in ("tcp_server", "tcp_client")
        self.edit_host.setEnabled(net)
        self.spin_port.setEnabled(net)
        self.combo_serial.setEnabled(kind == "serial")
        self.spin_baud.setEnabled(kind == "serial")

    def _emit_target(self) -> None:
        self.targetRequested.emit(int(self.spin_tx.value()), int(self.spin_ty.value()))

    def _send_target(self, x_mm: int, y_mm: int) -> None:
        """快捷按钮：填入输入框并立即下发."""
        self.spin_tx.setValue(int(x_mm))
        self.spin_ty.setValue(int(y_mm))
        self.targetRequested.emit(int(x_mm), int(y_mm))

    def _emit_connect(self) -> None:
        kind = self.combo_kind.currentData()
        self.connectRequested.emit({
            "kind": kind,
            "host": self.edit_host.text().strip() or "0.0.0.0",
            "port": self.spin_port.value(),
            "serial_port": self.combo_serial.currentText().strip(),
            "baudrate": self.spin_baud.value(),
        })

    # ---------------- 外部调用 ----------------
    def set_connected(self, connected: bool, text: str) -> None:
        self.btn_connect.setEnabled(not connected)
        self.btn_disconnect.setEnabled(connected)
        self.combo_kind.setEnabled(not connected)
        self.lbl_status.setText(text)

    def update_health(self, snap: dict) -> None:
        self.lbl_fps.setText("帧率：%.1f Hz" % snap["fps"])
        self.lbl_frames.setText("帧数：%d   CRC 错误：%d   收字节：%d"
                                % (snap["frames"], snap["crc_errors"], snap["rx_bytes"]))
        self.lbl_ack.setText("ACK：%s" % (snap["ack"] or "-"))

    def set_range_value(self, range_mm: int) -> None:
        self.spin_range.blockSignals(True)
        self.spin_range.setValue(range_mm)
        self.spin_range.blockSignals(False)

    def set_target_fields(self, x_mm: int, y_mm: int) -> None:
        """地图点击后把坐标同步到输入框（不触发下发）."""
        self.spin_tx.blockSignals(True)
        self.spin_ty.blockSignals(True)
        self.spin_tx.setValue(int(x_mm))
        self.spin_ty.setValue(int(y_mm))
        self.spin_tx.blockSignals(False)
        self.spin_ty.blockSignals(False)

    def current_range(self) -> int:
        return self.spin_range.value()
