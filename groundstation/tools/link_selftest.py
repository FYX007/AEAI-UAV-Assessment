"""链路闭环自检（不需要 Qt、不需要 pyserial，也不需要硬件）.

它驱动的是**真实代码路径**：
    SimulatorTransport（模拟小车）
      -> FrameParser（与固件同一套协议解析）
      -> AppState（界面读的状态容器）
      -> 点击下发 TARGET -> 模拟小车运动 -> 遥测收敛 -> ACK 回传

跑通它，等于把「点击 -> 下发 -> 车动 -> 回传 -> 界面刷新」这条链路
在没有界面的情况下验证过一遍。

运行：
    python tools/link_selftest.py
"""

from __future__ import annotations

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from app import protocol as proto                    # noqa: E402
from app.config import CONFIG                        # noqa: E402
from app.state_model import AppState                 # noqa: E402
from app.transport import SimulatorTransport         # noqa: E402


def check(cond: bool, msg: str) -> None:
    if not cond:
        raise AssertionError(msg)


def pump(transport, parser, state, seconds: float) -> int:
    """像 worker 线程那样按 2 ms 节拍读链路，返回处理到的帧数."""
    deadline = time.monotonic() + seconds
    frames = 0
    while time.monotonic() < deadline:
        data = transport.read(0.02)
        if data:
            for frame in parser.feed(data):
                state.on_frame(frame)
                frames += 1
        for pending in transport.drain():
            for frame in parser.feed(pending):
                state.on_frame(frame)
                frames += 1
        time.sleep(0.002)
    return frames


def main() -> int:
    cfg = CONFIG
    cfg.link.kind = "sim"
    cfg.view.trail_max_points = 500

    transport = SimulatorTransport(cfg.link)
    state = AppState(cfg)
    parser = proto.FrameParser()

    transport.open()
    frames = pump(transport, parser, state, 0.5)
    check(frames >= 5, "0.5 s 内至少应有 5 帧遥测，实际 %d" % frames)
    snap = state.snapshot()
    check(snap["telemetry"] is not None, "应收到遥测")
    check(snap["link_ok"], "链路应判定为正常")
    print("[PASS] 遥测接收：%d 帧 / 0.5 s，帧率 %.1f Hz" % (frames, snap["fps"]))

    # 点击下发：模拟界面点击 (1200, 900) mm
    seq = 1
    target = proto.Target(x_mm=1200, y_mm=900, v_max_mmps=0)
    transport.write(proto.build_frame(proto.TYPE_TARGET, seq, target.pack()))
    state.set_target(1200, 900)

    # 跑 8 s 仿真时间（模拟车按运动学模型走）
    pump(transport, parser, state, 8.0)
    snap = state.snapshot()
    tele = snap["telemetry"]
    check(tele is not None, "应有遥测")
    dist = ((tele.x_mm - 1200) ** 2 + (tele.y_mm - 900) ** 2) ** 0.5
    check(dist < 80.0, "8 s 后应基本到达目标，剩余 %.0f mm" % dist)
    check(snap["ack"].startswith("TARGET"), "应收到 TARGET 的 ACK，实际：%s" % snap["ack"])
    print("[PASS] 点击下发：剩余距离 %.0f mm，ACK=%s，轨迹点 %d"
          % (dist, snap["ack"], len(snap["trail"])))

    # 停车指令
    transport.write(proto.build_frame(proto.TYPE_STOP, 2))
    pump(transport, parser, state, 1.0)
    snap = state.snapshot()
    check(snap["telemetry"].v_mmps <= 60, "停车后速度应降下来")
    print("[PASS] 停车指令：v=%d mm/s" % snap["telemetry"].v_mmps)

    # CRC 错误帧必须被丢弃且计数
    bad = bytearray(transport.car.telemetry_frame())
    bad[-1] ^= 0xFF
    before = parser.error_count
    for _ in parser.feed(bytes(bad)):
        raise AssertionError("CRC 错误帧不应被接受")
    check(parser.error_count == before + 1, "CRC 错误计数应 +1")
    print("[PASS] 错误帧丢弃：crc_errors=%d" % parser.error_count)

    transport.close()
    print("\n链路闭环自检通过")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
