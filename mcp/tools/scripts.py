"""Lua script authoring, syntax validation, patching, attachment, hot reload, and API docs."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def script_list(query: str = "", limit: int = 50, offset: int = 0) -> dict:
        """List .lua files in the active project with attached entity counts."""
        return transport.request("script.list", query=query, limit=limit, offset=offset)

    @server.tool()
    def script_create(path: str, content: str = "", overwrite: bool = False, validate: bool = True) -> dict:
        """Create a Lua script inside the project with syntax validation and atomic write."""
        payload: dict = {"path": path, "overwrite": overwrite, "validate": validate}
        if content:
            payload["content"] = content
        return transport.request("script.create", **payload)

    @server.tool()
    def script_read(path: str, start_line: int = 1, end_line: int = 0) -> dict:
        """Read a Lua script (or line range) inside the active project."""
        return transport.request("script.read", path=path, startLine=start_line, endLine=end_line)

    @server.tool()
    def script_write(path: str, content: str, validate: bool = True, reload: bool = True) -> dict:
        """Validate and atomically write a Lua script inside the project (optionally triggering hot reload)."""
        return transport.request("script.write", path=path, content=content, validate=validate, reload=reload)

    @server.tool()
    def script_patch(path: str, target: str = "", replacement: str = "", edits: list[dict] | None = None, validate: bool = True, reload: bool = True) -> dict:
        """Apply targeted text replacement(s) to a Lua script, validate syntax, write atomically, and optionally hot reload."""
        payload: dict = {"path": path, "validate": validate, "reload": reload}
        if edits is not None:
            payload["edits"] = edits
        else:
            payload["target"] = target
            payload["replacement"] = replacement
        return transport.request("script.patch", **payload)

    @server.tool()
    def script_attach(entity: str | int, path: str, params: dict | None = None) -> dict:
        """Attach a project Lua script to an entity with optional numeric params."""
        payload: dict = {"entity": entity, "path": path}
        if params is not None:
            payload["params"] = params
        return transport.request("script.attach", **payload)

    @server.tool()
    def script_detach(entity: str | int) -> dict:
        """Detach Lua script from an entity."""
        return transport.request("script.detach", entity=entity)

    @server.tool()
    def script_validate(content: str = "", path: str = "", name: str = "script.lua") -> dict:
        """Validate Lua syntax without executing it. Returns valid, line, and error message."""
        payload: dict = {"name": name}
        if content:
            payload["content"] = content
        elif path:
            payload["path"] = path
        return transport.request("script.validate", **payload)

    @server.tool()
    def script_reload(entity: str | int | None = None) -> dict:
        """Force hot reload of Lua scripts in Play Mode (preserving working version on error)."""
        payload: dict = {}
        if entity is not None:
            payload["entity"] = entity
        return transport.request("script.reload", **payload)

    @server.tool()
    def script_errors(clear: bool = False, limit: int = 50, offset: int = 0) -> dict:
        """Retrieve Lua runtime and syntax errors with file and line information."""
        return transport.request("script.errors", clear=clear, limit=limit, offset=offset)

    @server.tool()
    def script_api(query: str = "", limit: int = 40, offset: int = 0) -> dict:
        """Search docs/Lua.md for available Lua API functions without loading the full document."""
        return transport.request("script.api", query=query, limit=limit, offset=offset)
