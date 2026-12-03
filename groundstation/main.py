"""地面站入口：python main.py

无硬件时默认用「模拟器」链路，直接能看到车在雷达/地图上跑、点击能下发目标点。
"""

from __future__ import annotations

import sys

from PySide6.QtWidgets import QApplication

from app.config import CONFIG
from app.view.main_window import MainWindow


def main() -> int:
    app = QApplication(sys.argv)
    app.setApplicationName("AEAI 地面站")
    window = MainWindow(CONFIG)
    window.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
