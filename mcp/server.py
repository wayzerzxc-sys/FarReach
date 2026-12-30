"""FarReach Editor tools. Start with stdio, then use connect()."""
from pathlib import Path
from typing import Literal
import json
import os
import subprocess
import tempfile
import threading
import time
import uuid
import ctypes
from mcp.server.fastmcp import FastMCP, Image

root = Path(__file__).resolve().parents[1]
server = FastMCP("FarReach")
channel = None
lock = threading.Lock()

def sessions():
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    out = {}
    folder = Path(os.environ["LOCALAPPDATA"])/"FarReach"/"Bridge"
    for folder in folder.glob("FarReach-*-*"):
        pid = folder.name.split("-")[1]
        if not pid.isdecimal() or not folder.is_dir():
            continue
        handle = kernel.OpenProcess(0x1000, False, int(pid))
        if handle:
            kernel.CloseHandle(handle)
            out[int(pid)] = folder
    return out

@server.tool()
def editors() -> list[int]:
    """List local FarReach editor PIDs that have enabled MCP."""
    return list(sessions())

@server.tool()
def connect(pid: int = 0, launch: bool = False) -> dict:
    """Attach to one enabled editor. launch=true starts a new empty window."""
    global channel
    if launch:
        process = subprocess.Popen([str(root/"bin/FarReachEditor.exe"), "--mcp"],
                                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW)
        pid = process.pid
        for _ in range(300):
            if pid in sessions() or process.poll() is not None:
                break
            time.sleep(.05)
    available = sessions()
    if not pid and len(available)==1:
        pid = next(iter(available))
    if pid not in available:
        raise ValueError(f"Choose an enabled PID {list(available)} or launch=true")
    channel = available[pid]
    return {"pid": pid, "state": request("state")}

def request(op, **payload):
    with lock:
        if channel is None:
            raise RuntimeError("Call connect first")
        key = channel / uuid.uuid4().hex
        temp, req, reply, png = [key.with_suffix(s) for s in (".tmp",".request",".reply",".png")]
        temp.write_text(json.dumps({"op":op,**payload}),encoding="utf-8")
        temp.replace(req)
        try:
            end = time.monotonic() + 60
            while not reply.is_file():
                if time.monotonic() > end:
                    raise TimeoutError("Editor did not respond. Check editor state before retrying.")
                time.sleep(.03)
            data = json.loads(reply.read_text(encoding="utf-8"))
            if "error" in data:
                raise RuntimeError(data["error"])
            if op=="shot":
                return Image(data=png.read_bytes(), format="png")
            return data["result"]
        finally:
            for file in (req,reply,png):
                file.unlink(missing_ok=True)

@server.tool()
def state() -> dict:
    """Read active project, camera, selected ID, objects and Play status. IDs change after deletion."""
    return request("state")

@server.tool()
def logs() -> list[str]:
    """Get recent editor messages and Lua errors."""
    return request("logs")

@server.tool()
def screenshot() -> Image:
    """Capture a PNG of the editor and its current rendered scene."""
    return request("shot")

@server.tool()
def project(action: Literal["new","open","save"], path: str="", replace: bool=False) -> str:
    """New takes a new absolute project folder. Open takes an absolute .frproj path. Save uses current file by default. replace discards unsaved edits when switching."""
    return request(action,path=path,replace=replace)

@server.tool()
def object_edit(action: Literal["create","update","delete"], id: int=-1, fields: dict|None=None) -> str:
    """Edit a scene object by current zero-based ID. Fields: name, tag, position/rotation/size/offset/color [x,y,z], scale, mass, power, spin, follow, light, enabled, trigger, params (number map), script (project-relative Lua), body (0 none 1 static 2 dynamic 3 character)."""
    return json.dumps(request("object",action=action,id=id,fields=fields or {}),ensure_ascii=False)

@server.tool()
def model_import(path: str) -> str:
    """Queue an absolute GLB or glTF path. Check state.loading and logs for completion."""
    return request("import",path=path)

@server.tool()
def playback(action: Literal["play","stop","pause","resume","step"]) -> dict:
    """Start/stop the Play copy, pause, resume or advance one physics step."""
    return request("control",action=action)

@server.tool()
def build(path: str) -> str:
    """Export a new Windows game folder via the editor. Requires an absolute unused path."""
    return request("build",path=path)

if __name__ == "__main__":
    server.run(transport="stdio")


