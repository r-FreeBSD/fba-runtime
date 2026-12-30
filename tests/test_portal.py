"""Descriptor-consent boundary tests without a graphical session."""
import array
import importlib.util
import os
from pathlib import Path
import socket
import tempfile
import sys
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("portal", Path(__file__).resolve().parent.parent / "tools/fba-portal.py")
portal = importlib.util.module_from_spec(spec)
spec.loader.exec_module(portal)


class FilePortalTests(unittest.TestCase):
    def test_only_regular_non_symlink_files_can_be_granted(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            file = root / "selected.txt"
            file.write_bytes(b"synthetic consent fixture")
            link = root / "link"
            link.symlink_to(file)
            for path in (link, root):
                with self.subTest(path=path), self.assertRaises((OSError, ValueError)):
                    portal.selected_file(path)
            alias = root / "alias"
            alias.symlink_to(root, target_is_directory=True)
            with self.assertRaises(ValueError):
                portal.selected_file(alias / "selected.txt")
            with self.assertRaises(ValueError):
                portal.selected_file("relative.txt")
            os.mkfifo(root / "pipe")
            with self.assertRaises(ValueError):
                portal.selected_file(root / "pipe")

    def test_selected_descriptor_is_read_only_and_no_path_is_transmitted(self):
        with tempfile.TemporaryDirectory() as temp:
            file = Path(temp) / "selected.txt"
            file.write_bytes(b"synthetic read-only document")
            fd = portal.selected_file(file)
            try:
                sender, receiver = socket.socketpair()
                with sender, receiver:
                    portal.send_result(sender, b"OK", fd)
                    data, messages, flags, _ = receiver.recvmsg(16, socket.CMSG_SPACE(4))
                    self.assertEqual(data, b"OK\n")
                    self.assertEqual(flags, 0)
                    descriptors = array.array("i")
                    descriptors.frombytes(messages[0][2])
                    self.assertEqual(len(descriptors), 1)
                    received = descriptors[0]
                    try:
                        self.assertEqual(os.read(received, 100), b"synthetic read-only document")
                        with self.assertRaises(OSError):
                            os.write(received, b"not allowed")
                    finally:
                        os.close(received)
            finally:
                os.close(fd)

    def test_file_replacement_during_open_cannot_change_the_grant(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            file = root / "selected.txt"
            file.write_bytes(b"selected inode")
            replacement = root / "replacement"
            replacement.write_bytes(b"different inode")
            original = portal.os.open
            def replace(path, flags, **kwargs):
                if path == "selected.txt":
                    replacement.replace(file)
                return original(path, flags, **kwargs)
            with patch.object(portal.os, "open", side_effect=replace), self.assertRaises(ValueError):
                portal.selected_file(file)

    def test_peer_credentials_are_checked_even_if_socket_permissions_change(self):
        sender, receiver = socket.socketpair()
        with sender, receiver:
            with patch.object(portal, "peer_uid", return_value=os.getuid()):
                portal.authorize_peer(receiver)
            with patch.object(portal, "peer_uid", return_value=os.getuid() + 1), self.assertRaises(PermissionError):
                portal.authorize_peer(receiver)

    @unittest.skipUnless(sys.platform.startswith("freebsd"), "native getpeereid check requires FreeBSD")
    def test_native_peer_credentials_match_the_connecting_uid(self):
        sender, receiver = socket.socketpair()
        with sender, receiver:
            self.assertEqual(portal.peer_uid(receiver), os.getuid())
            portal.authorize_peer(receiver)

    def test_cancel_returns_no_descriptor(self):
        sender, receiver = socket.socketpair()
        with sender, receiver:
            portal.send_result(sender, b"CANCEL")
            data, messages, _, _ = receiver.recvmsg(16, socket.CMSG_SPACE(4))
            self.assertEqual(data, b"CANCEL\n")
            self.assertEqual(messages, [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
