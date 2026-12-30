"""Discovery, capabilities, schema introspection, and incremental events."""
from mcp.server.fastmcp import FastMCP
from schemas import SchemaCache
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport, cache: SchemaCache) -> None:
    @server.tool()
    def editors() -> list[int]:
        """List local FarReach editor PIDs that have enabled MCP."""
        return list(transport.sessions())

    @server.tool()
    def connect(pid: int = 0, launch: bool = False) -> dict:
        """Attach to one enabled editor. launch=true starts a new empty window."""
        cache.invalidate()
        return transport.connect(pid=pid, launch=launch)

    @server.tool()
    def engine_info() -> dict:
        """Get engine version, MCP protocol version, GPU, project path, Play status, and revision."""
        info = transport.request("engine.info")
        if "schemaHash" in info:
            cache.sync_hash(transport, str(info["schemaHash"]))
        return info

    @server.tool()
    def capabilities() -> dict:
        """List registered components, subsystems, supported features, and explicitly unsupported operations."""
        res = transport.request("capabilities")
        if "schemaHash" in res:
            cache.sync_hash(transport, str(res["schemaHash"]))
        return res

    @server.tool()
    def schema_list(kind: str = "all", detailed: bool = False) -> dict:
        """List component and/or system schemas dynamically from C++ ReflectionRegistry. kind: all|components|systems."""
        res = transport.request("schema.list", kind=kind, detailed=detailed)
        if "schemaHash" in res:
            cache.sync_hash(transport, str(res["schemaHash"]))
        return res

    @server.tool()
    def schema_get(type: str, refresh: bool = False) -> dict:
        """Get complete schema (fields, defaults, ranges, enums, dependencies, actions) for any component or system."""
        return cache.get_schema(transport, type, refresh=refresh)

    @server.tool()
    def schema_search(query: str, limit: int = 25, offset: int = 0) -> dict:
        """Search components, fields, systems, and actions without downloading all schemas."""
        return transport.request("schema.search", query=query, limit=limit, offset=offset)

    @server.tool()
    def events(cursor: int = 0, limit: int = 100) -> dict:
        """Fetch incremental engine/editor events since cursor."""
        return transport.request("events", cursor=cursor, limit=limit)
