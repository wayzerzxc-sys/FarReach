"""Project management, structure, settings, autosave, dependencies, and build."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def project_manage(action: str = "info", path: str = "", replace: bool = False, options: dict | None = None) -> dict | str:
        """Project ops: info, list, structure, new, open, save, save_as, settings_get, settings_set, autosave, recover, scenes, switch_scene, dependencies, check_missing, changes, build, build_status."""
        payload: dict = {"action": action, "replace": replace, **(options or {})}
        if path:
            payload["path"] = path
        return transport.request("project", **payload)
