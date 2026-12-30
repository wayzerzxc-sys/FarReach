"""Project asset management (list, import, mkdir, move/rename, search, metadata, deps, reimport, check)."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def asset_list(dir: str = "", type: str = "", recursive: bool = True, limit: int = 50, offset: int = 0) -> dict:
        """List project files and directories with GUIDs and types."""
        return transport.request("asset.list", dir=dir, type=type, recursive=recursive, limit=limit, offset=offset)

    @server.tool()
    def asset_import(path: str, dest_dir: str = "Assets", spawn: bool = True) -> dict:
        """Import GLB, glTF, image, audio (.wav), font, or Lua file from an absolute path."""
        return transport.request("asset.import", path=path, destDir=dest_dir, spawn=spawn)

    @server.tool()
    def asset_mkdir(path: str) -> dict:
        """Create a directory inside the active project."""
        return transport.request("asset.mkdir", path=path)

    @server.tool()
    def asset_move(source: str, destination: str) -> dict:
        """Move or rename an asset inside the project while preserving its .frmeta GUID and updating references."""
        return transport.request("asset.move", **{"from": source, "to": destination})

    @server.tool()
    def asset_search(query: str = "", type: str = "", guid: str = "", limit: int = 50, offset: int = 0) -> dict:
        """Search project assets by name, type, or GUID."""
        return transport.request("asset.search", query=query, type=type, guid=guid, limit=limit, offset=offset)

    @server.tool()
    def asset_info(path: str) -> dict:
        """Read metadata for a project asset (meshes, triangles, bones, clips, image dimensions, size, GUID)."""
        return transport.request("asset.info", path=path)

    @server.tool()
    def asset_dependencies(path: str) -> dict:
        """Inspect external dependencies referenced by a .gltf asset."""
        return transport.request("asset.dependencies", path=path)

    @server.tool()
    def asset_used_by(path: str) -> dict:
        """Find entities referencing the given model or script asset."""
        return transport.request("asset.used_by", path=path)

    @server.tool()
    def asset_reimport(path: str) -> dict:
        """Invalidate cached asset data and refresh the asset browser."""
        return transport.request("asset.reimport", path=path)

    @server.tool()
    def asset_check() -> dict:
        """Check for missing references, unused model/script assets, and total project size."""
        return transport.request("asset.check")
