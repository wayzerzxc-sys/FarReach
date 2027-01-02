"""File-based local IPC transport for FarReach Editor MCP 2.0."""
from pathlib import Path
import ctypes
import ctypes.wintypes
import json
import os
import subprocess
import threading
import time
import uuid

from mcp.server.fastmcp import Image

PROTOCOL_VERSION = "2.0.0"
ROOT = Path(__file__).resolve().parents[1]
_PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
_STILL_ACTIVE = 259
_EDITOR_IMAGE_NAME = "farreacheditor.exe"


class EditorTransport:
    def __init__(self) -> None:
        self._channel: Path | None = None
        self._pid: int | None = None
        self._lock = threading.Lock()
        self._default_timeout = 60.0

    @property
    def pid(self) -> int | None:
        return self._pid

    @property
    def connected(self) -> bool:
        return self._channel is not None and self._channel.is_dir()

    @staticmethod
    def _is_live_editor_process(kernel, pid: int) -> bool:
        if pid <= 0:
            return False
        handle = kernel.OpenProcess(_PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
        if not handle:
            return False
        try:
            exit_code = ctypes.wintypes.DWORD(0)
            if not kernel.GetExitCodeProcess(handle, ctypes.byref(exit_code)):
                return False
            if exit_code.value != _STILL_ACTIVE:
                return False
            buf_len = ctypes.wintypes.DWORD(32768)
            buf = ctypes.create_unicode_buffer(buf_len.value)
            if not kernel.QueryFullProcessImageNameW(
                handle, 0, buf, ctypes.byref(buf_len)
            ):
                return False
            return Path(buf.value).name.lower() == _EDITOR_IMAGE_NAME
        finally:
            kernel.CloseHandle(handle)

    @staticmethod
    def sessions() -> dict[int, Path]:
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.OpenProcess.argtypes = [
            ctypes.wintypes.DWORD,
            ctypes.wintypes.BOOL,
            ctypes.wintypes.DWORD,
        ]
        kernel.OpenProcess.restype = ctypes.wintypes.HANDLE
        kernel.GetExitCodeProcess.argtypes = [
            ctypes.wintypes.HANDLE,
            ctypes.POINTER(ctypes.wintypes.DWORD),
        ]
        kernel.GetExitCodeProcess.restype = ctypes.wintypes.BOOL
        kernel.QueryFullProcessImageNameW.argtypes = [
            ctypes.wintypes.HANDLE,
            ctypes.wintypes.DWORD,
            ctypes.wintypes.LPWSTR,
            ctypes.POINTER(ctypes.wintypes.DWORD),
        ]
        kernel.QueryFullProcessImageNameW.restype = ctypes.wintypes.BOOL
        kernel.CloseHandle.argtypes = [ctypes.wintypes.HANDLE]
        kernel.CloseHandle.restype = ctypes.wintypes.BOOL

        out: dict[int, Path] = {}
        base = Path(os.environ["LOCALAPPDATA"]) / "FarReach" / "Bridge"
        if not base.is_dir():
            return out
        for folder in base.glob("FarReach-*-*"):
            parts = folder.name.split("-")
            if len(parts) < 3:
                continue
            pid_str = parts[1]
            if not pid_str.isdecimal() or not folder.is_dir():
                continue
            pid = int(pid_str)
            if not EditorTransport._is_live_editor_process(kernel, pid):
                continue
            prev = out.get(pid)
            if prev is None or folder.stat().st_mtime > prev.stat().st_mtime:
                out[pid] = folder
        return out

    def connect(self, pid: int = 0, launch: bool = False) -> dict:
        if launch:
            exe = ROOT / "bin" / "FarReachEditor.exe"
            process = subprocess.Popen(
                [str(exe), "--mcp"],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                creationflags=subprocess.CREATE_NO_WINDOW,
            )
            pid = process.pid
            for _ in range(300):
                if pid in self.sessions() or process.poll() is not None:
                    break
                time.sleep(0.05)
        available = self.sessions()
        if not pid and len(available) == 1:
            pid = next(iter(available))
        if pid not in available:
            raise ValueError(
                f"Choose an enabled editor PID {list(available)} or launch=true"
            )
        with self._lock:
            self._channel = available[pid]
            self._pid = pid
        return {"pid": pid, "protocolVersion": PROTOCOL_VERSION, "state": self.request("state")}

    def reconnect(self) -> bool:
        available = self.sessions()
        if self._pid and self._pid in available:
            self._channel = available[self._pid]
            return True
        if len(available) == 1:
            self._pid = next(iter(available))
            self._channel = available[self._pid]
            return True
        return False

    def request(self, op: str, timeout: float | None = None, **payload):
        with self._lock:
            if self._channel is None or not self._channel.is_dir():
                if not self.reconnect():
                    raise RuntimeError("Call connect() first or restart the editor with MCP enabled")
            assert self._channel is not None
            key = self._channel / uuid.uuid4().hex
            temp, req, reply, png = [
                key.with_suffix(s) for s in (".tmp", ".request", ".reply", ".png")
            ]
            body = {"op": op, "protocol": PROTOCOL_VERSION, **payload}
            temp.write_text(json.dumps(body, ensure_ascii=False), encoding="utf-8")
            temp.replace(req)
            try:
                end = time.monotonic() + (timeout or self._default_timeout)
                while not reply.is_file():
                    if time.monotonic() > end:
                        raise TimeoutError(
                            f"Editor did not respond to '{op}' within {timeout or self._default_timeout:.0f}s."
                        )
                    time.sleep(0.025)
                data = json.loads(reply.read_text(encoding="utf-8"))
                if "error" in data:
                    detail = data.get("errorDetail")
                    if detail:
                        raise RuntimeError(json.dumps(detail, ensure_ascii=False))
                    raise RuntimeError(data["error"])
                if op in ("shot", "viewport.screenshot"):
                    return Image(data=png.read_bytes(), format="png")
                return data["result"]
            finally:
                for file in (req, reply, png):
                    file.unlink(missing_ok=True)
