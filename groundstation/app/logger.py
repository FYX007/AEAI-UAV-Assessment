"""CSV 落盘：把遥测写进 logs/ 便于复盘与出图（考核要“数据可信、可复盘”）."""

from __future__ import annotations

import csv
import os
import time
from typing import Optional

from . import protocol as proto


class CsvLogger:
    """一个遥测帧一行：wallclock, t_ms, x_mm, y_mm, yaw_deg, v_mmps, w_dps, mode, flags."""

    HEADER = ["wallclock", "t_ms", "x_mm", "y_mm", "yaw_deg",
              "v_mmps", "w_dps", "mode", "flags"]

    def __init__(self, log_dir: str = "logs") -> None:
        self.log_dir = log_dir
        self._file = None
        self._writer: Optional[csv.writer] = None
        self._t0 = time.monotonic()
        self.path: Optional[str] = None

    def open(self) -> str:
        os.makedirs(self.log_dir, exist_ok=True)
        self.path = os.path.join(self.log_dir,
                                 time.strftime("telemetry_%Y%m%d_%H%M%S.csv"))
        self._file = open(self.path, "w", newline="", encoding="utf-8")
        self._writer = csv.writer(self._file)
        self._writer.writerow(self.HEADER)
        self._file.flush()
        self._t0 = time.monotonic()
        print("[log] CSV -> %s" % os.path.abspath(self.path), flush=True)
        return self.path

    def write(self, tele: proto.Telemetry) -> None:
        if self._writer is None:
            return
        self._writer.writerow([
            time.strftime("%Y-%m-%d %H:%M:%S"),
            int((time.monotonic() - self._t0) * 1000),
            tele.x_mm, tele.y_mm,
            "%.2f" % tele.yaw_deg,
            tele.v_mmps,
            "%.2f" % (tele.w_cdps / 100.0),
            tele.mode, tele.flags,
        ])
        self._file.flush()

    def close(self) -> None:
        if self._file is not None:
            try:
                self._file.close()
            finally:
                self._file = None
                self._writer = None

    @property
    def is_open(self) -> bool:
        return self._file is not None
