"""电脑主动连接 P4 的 WebSocket；每个二进制消息携带一帧 LYR1。"""
from urllib.parse import urlsplit, urlunsplit
import re

import websocket

MAX_FRAME = 256 * 1024 + 12


def normalize_url(value):
    value = value.strip()
    if not value:
        raise ValueError("请输入屏幕的 IP 地址或 ws://地址/ws")
    if re.fullmatch(r"COM\d+", value, re.IGNORECASE):
        raise ValueError("歌词同步已改为 WebSocket，请输入开发板 IP，而不是串口号")
    if "://" not in value:
        value = "ws://" + value
    parsed = urlsplit(value)
    if (parsed.scheme not in ("ws", "wss") or not parsed.hostname or
            parsed.username is not None or parsed.password is not None or
            parsed.query or parsed.fragment or parsed.path not in ("", "/", "/ws")):
        raise ValueError("屏幕地址应为 ws://开发板IP/ws")
    if parsed.port is not None and not 0 < parsed.port <= 65535:
        raise ValueError("端口号无效")
    return urlunsplit((parsed.scheme, parsed.netloc, "/ws", "", ""))


class WebSocketPort:
    def __init__(self, url):
        self.url = normalize_url(url)
        self.socket = None
        self.buffer = bytearray()

    def open(self):
        self.close()
        try:
            self.socket = websocket.create_connection(self.url, timeout=2, http_no_proxy=["*"])
            self.socket.settimeout(0.15)
        except (websocket.WebSocketException, OSError) as error:
            self.close()
            raise OSError(f"WebSocket 连接失败：{error}") from error

    def close(self):
        if self.socket is not None:
            try:
                self.socket.close(timeout=0.2)
            except (websocket.WebSocketException, OSError):
                pass
            finally:
                # 远端先发 CLOSE 时，库的 close() 可能直接返回，仍须释放 TCP socket。
                self.socket.shutdown()
            self.socket = None
        self.buffer.clear()

    def send_frame(self, frame):
        if self.socket is None:
            raise OSError("WebSocket 尚未连接")
        if not 0 < len(frame) <= MAX_FRAME:
            raise ValueError("WebSocket 消息超过协议限制")
        try:
            self.socket.settimeout(3)
            self.socket.send_binary(frame)
            self.socket.settimeout(0.15)
        except (websocket.WebSocketException, OSError) as error:
            raise OSError(f"WebSocket 发送失败：{error}") from error

    def read(self, size):
        if self.socket is None:
            raise OSError("WebSocket 尚未连接")
        if not self.buffer:
            try:
                message = self.socket.recv()
            except websocket.WebSocketTimeoutException:
                return b""
            except (websocket.WebSocketException, OSError) as error:
                raise OSError(f"WebSocket 接收失败：{error}") from error
            if not isinstance(message, bytes) or not message:
                raise OSError("屏幕未返回二进制协议数据或连接已关闭")
            if len(message) > MAX_FRAME:
                raise ValueError("屏幕响应超过协议限制")
            self.buffer.extend(message)
        result = bytes(self.buffer[:size])
        del self.buffer[:size]
        return result

    def __enter__(self):
        self.open()
        return self

    def __exit__(self, *_):
        self.close()
