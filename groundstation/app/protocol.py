"""通信协议实现（与固件 App/Src/protocol.c 必须逐字节一致）.

帧格式（docs/通信协议.md §2）：

    +------+------+-----+------+-----+-----------+-------+
    | 0xAA | 0x55 | LEN | TYPE | SEQ |  PAYLOAD  | CRC16 |
    +------+------+-----+------+-----+-----------+-------+
      1B     1B    1B    1B     1B    LEN-2 B      2B

* LEN      = TYPE + SEQ + PAYLOAD 的长度（不含 SOF/LEN/CRC）
* CRC16    = CRC-16/CCITT-FALSE（poly 0x1021, init 0xFFFF），覆盖 LEN..PAYLOAD
* PAYLOAD  大端（Big-Endian），CRC 小端（低字节在前）

本文件只做纯整数运算，不引入 Qt / pyserial，便于单元自测。
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from typing import Dict, Iterator, Optional

SOF0 = 0xAA
SOF1 = 0x55
MAX_PAYLOAD = 62

# 帧类型
TYPE_TELEMETRY = 0x01
TYPE_TARGET = 0x02
TYPE_PARAM = 0x03
TYPE_ACK = 0x04
TYPE_HEARTBEAT = 0x05
TYPE_STOP = 0x06

TYPE_NAMES: Dict[int, str] = {
    TYPE_TELEMETRY: "TELEMETRY",
    TYPE_TARGET: "TARGET",
    TYPE_PARAM: "PARAM",
    TYPE_ACK: "ACK",
    TYPE_HEARTBEAT: "HEARTBEAT",
    TYPE_STOP: "STOP",
}

# ACK 状态码
ACK_OK = 0x00
ACK_CRC_ERR = 0x01
ACK_BAD_PARAM = 0x02
ACK_BAD_STATE = 0x03
ACK_OUT_OF_RANGE = 0x04

ACK_NAMES = {ACK_OK: "OK", ACK_CRC_ERR: "CRC_ERR",
             ACK_BAD_PARAM: "BAD_PARAM", ACK_BAD_STATE: "BAD_STATE",
             ACK_OUT_OF_RANGE: "OUT_OF_RANGE"}

# 运行模式
MODE_IDLE = 0
MODE_MANUAL = 1
MODE_GOTO = 2
MODE_EMERGENCY = 3
MODE_NAMES = {MODE_IDLE: "IDLE", MODE_MANUAL: "MANUAL",
              MODE_GOTO: "GOTO", MODE_EMERGENCY: "EMERGENCY"}

# 遥测 flags 位
FLAG_GOTO_ACTIVE = 1 << 0
FLAG_ARRIVED = 1 << 1
FLAG_LINK_LOST = 1 << 2
FLAG_IMU_OK = 1 << 3
FLAG_ENC_OK = 1 << 4
FLAG_EMERGENCY = 1 << 5


def crc16(data: bytes) -> int:
    """CRC-16/CCITT-FALSE：poly 0x1021，init 0xFFFF，不反转，不异或输出."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def build_frame(ftype: int, seq: int, payload: bytes = b"") -> bytes:
    """组帧：返回完整帧（含 SOF 与 CRC）."""
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload too long: %d" % len(payload))
    body = bytes([len(payload) + 2, ftype & 0xFF, seq & 0xFF]) + payload
    crc = crc16(body)
    return bytes([SOF0, SOF1]) + body + bytes([crc & 0xFF, crc >> 8])


@dataclass
class Frame:
    """解析出的一帧."""

    ftype: int
    seq: int
    payload: bytes

    @property
    def type_name(self) -> str:
        return TYPE_NAMES.get(self.ftype, "0x%02X" % self.ftype)

    def __len__(self) -> int:
        return len(self.payload)


@dataclass
class Telemetry:
    """0x01 遥测（12 B）."""

    x_mm: int
    y_mm: int
    yaw_cdeg: int
    v_mmps: int
    w_cdps: int
    mode: int
    flags: int

    _STRUCT = struct.Struct(">hhhhhBB")

    @classmethod
    def unpack(cls, payload: bytes) -> "Telemetry":
        if len(payload) != 12:
            raise ValueError("telemetry payload must be 12 bytes")
        return cls(*cls._STRUCT.unpack(payload))

    def pack(self) -> bytes:
        return self._STRUCT.pack(self.x_mm, self.y_mm, self.yaw_cdeg,
                                 self.v_mmps, self.w_cdps, self.mode, self.flags)

    @property
    def yaw_deg(self) -> float:
        return self.yaw_cdeg / 100.0

    @property
    def v_mmps_f(self) -> float:
        return float(self.v_mmps)

    @property
    def mode_name(self) -> str:
        return MODE_NAMES.get(self.mode, "?%d" % self.mode)

    def flag(self, bit: int) -> bool:
        return bool(self.flags & bit)


@dataclass
class Target:
    """0x02 目标点（6 B）."""

    x_mm: int
    y_mm: int
    v_max_mmps: int = 0

    _STRUCT = struct.Struct(">hhH")

    def pack(self) -> bytes:
        return self._STRUCT.pack(self.x_mm, self.y_mm, self.v_max_mmps)

    @classmethod
    def unpack(cls, payload: bytes) -> "Target":
        if len(payload) != 6:
            raise ValueError("target payload must be 6 bytes")
        return cls(*cls._STRUCT.unpack(payload))


@dataclass
class Ack:
    """0x04 指令确认（3 B）."""

    ack_type: int
    ack_seq: int
    status: int

    @classmethod
    def unpack(cls, payload: bytes) -> "Ack":
        if len(payload) != 3:
            raise ValueError("ack payload must be 3 bytes")
        return cls(payload[0], payload[1], payload[2])

    @property
    def status_name(self) -> str:
        return ACK_NAMES.get(self.status, "?%d" % self.status)


class FrameParser:
    """逐字节接收状态机（与固件 parser 行为一致）.

    用法：
        parser = FrameParser()
        for frame in parser.feed(chunk):
            ...
    """

    WAIT_AA, WAIT_55, LEN, TYPE, SEQ, PAYLOAD, CRC_L, CRC_H = range(8)

    def __init__(self) -> None:
        self._state = self.WAIT_AA
        self._len = 0
        self._type = 0
        self._seq = 0
        self._payload = bytearray()
        self._crc_lo = 0
        self.frame_count = 0
        self.error_count = 0

    def reset(self) -> None:
        self._state = self.WAIT_AA
        self._len = 0
        self._payload.clear()

    def feed(self, data: bytes) -> Iterator[Frame]:
        for byte in data:
            frame = self._feed_byte(byte)
            if frame is not None:
                yield frame

    def _feed_byte(self, byte: int) -> Optional[Frame]:
        if self._state == self.WAIT_AA:
            if byte == SOF0:
                self._state = self.WAIT_55
            return None

        if self._state == self.WAIT_55:
            self._state = self.LEN if byte == SOF1 else self.WAIT_AA
            return None

        if self._state == self.LEN:
            if byte < 2 or byte > MAX_PAYLOAD + 2:
                self.error_count += 1
                self._state = self.WAIT_AA
            else:
                self._len = byte
                self._state = self.TYPE
            return None

        if self._state == self.TYPE:
            self._type = byte
            self._state = self.SEQ
            return None

        if self._state == self.SEQ:
            self._seq = byte
            self._payload.clear()
            self._state = self.PAYLOAD if self._len > 2 else self.CRC_L
            return None

        if self._state == self.PAYLOAD:
            self._payload.append(byte)
            if len(self._payload) >= self._len - 2:
                self._state = self.CRC_L
            return None

        if self._state == self.CRC_L:
            self._crc_lo = byte
            self._state = self.CRC_H
            return None

        # CRC_H
        body = bytes([self._len, self._type, self._seq]) + bytes(self._payload)
        crc_calc = crc16(body)
        crc_recv = self._crc_lo | (byte << 8)
        self._state = self.WAIT_AA
        if crc_calc != crc_recv:
            self.error_count += 1
            return None
        self.frame_count += 1
        return Frame(self._type, self._seq, bytes(self._payload))


def decode(frame: Frame):
    """把通用 Frame 解成具体载荷对象（未知类型返回 None）."""
    if frame.ftype == TYPE_TELEMETRY:
        return Telemetry.unpack(frame.payload)
    if frame.ftype == TYPE_ACK:
        return Ack.unpack(frame.payload)
    if frame.ftype == TYPE_TARGET:
        return Target.unpack(frame.payload)
    return None
