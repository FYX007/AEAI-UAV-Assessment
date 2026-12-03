"""应用状态：最新位姿 + 轨迹环形队列 + 健康指标（与 Qt 解耦，便于单测）."""

from __future__ import annotations

import threading
import time
from collections import deque
from dataclasses import dataclass
from typing import Deque, List, Optional, Tuple

from . import protocol as proto
from .config import AppConfig


@dataclass
class Health:
    """界面右下角显示的健康指标 —— 体现「数据可靠」这一考核点."""

    frames: int = 0
    crc_errors: int = 0
    last_frame_ms: float = 0.0
    rx_bytes: int = 0
    fps: float = 0.0
    link_ok: bool = False

    def reset(self) -> None:
        self.frames = 0
        self.crc_errors = 0
        self.last_frame_ms = 0.0
        self.rx_bytes = 0
        self.fps = 0.0
        self.link_ok = False


class AppState:
    """线程安全的状态容器：worker 线程写，UI 线程读."""

    def __init__(self, cfg: AppConfig) -> None:
        self.cfg = cfg
        self._lock = threading.Lock()
        self.health = Health()
        self.telemetry: Optional[proto.Telemetry] = None
        self.ack_text: str = ""
        self.target: Optional[Tuple[int, int]] = None   # 最近一次下发的目标点
        self.trail: Deque[Tuple[float, float]] = deque(maxlen=cfg.view.trail_max_points)
        self._frame_times: Deque[float] = deque(maxlen=40)
        self._t0 = time.monotonic()

    # ---------------- worker 线程调用 ----------------
    def on_bytes(self, n: int) -> None:
        with self._lock:
            self.health.rx_bytes += n

    def on_frame(self, frame: proto.Frame) -> None:
        now = time.monotonic()
        with self._lock:
            self.health.frames += 1
            self.health.last_frame_ms = now * 1000.0
            self._frame_times.append(now)
            if frame.ftype == proto.TYPE_TELEMETRY:
                try:
                    tele = proto.Telemetry.unpack(frame.payload)
                except ValueError:
                    return
                self.telemetry = tele
                self.trail.append((float(tele.x_mm), float(tele.y_mm)))
            elif frame.ftype == proto.TYPE_ACK:
                try:
                    ack = proto.Ack.unpack(frame.payload)
                except ValueError:
                    return
                self.ack_text = "%s seq=%d -> %s" % (
                    proto.TYPE_NAMES.get(ack.ack_type, "?"), ack.ack_seq, ack.status_name)

    def on_crc_error(self, count: int) -> None:
        with self._lock:
            self.health.crc_errors = count

    def on_link(self, ok: bool) -> None:
        with self._lock:
            self.health.link_ok = ok

    # ---------------- UI 线程调用 ----------------
    def snapshot(self) -> dict:
        """一次性取走 UI 需要的所有数据，减少锁竞争."""
        now = time.monotonic()
        with self._lock:
            times = list(self._frame_times)
            fps = 0.0
            if len(times) >= 2 and (times[-1] - times[0]) > 0:
                fps = (len(times) - 1) / (times[-1] - times[0])
            link_ok = (self.health.last_frame_ms > 0.0 and
                       (now * 1000.0 - self.health.last_frame_ms) < self.cfg.link_timeout_ms)
            return {
                "telemetry": self.telemetry,
                "trail": list(self.trail),
                "target": self.target,
                "ack": self.ack_text,
                "frames": self.health.frames,
                "crc_errors": self.health.crc_errors,
                "rx_bytes": self.health.rx_bytes,
                "fps": fps,
                "link_ok": link_ok,
                "uptime_s": now - self._t0,
            }

    def set_target(self, x_mm: int, y_mm: int) -> None:
        with self._lock:
            self.target = (int(x_mm), int(y_mm))

    def clear_target(self) -> None:
        with self._lock:
            self.target = None

    def clear_trail(self) -> None:
        with self._lock:
            self.trail.clear()
