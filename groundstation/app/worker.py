"""收数据线程：串口/TCP 读取 -> 协议解析 -> 通过 Qt 信号丢给 UI 线程.

铁律（见方案文档 §4.2）：采集线程绝不直接碰界面；UI 用 QTimer 统一重绘。
"""

from __future__ import annotations

import time
from typing import List

from PySide6.QtCore import QThread, Signal

from . import protocol as proto
from .config import AppConfig
from .state_model import AppState
from .transport import SimulatorTransport, Transport


class LinkThread(QThread):
    """独立的链路线程."""

    framesReady = Signal(list)      # list[protocol.Frame]
    statusText = Signal(str)
    errorText = Signal(str)

    def __init__(self, transport: Transport, state: AppState, cfg: AppConfig) -> None:
        super().__init__()
        self.transport = transport
        self.state = state
        self.cfg = cfg
        self.parser = proto.FrameParser()
        self._running = False

    # ---------------- 生命周期 ----------------
    def run(self) -> None:
        self._running = True
        last_err = 0.0
        try:
            self.transport.open()
        except Exception as exc:                     # 连接失败要把原因显示出来
            self.errorText.emit("打开链路失败：%s" % exc)
            self._running = False
            return

        self.statusText.emit("已连接：%s" % self.transport.name)
        last_hb = 0.0
        hb_seq = 0
        while self._running:
            try:
                # 1 Hz 心跳：小车断链会进 EMERGENCY，收到心跳才解除（协议 §4）
                now = time.monotonic()
                if now - last_hb >= 1.0:
                    last_hb = now
                    hb = proto.build_frame(proto.TYPE_HEARTBEAT, hb_seq & 0xFF)
                    hb_seq = (hb_seq + 1) & 0xFF
                    self.transport.write(hb)
                data = self.transport.read(0.02)
                frames: List[proto.Frame] = []
                if data:
                    self.state.on_bytes(len(data))
                    frames.extend(self.parser.feed(data))
                # 模拟器需要把 ACK 之类回给上位机
                if isinstance(self.transport, SimulatorTransport):
                    for pending in self.transport.drain():
                        frames.extend(self.parser.feed(pending))

                if self.parser.error_count:
                    self.state.on_crc_error(self.parser.error_count)

                if frames:
                    for frame in frames:
                        self.state.on_frame(frame)
                    self.framesReady.emit(frames)
            except Exception as exc:                 # pragma: no cover - 运行期兜底
                now = time.monotonic()
                if now - last_err > 1.0:
                    last_err = now
                    self.errorText.emit("链路异常：%s" % exc)
            self.msleep(2)

        try:
            self.transport.close()
        except Exception:
            pass
        self.statusText.emit("已断开：%s" % self.transport.name)

    # ---------------- 发送 ----------------
    def send(self, data: bytes) -> None:
        try:
            self.transport.write(data)
        except Exception as exc:                     # pragma: no cover
            self.errorText.emit("发送失败：%s" % exc)

    def stop(self) -> None:
        self._running = False
        self.wait(1000)
