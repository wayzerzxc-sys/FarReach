"""Batch execution, explicit transactions, Undo/Redo, history, and checkpoints."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def batch(
        commands: list[dict],
        atomic: bool = True,
        dry_run: bool = False,
        label: str = "MCP Batch",
    ) -> dict:
        """Execute many ops in one roundtrip with $ref chaining, dry-run validation, atomic rollback, and single Undo step."""
        return transport.request(
            "batch", commands=commands, atomic=atomic, dry_run=dry_run, label=label
        )

    @server.tool()
    def transaction_begin(label: str = "MCP Transaction") -> dict:
        """Start an explicit multi-request Undo transaction in Edit Mode."""
        return transport.request("transaction.begin", label=label)

    @server.tool()
    def transaction_commit() -> dict:
        """Commit the active Undo transaction as a single history entry."""
        return transport.request("transaction.commit")

    @server.tool()
    def transaction_rollback() -> dict:
        """Rollback all changes made inside the active transaction."""
        return transport.request("transaction.rollback")

    @server.tool()
    def undo() -> dict:
        """Undo the last editor action or batch transaction."""
        return transport.request("undo")

    @server.tool()
    def redo() -> dict:
        """Redo the last undone action or batch transaction."""
        return transport.request("redo")

    @server.tool()
    def history(limit: int = 50) -> dict:
        """List recent Undo/Redo entries and current document revision."""
        return transport.request("history", limit=limit)

    @server.tool()
    def checkpoint_create(label: str = "Checkpoint") -> dict:
        """Save an in-memory scene checkpoint snapshot."""
        return transport.request("checkpoint.create", label=label)

    @server.tool()
    def checkpoint_restore(id: int) -> dict:
        """Restore a previously created in-memory scene checkpoint."""
        return transport.request("checkpoint.restore", id=id)

    @server.tool()
    def checkpoint_list() -> dict:
        """List available in-memory scene checkpoints."""
        return transport.request("checkpoint.list")
