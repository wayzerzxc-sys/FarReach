"""Diagnostics, filtered logs, and schema documentation export."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def diagnostics() -> dict:
        """Get FPS, CPU/CPU-wait/GPU frame time (cpuMs, cpuWaitMs, gpuMs), VMA VRAM, ECS entity/component counts, render batches, and physics stats."""
        return transport.request("diagnostics")

    @server.tool()
    def logs(level: str = "", query: str = "", limit: int = 80, offset: int = 0) -> dict | list[str]:
        """Get recent editor logs, optionally filtered by level (error|warning|lua) and substring query."""
        if not level and not query and offset == 0 and limit == 80:
            return transport.request("logs")
        return transport.request("logs.filtered", level=level, query=query, limit=limit, offset=offset)

    @server.tool()
    def docs_export(format: str = "markdown") -> dict:
        """Generate up-to-date component and subsystem reference docs directly from ReflectionRegistry."""
        return transport.request("docs.export", format=format)
