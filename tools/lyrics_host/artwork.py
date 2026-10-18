"""读取播放器提供的封面，并以内容指纹提供本地访问。"""
import array
import hashlib

MAX_IMAGE_BYTES = 4 * 1024 * 1024


class ArtworkStore:
    def __init__(self):
        self.key = None
        self.data = b""
        self.identity = ""
        self.mime = ""

    def select(self, key):
        if key != self.key:
            self.key = key
            self.data, self.identity, self.mime = b"", "", ""

    def update(self, key, data):
        if key != self.key or key is None:
            return False
        mime = "image/jpeg" if data.startswith(b"\xff\xd8\xff") else "image/png" if data.startswith(b"\x89PNG\r\n\x1a\n") else ""
        if not mime or len(data) > MAX_IMAGE_BYTES:
            self.data, self.identity, self.mime = b"", "", ""
            return False
        self.data = bytes(data)
        self.identity = hashlib.sha256(data).hexdigest()
        self.mime = mime
        return True

    def metadata(self):
        return {"available": bool(self.identity), "id": self.identity,
                "url": "/api/cover?id=" + self.identity if self.identity else "",
                "content_type": self.mime, "bytes": len(self.data)}

    def get(self, identity):
        if self.identity and identity == self.identity:
            return self.data, self.mime
        return None


async def read_thumbnail(reference):
    if reference is None:
        return b""
    from winrt.windows.storage.streams import DataReader
    stream = await reference.open_read_async()
    reader = None
    try:
        if not 0 < stream.size <= MAX_IMAGE_BYTES:
            return b""
        reader = DataReader(stream.get_input_stream_at(0))
        remaining = stream.size
        chunks = []
        while remaining:
            count = await reader.load_async(min(remaining, 65536))
            if not count:
                return b""
            buffer = array.array("B", [0]) * count
            reader.read_bytes(buffer)
            chunks.append(buffer.tobytes())
            remaining -= count
        return b"".join(chunks)
    finally:
        if reader is not None:
            reader.close()
        stream.close()
