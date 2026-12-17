"""传输层抽象：界面只认 Transport 接口，不关心是串口 / TCP / 模拟器.

    Transport
      ├── SerialTransport     pyserial，有线兜底（USB-TTL 直连 ESP8266 或 HC-05）
      ├── TcpClientTransport  地面站作为 Client 连小车（ESP8266 作 Server）
      ├── TcpServerTransport  地面站作为 Server 等小车连上来（默认，见协议 §1）
      └── SimulatorTransport  无硬件的虚拟小车（UI 演示 / 回归测试）

约定：
    read() 必须**非阻塞或短超时**，返回 b"" 表示这一轮没有数据；
    write() 只做发送，不等待应答。
"""

from __future__ import annotations

import socket
import threading
import time
from typing import List, Optional

from . import protocol as proto
from .config import LinkConfig
from .simulator import SimCar


class Transport:
    """传输基类."""

    name = "base"

    def open(self) -> None:  # pragma: no cover - 子类实现
        raise NotImplementedError

    def close(self) -> None:
        pass

    def read(self, timeout_s: float = 0.02) -> bytes:
        return b""

    def write(self, data: bytes) -> None:
        pass

    @property
    def is_open(self) -> bool:
        return False


class _NullTransport(Transport):
    name = "none"


# --------------------------------------------------------------------------
# 串口（有线兜底）
# --------------------------------------------------------------------------
class SerialTransport(Transport):
    name = "serial"

    def __init__(self, cfg: LinkConfig) -> None:
        self.cfg = cfg
        self._ser = None

    def open(self) -> None:
        import serial  # pyserial，延迟导入：没装也不影响其它通路

        self._ser = serial.Serial(self.cfg.serial_port, self.cfg.baudrate,
                                  timeout=0.02, write_timeout=1.0)

    def close(self) -> None:
        if self._ser is not None:
            try:
                self._ser.close()
            finally:
                self._ser = None

    def read(self, timeout_s: float = 0.02) -> bytes:
        if self._ser is None:
            return b""
        try:
            waiting = self._ser.in_waiting
            return self._ser.read(waiting if waiting else 1)
        except Exception:
            return b""

    def write(self, data: bytes) -> None:
        if self._ser is not None:
            self._ser.write(data)

    @property
    def is_open(self) -> bool:
        return self._ser is not None and self._ser.is_open


# --------------------------------------------------------------------------
# TCP
# --------------------------------------------------------------------------
class TcpClientTransport(Transport):
    """地面站主动连小车（小车 ESP8266 开 TCP Server）."""

    name = "tcp_client"

    def __init__(self, cfg: LinkConfig) -> None:
        self.cfg = cfg
        self._sock: Optional[socket.socket] = None

    def open(self) -> None:
        sock = socket.create_connection((self.cfg.host, self.cfg.port), timeout=3.0)
        sock.settimeout(0.02)
        self._sock = sock

    def close(self) -> None:
        if self._sock is not None:
            try:
                self._sock.close()
            finally:
                self._sock = None

    def read(self, timeout_s: float = 0.02) -> bytes:
        if self._sock is None:
            return b""
        try:
            return self._sock.recv(4096)
        except socket.timeout:
            return b""
        except OSError:
            self.close()
            return b""

    def write(self, data: bytes) -> None:
        if self._sock is not None:
            try:
                self._sock.sendall(data)
            except OSError:
                self.close()

    @property
    def is_open(self) -> bool:
        return self._sock is not None


class TcpServerTransport(Transport):
    """地面站监听，等小车（ESP8266 Client）连上来 —— 协议默认方式."""

    name = "tcp_server"

    def __init__(self, cfg: LinkConfig) -> None:
        self.cfg = cfg
        self._srv: Optional[socket.socket] = None
        self._conn: Optional[socket.socket] = None
        self._lock = threading.Lock()

    def open(self) -> None:
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind((self.cfg.host, self.cfg.port))
        srv.listen(1)
        srv.settimeout(0.05)
        self._srv = srv

    def close(self) -> None:
        with self._lock:
            for s in (self._conn, self._srv):
                if s is not None:
                    try:
                        s.close()
                    except OSError:
                        pass
            self._conn = None
            self._srv = None

    def read(self, timeout_s: float = 0.02) -> bytes:
        if self._srv is None:
            return b""
        with self._lock:
            if self._conn is None:
                try:
                    conn, _addr = self._srv.accept()
                    conn.settimeout(0.02)
                    self._conn = conn
                except socket.timeout:
                    return b""
                except OSError:
                    return b""
            conn = self._conn
        try:
            return conn.recv(4096)
        except socket.timeout:
            return b""
        except OSError:
            with self._lock:
                self._conn = None
            return b""

    def write(self, data: bytes) -> None:
        with self._lock:
            conn = self._conn
        if conn is not None:
            try:
                conn.sendall(data)
            except socket.timeout:
                # 瞬时拥塞（socket 超时 20 ms）：保留连接，下一帧再发
                pass
            except OSError:
                with self._lock:
                    self._conn = None

    @property
    def is_open(self) -> bool:
        return self._srv is not None

    @property
    def client_connected(self) -> bool:
        return self._conn is not None


# --------------------------------------------------------------------------
# 模拟器
# --------------------------------------------------------------------------
class SimulatorTransport(Transport):
    """把虚拟小车包装成 Transport：20 Hz 自发遥测，收 TARGET 后动起来."""

    name = "sim"

    def __init__(self, cfg: LinkConfig) -> None:
        self.cfg = cfg
        self.car = SimCar()
        self._outq: List[bytes] = []
        self._open = False
        self._last = 0.0
        self._last_tx = 0.0
        self._period = 0.05          # 20 Hz

    def open(self) -> None:
        self._open = True
        self._last = time.monotonic()

    def close(self) -> None:
        self._open = False

    @property
    def is_open(self) -> bool:
        return self._open

    def read(self, timeout_s: float = 0.02) -> bytes:
        if not self._open:
            return b""
        now = time.monotonic()
        dt = now - self._last
        if dt > 0.0:
            self.car.step(dt)
            self._last = now
        if now - self._last_tx >= self._period:
            self._last_tx = now
            return self.car.telemetry_frame()
        return b""

    def write(self, data: bytes) -> None:
        parser = proto.FrameParser()
        for frame in parser.feed(data):
            self._outq.extend(self.car.apply(frame))

    def drain(self) -> List[bytes]:
        """取出模拟车要回给上位机的帧（ACK 等），由 worker 周期性取走."""
        out, self._outq = self._outq, []
        return out


# --------------------------------------------------------------------------
def create_transport(cfg: LinkConfig) -> Transport:
    """按配置创建传输对象."""
    kind = (cfg.kind or "sim").lower()
    if kind == "sim":
        return SimulatorTransport(cfg)
    if kind == "serial":
        return SerialTransport(cfg)
    if kind == "tcp_client":
        return TcpClientTransport(cfg)
    if kind == "tcp_server":
        return TcpServerTransport(cfg)
    raise ValueError("未知链路类型: %s" % kind)
