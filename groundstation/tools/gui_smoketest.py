"""界面冒烟测试（离屏运行，不需要显示器，也不需要硬件）.

它真的把窗口跑起来：
    1. 用 QT_QPA_PLATFORM=offscreen 建 QApplication；
    2. 主窗口 + 模拟器链路连上；
    3. 事件循环跑 2 s，检查是否收到遥测、轨迹是否增长；
    4. 模拟一次点击下发，检查是否发出 TARGET 帧并收到 ACK；
    5. 关闭窗口退出。

用途：改完界面代码先跑它，能在没有硬件的情况下抓出「控件名写错 / 信号没接上」
这类一启动就崩的问题。

运行：
    python tools/gui_smoketest.py
"""

from __future__ import annotations

import os
import sys

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from PySide6.QtCore import QTimer                       # noqa: E402
from PySide6.QtWidgets import QApplication              # noqa: E402

from app.config import CONFIG                            # noqa: E402
from app.view.main_window import MainWindow              # noqa: E402


def main() -> int:
    app = QApplication(sys.argv)
    cfg = CONFIG
    cfg.view.show_radar = True
    win = MainWindow(cfg)
    win.show()

    result = {"ok": False, "why": "超时"}

    def on_connect() -> None:
        win._on_connect({"kind": "sim", "host": "0.0.0.0", "port": 8899,
                         "serial_port": "COM3", "baudrate": 115200})

    def phase_click() -> None:
        win._on_target(900, 600)

    def phase_check() -> None:
        snap = win.state.snapshot()
        if snap["telemetry"] is None:
            result["why"] = "没有收到遥测"
        elif len(snap["trail"]) < 3:
            result["why"] = "轨迹点太少：%d" % len(snap["trail"])
        elif not snap["ack"]:
            result["why"] = "没有收到 ACK"
        else:
            result["ok"] = True
            result["info"] = "trail=%d fps=%.1f ack=%s" % (
                len(snap["trail"]), snap["fps"], snap["ack"])
        win.close()
        app.quit()

    QTimer.singleShot(200, on_connect)
    QTimer.singleShot(600, phase_click)
    QTimer.singleShot(2600, phase_check)

    app.exec()

    if result["ok"]:
        print("[PASS] 界面冒烟：%s" % result.get("info", ""))
        return 0
    print("[FAIL] 界面冒烟：%s" % result["why"])
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
