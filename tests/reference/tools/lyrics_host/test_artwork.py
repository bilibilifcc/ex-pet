import json
import threading
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer
from artwork import ArtworkStore, MAX_IMAGE_BYTES
from server import Bridge, make_handler


class ArtworkTests(unittest.TestCase):
    def test_switch_clears_old_and_rejects_late_result(self):
        store = ArtworkStore()
        store.select("a")
        self.assertTrue(store.update("a", b"\xff\xd8\xffimage-a"))
        identity = store.identity
        self.assertEqual(store.get(identity)[1], "image/jpeg")
        store.select("b")
        self.assertFalse(store.metadata()["available"])
        self.assertIsNone(store.get(identity))
        self.assertFalse(store.update("a", b"\xff\xd8\xfflate-a"))

    def test_same_track_keeps_id_and_rejects_invalid_image(self):
        store = ArtworkStore()
        store.select("song")
        png = b"\x89PNG\r\n\x1a\nexample"
        self.assertTrue(store.update("song", png))
        identity = store.identity
        store.select("song")
        self.assertEqual(store.identity, identity)
        self.assertEqual(store.metadata()["content_type"], "image/png")
        self.assertFalse(store.update("song", b"not-an-image"))
        self.assertFalse(store.update("song", b"\xff\xd8\xff" + b"x" * MAX_IMAGE_BYTES))

    def test_api_binary_cover_and_expired_id(self):
        bridge = Bridge()
        bridge.update_track({"session_id": "player", "title": "测试", "artist": ""}, [])
        key = bridge.artwork.key
        image = b"\xff\xd8\xfftest-cover"
        bridge.artwork.update(key, image)
        metadata = bridge.snapshot()["artwork"]
        server = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(bridge))
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        base = f"http://127.0.0.1:{server.server_port}"
        try:
            with urllib.request.urlopen(base + metadata["url"]) as response:
                self.assertEqual(response.read(), image)
                self.assertEqual(response.headers["Content-Type"], "image/jpeg")
            bridge.update_track({"title": "下一首"}, [])
            with self.assertRaises(urllib.error.HTTPError) as error:
                urllib.request.urlopen(base + metadata["url"])
            self.assertEqual(error.exception.code, 404)
            with urllib.request.urlopen(base + "/api/state") as response:
                self.assertFalse(json.load(response)["artwork"]["available"])
        finally:
            server.shutdown(); server.server_close(); thread.join()


if __name__ == "__main__":
    unittest.main()
