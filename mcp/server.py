"""FarReach MCP 2.0 server entry point (stdio transport, zero duplicated schemas)."""
import sys
from pathlib import Path

_DIR = str(Path(__file__).resolve().parent)
if _DIR not in sys.path:
    sys.path.insert(0, _DIR)

from mcp.server.fastmcp import FastMCP
from schemas import SchemaCache
from transport import EditorTransport
from tools import (
    assets,
    components,
    diagnostics,
    discovery,
    entities,
    legacy,
    projects,
    runtime,
    scripts,
    systems,
    transactions,
    viewport,
)

server = FastMCP("FarReach")
transport = EditorTransport()
cache = SchemaCache()

discovery.register(server, transport, cache)
entities.register(server, transport)
components.register(server, transport, cache)
systems.register(server, transport)
transactions.register(server, transport)
projects.register(server, transport)
assets.register(server, transport)
scripts.register(server, transport)
runtime.register(server, transport)
viewport.register(server, transport)
diagnostics.register(server, transport)
legacy.register(server, transport)

if __name__ == "__main__":
    server.run(transport="stdio")
