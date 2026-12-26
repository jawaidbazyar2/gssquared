"""Validate screenshot replies without a running emulator."""
import base64
import unittest
from unittest.mock import patch

from gs2debug import Client, ProtocolError, VIDEO_PNG


PNG = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII="
)


class ScreenshotTests(unittest.TestCase):
    def test_handshake_required(self):
        with self.assertRaises(RuntimeError):
            Client().video_png()

    def test_image_reply(self):
        client = Client()
        client._handshaked = True
        with patch.object(client, "request", return_value=PNG) as request:
            self.assertEqual(client.video_png(), PNG)
            request.assert_called_once_with(VIDEO_PNG, timeout=5.0)

    def test_bad_frame(self):
        client = Client()
        client._handshaked = True
        for data in (b"", PNG[:-1], b"bad" + PNG[3:], PNG[:16] + bytes(4) + PNG[20:]):
            with self.subTest(length=len(data)), patch.object(client, "request", return_value=data):
                with self.assertRaises(ProtocolError):
                    client.video_png()
