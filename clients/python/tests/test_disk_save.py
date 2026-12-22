"""Wire compatibility of optional save-on-eject and in-place floppy saves."""
import struct
import unittest
from unittest.mock import patch

from gs2debug import Client, DISK_SAVE, MEDIA_SAVE_FAILED, ProtocolError, UNMOUNT


class DiskSaveTests(unittest.TestCase):
    def setUp(self):
        self.client = Client()
        self.client._handshaked = True

    def test_legacy_unmount(self):
        with patch.object(self.client, "request", return_value=bytes(4)) as request:
            self.assertEqual(self.client.unmount(6, 1), 0)
            request.assert_called_once_with(UNMOUNT, struct.pack("<II", 6, 1))

    def test_failed_save_never_falls_back_to_discard(self):
        with patch.object(self.client, "request", return_value=struct.pack("<I", MEDIA_SAVE_FAILED)) as request:
            self.assertEqual(self.client.unmount(5, 0, save=True), MEDIA_SAVE_FAILED)
            request.assert_called_once_with(UNMOUNT, struct.pack("<III", 5, 0, 1))

    def test_in_place_save(self):
        with patch.object(self.client, "request", return_value=b"") as request:
            with self.assertRaises(ProtocolError):
                self.client.disk_save(6, 0)
            request.assert_called_once_with(DISK_SAVE, struct.pack("<II", 6, 0))

    def test_validate_before_sending(self):
        with patch.object(self.client, "request") as request:
            with self.assertRaises(TypeError):
                self.client.unmount(6, 0, save="false")
            with self.assertRaises(ValueError):
                self.client.unmount(65542, 0, save=True)
            with self.assertRaises(ValueError):
                self.client.disk_save(6, 6)
            request.assert_not_called()
