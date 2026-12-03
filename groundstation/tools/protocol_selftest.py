"""协议自检（纯标准库，无需硬件、无需 Qt）.

用途：
    1. 校验 CRC16 实现与固件一致（用固定测试向量交叉验证）；
    2. 校验组帧 / 拆帧往返一致、错误帧被丢弃；
    3. 用模拟小车跑一遍「下发目标点 -> 遥测 -> 到点」的闭环，
       确保协议层与状态机逻辑自洽。

运行：
    python tools/protocol_selftest.py
"""

from __future__ import annotations

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from app import protocol as proto          # noqa: E402
from app.simulator import SimCar          # noqa: E402


def check(cond: bool, msg: str) -> None:
    if not cond:
        raise AssertionError(msg)


def test_crc() -> None:
    # CRC-16/CCITT-FALSE 的经典校验值："123456789" -> 0x29B1
    check(proto.crc16(b"123456789") == 0x29B1,
          "CRC16 测试向量不符：%04X" % proto.crc16(b"123456789"))
    check(proto.crc16(b"") == 0xFFFF, "空数据 CRC 应为 0xFFFF")


def test_roundtrip() -> None:
    tele = proto.Telemetry(x_mm=1500, y_mm=-320, yaw_cdeg=-4550,
                           v_mmps=210, w_cdps=1250, mode=proto.MODE_GOTO,
                           flags=proto.FLAG_IMU_OK | proto.FLAG_ENC_OK)
    frame = proto.build_frame(proto.TYPE_TELEMETRY, 7, tele.pack())
    check(frame[:2] == bytes([proto.SOF0, proto.SOF1]), "帧头错误")
    check(frame[2] == 14, "LEN 应为 12+2=14，实际 %d" % frame[2])

    parser = proto.FrameParser()
    frames = list(parser.feed(frame))
    check(len(frames) == 1, "应解出 1 帧，实际 %d" % len(frames))
    got = proto.Telemetry.unpack(frames[0].payload)
    check(got == tele, "遥测往返不一致：%s != %s" % (got, tele))
    check(parser.error_count == 0, "不应有 CRC 错误")


def test_noise_and_corruption() -> None:
    good = proto.build_frame(proto.TYPE_HEARTBEAT, 1)

    # 1) 帧内 CRC 被破坏（帧长/对齐没变）-> 必须丢弃并计错误
    bad = bytearray(good)
    bad[-1] ^= 0xFF
    parser = proto.FrameParser()
    frames = list(parser.feed(bytes(bad)))
    check(len(frames) == 0, "CRC 错误的帧不应被接受")
    check(parser.error_count == 1, "应记录 1 次 CRC 错误")

    # 2) 前导噪声 + 损坏帧 + 合法帧 -> 只有合法帧通过，解析器能自动重同步
    parser = proto.FrameParser()
    frames = list(parser.feed(b"\x00\x13\x37junk" + bytes(bad) + good))
    check(len(frames) == 1, "重同步后应只解出 1 个合法帧，实际 %d" % len(frames))
    check(frames[0].ftype == proto.TYPE_HEARTBEAT, "解出的帧类型不对")
    check(parser.error_count >= 1, "应记录 CRC/长度错误")


def test_target_and_sim() -> None:
    car = SimCar()
    parser = proto.FrameParser()
    tgt = proto.build_frame(proto.TYPE_TARGET, 3, proto.Target(1200, 900, 200).pack())
    acks = []
    for frame in parser.feed(tgt):
        acks.extend(car.apply(frame))
    check(len(acks) == 1, "应回 1 个 ACK")
    ack_frame = list(proto.FrameParser().feed(acks[0]))[0]
    ack = proto.Ack.unpack(ack_frame.payload)
    check(ack.ack_type == proto.TYPE_TARGET and ack.status == proto.ACK_OK,
          "ACK 内容不符：%s" % ack)

    # 跑 30 s 仿真时间，看它是否朝目标收敛并到点
    dt = 0.01
    for _ in range(3000):
        car.step(dt)
    dist = (car.x - 1200) ** 2 + (car.y - 900) ** 2
    check(dist < 60 ** 2, "仿真车未到达目标，剩余距离 %.1f mm" % (dist ** 0.5))
    check(car.target is None, "到点后 target 应清空")


def test_polar_roundtrip() -> None:
    from app.view.coords import polar_to_xy, xy_to_polar
    import math

    for radius, bearing in ((1000.0, 0.0), (1500.0, 90.0), (2300.0, -135.0)):
        x, y = polar_to_xy(radius, bearing)
        r2, b2 = xy_to_polar(x, y)
        check(abs(r2 - radius) < 1e-6 and abs(b2 - bearing) < 1e-6,
              "极坐标往返不一致：%s" % ((radius, bearing),))
    # 屏幕/世界往返
    from app.view.coords import WorldTransform

    t = WorldTransform(width=800, height=600, scale=0.2, y_up=True)
    px, py = t.world_to_screen(500.0, -300.0)
    x2, y2 = t.screen_to_world(px, py)
    check(abs(x2 - 500.0) < 1e-9 and abs(y2 + 300.0) < 1e-9,
          "世界/屏幕往返不一致")
    check(math.isfinite(px) and math.isfinite(py), "坐标异常")


def main() -> int:
    tests = [test_crc, test_roundtrip, test_noise_and_corruption,
             test_target_and_sim, test_polar_roundtrip]
    failed = 0
    for fn in tests:
        try:
            fn()
            print("[PASS] %s" % fn.__name__)
        except AssertionError as exc:
            failed += 1
            print("[FAIL] %s: %s" % (fn.__name__, exc))
    print("\n%d/%d passed" % (len(tests) - failed, len(tests)))
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
