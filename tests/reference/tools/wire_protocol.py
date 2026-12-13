"""LYR1：小端长度、CRC32 与 UTF-8 JSON，封装在 WebSocket 二进制消息中。"""
import json
import struct
import zlib

MAX_PAYLOAD = 256 * 1024


def encode(message):
    payload = json.dumps(message, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode("utf-8")
    if not 0 < len(payload) <= MAX_PAYLOAD:
        raise ValueError("消息超过 256 KiB，无法发送到开发板")
    return b"LYR1" + struct.pack("<II", len(payload), zlib.crc32(payload)) + payload


class Decoder:
    def __init__(self):
        self.buffer = bytearray()

    def feed(self, data):
        self.buffer.extend(data)
        messages = []
        while True:
            start = self.buffer.find(b"LYR1")
            if start < 0:
                self.buffer[:] = self.buffer[-3:]
                break
            del self.buffer[:start]
            if len(self.buffer) < 12:
                break
            length, checksum = struct.unpack_from("<II", self.buffer, 4)
            if not 0 < length <= MAX_PAYLOAD:
                del self.buffer[0]
                continue
            if len(self.buffer) < length + 12:
                break
            payload = bytes(self.buffer[12:length + 12])
            if zlib.crc32(payload) != checksum:
                del self.buffer[0]
                continue
            del self.buffer[:length + 12]
            try:
                messages.append(json.loads(payload))
            except (ValueError, UnicodeError):
                continue
        return messages
