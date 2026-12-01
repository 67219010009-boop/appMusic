import unittest
import socket
import struct
import json
import os
import tempfile
import threading
import time
from monoflac.core.discord_rpc import DiscordRPCClient

class MockDiscordServer:
    def __init__(self, socket_path: str):
        self.socket_path = socket_path
        self.server_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.server_sock.bind(socket_path)
        self.server_sock.listen(1)
        self.running = True
        self.conn = None
        self.received_frames = []
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        try:
            self.conn, _ = self.server_sock.accept()
            while self.running:
                header = self.conn.recv(8)
                if not header or len(header) < 8:
                    break
                opcode, length = struct.unpack("<II", header)
                payload_bytes = b""
                while len(payload_bytes) < length:
                    chunk = self.conn.recv(length - len(payload_bytes))
                    if not chunk:
                        break
                    payload_bytes += chunk
                payload = json.loads(payload_bytes.decode("utf-8"))
                self.received_frames.append((opcode, payload))
                # Send back reply frame
                reply_payload = json.dumps({"cmd": payload.get("cmd", "DISPATCH"), "data": {}}).encode("utf-8")
                reply_header = struct.pack("<II", 1, len(reply_payload))
                self.conn.sendall(reply_header + reply_payload)
        except Exception:
            pass
        finally:
            if self.conn:
                try:
                    self.conn.close()
                except Exception:
                    pass

    def wait_for_frames(self, count: int, timeout: float = 1.0) -> bool:
        start = time.time()
        while time.time() - start < timeout:
            if len(self.received_frames) >= count:
                return True
            time.sleep(0.01)
        return len(self.received_frames) >= count

    def stop(self):
        self.running = False
        if self.conn:
            try:
                self.conn.close()
            except Exception:
                pass
        try:
            self.server_sock.close()
        except Exception:
            pass
        if os.path.exists(self.socket_path):
            try:
                os.remove(self.socket_path)
            except Exception:
                pass

class TestDiscordRPC(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.sock_path = os.path.join(self.temp_dir.name, "discord-ipc-0")
        self.mock_server = MockDiscordServer(self.sock_path)
        self.client = DiscordRPCClient(client_id="123456789012345678")
        self.client.ipc_socket_paths = [self.sock_path]

    def tearDown(self):
        self.client.disconnect()
        self.mock_server.stop()
        self.temp_dir.cleanup()

    def test_handshake_and_connection(self):
        connected = self.client.connect()
        self.assertTrue(connected)
        self.assertTrue(self.client.is_connected)
        self.assertTrue(self.mock_server.wait_for_frames(1))

        # Check handshake frame sent (opcode 0)
        self.assertGreaterEqual(len(self.mock_server.received_frames), 1)
        op, payload = self.mock_server.received_frames[0]
        self.assertEqual(op, 0) # Opcode HANDSHAKE
        self.assertEqual(payload.get("client_id"), "123456789012345678")

    def test_update_presence_with_file_size_and_timestamps(self):
        self.client.connect()
        success = self.client.update_presence(
            title="Beyond the Clouds",
            artist="Yorushika",
            album="Plagiarism",
            duration=238.0,
            position=45.0,
            file_size_bytes=48500000,
            is_playing=True
        )
        self.assertTrue(success)
        self.assertTrue(self.mock_server.wait_for_frames(2))

        # Check SET_ACTIVITY frame
        found_activity = False
        for op, payload in self.mock_server.received_frames:
            if payload.get("cmd") == "SET_ACTIVITY":
                activity = payload.get("args", {}).get("activity", {})
                self.assertEqual(activity.get("details"), "Beyond the Clouds")
                self.assertIn("Yorushika", activity.get("state", ""))
                self.assertIn("46.3 MB", activity.get("state", ""))
                self.assertIn("timestamps", activity)
                self.assertIn("start", activity["timestamps"])
                self.assertIn("end", activity["timestamps"])
                found_activity = True
                break
        self.assertTrue(found_activity)

    def test_clear_presence(self):
        self.client.connect()
        self.client.clear_presence()
        self.assertTrue(self.mock_server.wait_for_frames(2))
        cleared = False
        for op, payload in self.mock_server.received_frames:
            if payload.get("cmd") == "SET_ACTIVITY":
                activity = payload.get("args", {}).get("activity")
                if activity is None:
                    cleared = True
                    break
        self.assertTrue(cleared)

    def test_graceful_fallback_when_discord_not_running(self):
        # Point to nonexistent socket path
        client_offline = DiscordRPCClient()
        client_offline.ipc_socket_paths = ["/tmp/nonexistent_discord_ipc_socket_9999"]
        connected = client_offline.connect()
        self.assertFalse(connected)
        self.assertFalse(client_offline.is_connected)

        # Should not raise exception
        success = client_offline.update_presence("Track", "Artist", "Album", 100, 10, 1000, True)
        self.assertFalse(success)

if __name__ == "__main__":
    unittest.main()
