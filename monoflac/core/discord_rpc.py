import os
import socket
import struct
import json
import time
import uuid
from typing import Optional, List, Dict, Any

from monoflac.core.playlist_manager import format_file_size

DEFAULT_DISCORD_CLIENT_ID = "1305148817296068648"

class DiscordRPCClient:
    """
    Lightweight, zero-dependency Discord Rich Presence client for Linux.
    Communicates directly with the local Discord desktop client via Unix Domain Sockets
    (e.g., $XDG_RUNTIME_DIR/discord-ipc-0).
    """

    def __init__(self, client_id: str = DEFAULT_DISCORD_CLIENT_ID):
        self.client_id = client_id
        self._sock: Optional[socket.socket] = None
        self._connected: bool = False
        self._enabled: bool = True
        self.ipc_socket_paths: Optional[List[str]] = None
        self._last_activity: Optional[Dict[str, Any]] = None

    @property
    def is_connected(self) -> bool:
        return self._connected and self._sock is not None

    @property
    def is_enabled(self) -> bool:
        return self._enabled

    def set_enabled(self, enabled: bool) -> None:
        self._enabled = enabled
        if not enabled:
            self.clear_presence()
            self.disconnect()

    def _get_candidate_socket_paths(self) -> List[str]:
        if self.ipc_socket_paths:
            return self.ipc_socket_paths

        candidates = []
        xdg_runtime = os.environ.get("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}")
        for i in range(10):
            candidates.append(os.path.join(xdg_runtime, f"discord-ipc-{i}"))
        for i in range(10):
            candidates.append(os.path.join("/tmp", f"discord-ipc-{i}"))
        return candidates

    def connect(self) -> bool:
        if self.is_connected:
            return True

        if not self._enabled:
            return False

        for sock_path in self._get_candidate_socket_paths():
            if not os.path.exists(sock_path):
                continue
            try:
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.settimeout(0.5)
                s.connect(sock_path)
                self._sock = s

                # Send Handshake frame (Opcode 0)
                handshake_payload = json.dumps({"v": 1, "client_id": self.client_id}).encode("utf-8")
                header = struct.pack("<II", 0, len(handshake_payload))
                self._sock.sendall(header + handshake_payload)

                # Read handshake response
                resp_hdr = self._sock.recv(8)
                if len(resp_hdr) == 8:
                    _, resp_len = struct.unpack("<II", resp_hdr)
                    _ = self._sock.recv(resp_len)
                    self._connected = True
                    return True
                else:
                    self.disconnect()
            except Exception:
                self.disconnect()

        return False

    def disconnect(self) -> None:
        if self._sock:
            try:
                self._sock.close()
            except Exception:
                pass
            self._sock = None
        self._connected = False
        self._last_activity = None

    def _send_frame(self, opcode: int, payload_dict: Dict[str, Any]) -> bool:
        if not self.is_connected:
            if not self.connect():
                return False

        try:
            payload_bytes = json.dumps(payload_dict).encode("utf-8")
            header = struct.pack("<II", opcode, len(payload_bytes))
            self._sock.sendall(header + payload_bytes)
            return True
        except (socket.error, BrokenPipeError, OSError):
            self.disconnect()
            return False

    def update_presence(
        self,
        title: str,
        artist: str = "Unknown Artist",
        album: str = "Unknown Album",
        duration: float = 0.0,
        position: float = 0.0,
        file_size_bytes: int = 0,
        is_playing: bool = True
    ) -> bool:
        """
        Updates Discord Rich Presence with track title, artist, live progress timestamps,
        and file size information.
        """
        if not self._enabled:
            return False

        now = int(time.time())
        clean_title = (title or "Unknown Track").strip()[:128]
        clean_artist = (artist or "Unknown Artist").strip()[:128]

        # Include file size in status string if available
        size_str = format_file_size(file_size_bytes)
        extra_parts = [clean_artist]
        if album and album != "Unknown Album":
            extra_parts.append(album[:64])
        if size_str and size_str != "—":
            extra_parts.append(size_str)

        state_text = " • ".join(extra_parts)[:128]

        activity: Dict[str, Any] = {
            "details": clean_title,
            "state": state_text,
            "assets": {
                "large_image": "monoflac_logo",
                "large_text": "MonoFLAC Hi-Res Audio Player",
                "small_image": "play" if is_playing else "pause",
                "small_text": "Playing" if is_playing else "Paused"
            }
        }

        if is_playing and duration > 0:
            start_ts = int(now - max(0.0, position))
            end_ts = int(start_ts + duration)
            activity["timestamps"] = {
                "start": start_ts,
                "end": end_ts
            }

        frame = {
            "cmd": "SET_ACTIVITY",
            "args": {
                "pid": os.getpid(),
                "activity": activity
            },
            "nonce": str(uuid.uuid4())
        }

        self._last_activity = activity
        return self._send_frame(1, frame)

    def clear_presence(self) -> bool:
        """Clears the current Discord activity."""
        if not self.is_connected:
            return False

        frame = {
            "cmd": "SET_ACTIVITY",
            "args": {
                "pid": os.getpid(),
                "activity": None
            },
            "nonce": str(uuid.uuid4())
        }
        self._last_activity = None
        return self._send_frame(1, frame)
