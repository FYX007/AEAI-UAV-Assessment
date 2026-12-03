"""无硬件也能演示用的「虚拟小车」。

对上层完全等价于一台真车：按 20 Hz 产生 0x01 遥测帧，接受 0x02 目标点后
自己朝目标点运动（含原地转向、减速、到点停车），并回 0x04 ACK。

这样地面站的 UI、坐标变换、点击下发全流程都能在没有硬件时先跑通并验收界面，
后面接真车时只把 transport 从 sim 切成 tcp_client / serial 即可。
"""

from __future__ import annotations

import math
import time

from . import protocol as proto


class SimCar:
    """极简差速车运动学模型（教学用，够真实到能验证交互）."""

    def __init__(self, x_mm: float = 0.0, y_mm: float = 0.0, yaw_deg: float = 0.0) -> None:
        self.x = x_mm
        self.y = y_mm
        self.yaw = yaw_deg
        self.v = 0.0            # mm/s
        self.w = 0.0            # deg/s
        self.mode = proto.MODE_IDLE
        self.flags = proto.FLAG_IMU_OK | proto.FLAG_ENC_OK
        self.target = None      # (x, y, vmax)
        self._seq = 0
        self._last_tick = time.monotonic()
        self.max_speed = 300.0
        self.accel = 600.0      # mm/s^2
        self.turn_rate = 120.0  # deg/s

    # ---------- 运动学 ----------
    def step(self, dt: float) -> None:
        if self.mode == proto.MODE_GOTO and self.target is not None:
            tx, ty, vmax = self.target
            dx, dy = tx - self.x, ty - self.y
            dist = math.hypot(dx, dy)
            if dist < 50.0:
                self.target = None
                self.mode = proto.MODE_IDLE
                self.flags |= proto.FLAG_ARRIVED
                self.v = 0.0
                self.w = 0.0
            else:
                bear = math.degrees(math.atan2(dy, dx))
                err = _wrap180(bear - self.yaw)
                self.w = max(-self.turn_rate, min(self.turn_rate, 2.5 * err))
                vmax = vmax or self.max_speed
                want = 0.0 if abs(err) > 25.0 else min(vmax, 60.0 + dist * 0.6)
                if self.v < want:
                    self.v = min(want, self.v + self.accel * dt)
                else:
                    self.v = max(want, self.v - self.accel * dt)
        else:
            self.v = max(0.0, self.v - self.accel * dt)
            self.w *= 0.85

        self.yaw = _wrap180(self.yaw + self.w * dt)
        rad = math.radians(self.yaw)
        self.x += self.v * math.cos(rad) * dt
        self.y += self.v * math.sin(rad) * dt

    # ---------- 指令 ----------
    def apply(self, frame: proto.Frame) -> list:
        """处理上位机下发帧，返回需要回给上位机的载荷帧列表."""
        out = []
        if frame.ftype == proto.TYPE_TARGET:
            tgt = proto.Target.unpack(frame.payload)
            if abs(tgt.x_mm) > 20000 or abs(tgt.y_mm) > 20000:
                out.append(proto.build_frame(proto.TYPE_ACK, self._next_seq(),
                                             bytes([frame.ftype, frame.seq, proto.ACK_OUT_OF_RANGE])))
            else:
                self.target = (float(tgt.x_mm), float(tgt.y_mm), float(tgt.v_max_mmps))
                self.mode = proto.MODE_GOTO
                self.flags |= proto.FLAG_GOTO_ACTIVE
                self.flags &= ~proto.FLAG_ARRIVED
                out.append(proto.build_frame(proto.TYPE_ACK, self._next_seq(),
                                             bytes([frame.ftype, frame.seq, proto.ACK_OK])))
        elif frame.ftype == proto.TYPE_STOP:
            self.target = None
            self.mode = proto.MODE_IDLE
            self.v = 0.0
            out.append(proto.build_frame(proto.TYPE_ACK, self._next_seq(),
                                         bytes([frame.ftype, frame.seq, proto.ACK_OK])))
        elif frame.ftype == proto.TYPE_HEARTBEAT:
            pass
        return out

    def _next_seq(self) -> int:
        self._seq = (self._seq + 1) & 0xFF
        return self._seq

    def telemetry(self) -> proto.Telemetry:
        if self.target is None:
            self.flags &= ~proto.FLAG_GOTO_ACTIVE
        else:
            self.flags |= proto.FLAG_GOTO_ACTIVE
        if self.mode == proto.MODE_EMERGENCY:
            self.flags |= proto.FLAG_EMERGENCY
        else:
            self.flags &= ~proto.FLAG_EMERGENCY
        return proto.Telemetry(
            x_mm=int(round(self.x)),
            y_mm=int(round(self.y)),
            yaw_cdeg=int(round(self.yaw * 100)),
            v_mmps=int(round(self.v)),
            w_cdps=int(round(self.w * 100)),
            mode=self.mode,
            flags=self.flags,
        )

    def telemetry_frame(self) -> bytes:
        return proto.build_frame(proto.TYPE_TELEMETRY, self._next_seq(),
                                 self.telemetry().pack())


def _wrap180(deg: float) -> float:
    while deg > 180.0:
        deg -= 360.0
    while deg < -180.0:
        deg += 360.0
    return deg
