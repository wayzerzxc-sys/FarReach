"""Backward-compatible MCP 1.0 tool aliases."""
import json
from typing import Literal
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def state() -> dict:
        """[Legacy] Read active project, camera, selected ID, objects and Play status."""
        return transport.request("state")

    @server.tool()
    def project(action: Literal["new", "open", "save"], path: str = "", replace: bool = False) -> str:
        """[Legacy] New/open/save project."""
        return transport.request(action, path=path, replace=replace)

    @server.tool()
    def object_edit(action: Literal["create", "update", "delete"], id: int = -1, fields: dict | None = None) -> str:
        """[Legacy] Edit a scene object by current zero-based ID."""
        return json.dumps(
            transport.request("object", action=action, id=id, fields=fields or {}),
            ensure_ascii=False,
        )

    @server.tool()
    def model_import(path: str) -> str:
        """[Legacy] Queue an absolute GLB or glTF path."""
        return transport.request("import", path=path)

    @server.tool()
    def build(path: str) -> str:
        """[Legacy] Export a new Windows game folder via the editor."""
        return transport.request("build", path=path)
