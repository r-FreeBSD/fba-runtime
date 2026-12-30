"""Save consent/transaction tests; uses native getpeereid when run on FreeBSD."""
import importlib.util
import errno
import os
from pathlib import Path
import socket
import stat
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import Mock, patch

spec = importlib.util.spec_from_file_location("portal", Path(__file__).resolve().parent.parent / "tools/fba-portal.py")
portal = importlib.util.module_from_spec(spec)
spec.loader.exec_module(portal)


class SavePortalTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="fba-save-test-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.destination = self.root / "chosen.txt"
        if not sys.platform.startswith("freebsd"):
            credentials = patch.object(portal, "peer_uid", return_value=os.getuid())
            credentials.start()
            self.addCleanup(credentials.stop)

    def connect(self, ask=None, save=True):
        client, server = socket.socketpair()
        client.settimeout(3)
        errors = []
        if ask is None:
            ask = lambda: {"destination": portal.selected_destination(self.destination)}
        def run():
            with server:
                try:
                    portal.handle_request(server, save, ask)
                except BaseException as error:
                    errors.append(error)
        worker = threading.Thread(target=run)
        worker.start()
        def finish():
            client.close()
            worker.join(timeout=3)
            self.assertFalse(worker.is_alive(), "broker did not finish")
            self.assertEqual(errors, [])
        self.addCleanup(finish)
        return client, worker

    def line(self, client):
        return portal.read_line(client, 16, time.monotonic() + 3)

    def upload(self, payload, expected=b"SAVED\n"):
        client, worker = self.connect()
        client.sendall(b"SAVE\n")
        ready, rights, flags, _ = client.recvmsg(16, socket.CMSG_SPACE(4))
        self.assertEqual(ready, b"READY\n")
        self.assertEqual(rights, [])
        self.assertEqual(flags, 0)
        self.assertFalse(self.destination.exists())
        client.sendall(str(len(payload)).encode() + b"\n" + payload + b"COMMIT\n")
        self.assertEqual(self.line(client), expected)
        worker.join(timeout=3)
        return client

    def test_completed_save_is_private_exact_and_grants_no_descriptor(self):
        payload = b"synthetic Imagine export\x00\xff\n"
        client = self.upload(payload)
        self.assertEqual(self.destination.read_bytes(), payload)
        self.assertEqual(self.destination.stat().st_mode & 0o777, 0o600)
        self.assertEqual(list(self.root.iterdir()), [self.destination])
        self.assertEqual(client.recv(1), b"")

    def test_empty_and_fragmented_uploads(self):
        self.upload(b"")
        self.destination.unlink()
        client, worker = self.connect()
        for byte in b"SAVE\n":
            client.sendall(bytes([byte]))
        self.assertEqual(self.line(client), b"READY\n")
        for byte in b"4\ndataCOMMIT\n":
            client.sendall(bytes([byte]))
        self.assertEqual(self.line(client), b"SAVED\n")
        worker.join(timeout=3)
        self.assertEqual(self.destination.read_bytes(), b"data")

    def test_chooser_cancel_sends_no_data_and_creates_nothing(self):
        client, worker = self.connect(ask=lambda: {"status": b"CANCEL"})
        client.sendall(b"SAVE\n")
        data, rights, _, _ = client.recvmsg(16, socket.CMSG_SPACE(4))
        self.assertEqual(data, b"CANCEL\n")
        self.assertEqual(rights, [])
        worker.join(timeout=3)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_client_can_cancel_before_or_after_upload(self):
        for body in (b"CANCEL\n", b"4\ndataCANCEL\n"):
            client, worker = self.connect()
            client.sendall(b"SAVE\n")
            self.assertEqual(self.line(client), b"READY\n")
            client.sendall(body)
            self.assertEqual(self.line(client), b"CANCEL\n")
            worker.join(timeout=3)
            self.assertEqual(list(self.root.iterdir()), [])

    def test_disconnected_or_uncommitted_upload_cleans_temporary_files(self):
        for body in (b"4\nda", b"4\ndata", b"4\ndataINVALID\n"):
            client, worker = self.connect()
            client.sendall(b"SAVE\n")
            self.assertEqual(self.line(client), b"READY\n")
            client.sendall(body)
            client.shutdown(socket.SHUT_WR)
            self.assertEqual(self.line(client), b"ERROR\n")
            worker.join(timeout=3)
            self.assertEqual(list(self.root.iterdir()), [])

    def test_malformed_and_oversized_lengths_do_not_create_files(self):
        for length in (b"-1\n", b"01\n", b"x\n", b"67108865\n", b"999999999999", b"/host/path\n"):
            client, worker = self.connect()
            client.sendall(b"SAVE\n")
            self.assertEqual(self.line(client), b"READY\n")
            client.sendall(length)
            self.assertEqual(self.line(client), b"ERROR\n")
            worker.join(timeout=3)
            self.assertEqual(list(self.root.iterdir()), [])

    def test_upload_deadline_cleans_incomplete_file(self):
        with patch.object(portal, "SAVE_SECONDS", 0.05):
            client, worker = self.connect()
            client.sendall(b"SAVE\n")
            self.assertEqual(self.line(client), b"READY\n")
            client.sendall(b"8\npartial")
            self.assertEqual(self.line(client), b"ERROR\n")
            worker.join(timeout=3)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_existing_files_links_directories_and_special_files_are_refused(self):
        kept = self.root / "kept"
        kept.write_bytes(b"existing contents")
        link = self.root / "link"
        link.symlink_to(kept)
        dangling = self.root / "dangling"
        dangling.symlink_to(self.root / "missing")
        fifo = self.root / "fifo"
        os.mkfifo(fifo)
        for path in (kept, link, dangling, fifo, self.root):
            with self.subTest(path=path), self.assertRaises((OSError, ValueError)):
                portal.selected_destination(path)
        self.assertEqual(kept.read_bytes(), b"existing contents")

    def test_untrusted_parent_paths_and_shared_folders_are_refused(self):
        alias = self.root / "alias"
        alias.symlink_to(self.root, target_is_directory=True)
        for path in (None, "relative.txt", self.root / ".." / "new.txt", alias / "new.txt"):
            with self.subTest(path=path), self.assertRaises((OSError, ValueError)):
                portal.selected_destination(path)
        self.root.chmod(0o777)
        with self.assertRaises(ValueError):
            portal.selected_destination(self.destination)
        self.root.chmod(0o700)

    def test_native_acl_checks_fail_closed_without_rewriting_permissions(self):
        library = Mock()
        library.acl_get_fd_np.return_value = 123
        def trivial(_acl, output):
            output._obj.value = 1
            return 0
        with patch.object(portal.sys, "platform", "freebsd15"), patch.object(portal.ctypes, "CDLL", return_value=library):
            library.acl_is_trivial_np.side_effect = trivial
            portal.require_mode_acl(7)
            self.assertEqual(library.acl_free.call_count, 2)
            library.acl_is_trivial_np.side_effect = lambda _acl, _output: 0
            with self.assertRaises(ValueError):
                portal.require_mode_acl(7)
            library.acl_get_fd_np.return_value = None
            with patch.object(portal.ctypes, "get_errno", return_value=errno.EOPNOTSUPP):
                portal.require_mode_acl(7)
            with patch.object(portal.ctypes, "get_errno", return_value=errno.EACCES), self.assertRaises(OSError):
                portal.require_mode_acl(7)
        # A nontrivial inherited file ACL is rejected before receiving any content.
        original = portal.require_mode_acl
        def inherited(fd):
            if stat.S_ISREG(os.fstat(fd).st_mode):
                raise ValueError("synthetic inherited ACL")
            return original(fd)
        with patch.object(portal, "require_mode_acl", side_effect=inherited):
            self.upload(b"synthetic export", expected=b"ERROR\n")
        self.assertEqual(list(self.root.iterdir()), [])

    def test_destination_created_after_consent_is_never_replaced(self):
        client, worker = self.connect()
        client.sendall(b"SAVE\n")
        self.assertEqual(self.line(client), b"READY\n")
        self.destination.write_bytes(b"other writer")
        client.sendall(b"3\nnewCOMMIT\n")
        self.assertEqual(self.line(client), b"ERROR\n")
        worker.join(timeout=3)
        self.assertEqual(self.destination.read_bytes(), b"other writer")
        self.assertEqual(list(self.root.iterdir()), [self.destination])

    def test_commit_uses_the_approved_directory_inode(self):
        folder = self.root / "folder"
        folder.mkdir(mode=0o700)
        self.destination = folder / "chosen.txt"
        client, worker = self.connect()
        client.sendall(b"SAVE\n")
        self.assertEqual(self.line(client), b"READY\n")
        moved = self.root / "moved"
        folder.rename(moved)
        folder.mkdir()
        client.sendall(b"4\ndataCOMMIT\n")
        self.assertEqual(self.line(client), b"SAVED\n")
        worker.join(timeout=3)
        self.assertFalse(self.destination.exists())
        self.assertEqual((moved / "chosen.txt").read_bytes(), b"data")

    def test_write_and_publish_failures_do_not_leave_partial_exports(self):
        for function in ("write", "fsync", "link"):
            with self.subTest(function=function), patch.object(portal.os, function, side_effect=OSError("synthetic failure")):
                self.upload(b"synthetic export", expected=b"ERROR\n")
            self.assertEqual(list(self.root.iterdir()), [])

    def test_temporary_name_collision_does_not_remove_existing_entry(self):
        kept = self.root / ".fba-save-collision"
        kept.write_bytes(b"keep")
        with patch.object(portal.secrets, "token_hex", return_value="collision"):
            self.upload(b"new", expected=b"ERROR\n")
        self.assertEqual(kept.read_bytes(), b"keep")
        self.assertEqual(list(self.root.iterdir()), [kept])

    def test_post_publish_failure_keeps_a_complete_file_for_recovery(self):
        original_send, original_sync = portal.send_result, portal.os.fsync
        def lose_ack(connection, status, fd=None):
            if status == b"SAVED":
                raise OSError("synthetic lost acknowledgement")
            return original_send(connection, status, fd)
        def fail_directory_flush(fd):
            if stat.S_ISDIR(os.fstat(fd).st_mode):
                raise OSError("synthetic directory flush failure")
            return original_sync(fd)
        for owner, name, replacement in ((portal, "send_result", lose_ack),
                                          (portal.os, "fsync", fail_directory_flush)):
            with self.subTest(failure=name), patch.object(owner, name, side_effect=replacement):
                self.upload(b"complete export", expected=b"ERROR\n")
            self.assertEqual(self.destination.read_bytes(), b"complete export")
            self.assertEqual(list(self.root.iterdir()), [self.destination])
            self.destination.unlink()

    def test_permission_modes_and_peer_denial_do_not_open_a_chooser(self):
        for save, request in ((False, b"SAVE\n"), (True, b"OPEN\n"), (True, b"SAVE /host/path\n")):
            ask = Mock()
            client, worker = self.connect(ask=ask, save=save)
            client.sendall(request)
            self.assertEqual(self.line(client), b"ERROR\n")
            worker.join(timeout=3)
            ask.assert_not_called()
        with patch.object(portal, "peer_uid", return_value=os.getuid() + 1):
            ask = Mock()
            client, worker = self.connect(ask=ask)
            worker.join(timeout=3)
            self.assertEqual(client.recv(1), b"")
            ask.assert_not_called()


if __name__ == "__main__":
    unittest.main(verbosity=2)
