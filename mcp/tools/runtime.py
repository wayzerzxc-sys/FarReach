"""Play Mode lifecycle, deterministic fixed ticks, simulated game input, and runtime assertions."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def playback(action: str, ticks: int = 1, scale: float | None = None) -> dict:
        """Play Mode control: play, stop, pause, resume, step (with optional fixed ticks), set_time_scale."""
        payload: dict = {"action": action, "ticks": ticks}
        if scale is not None:
            payload["scale"] = scale
        return transport.request("playback", **payload)

    @server.tool()
    def runtime_input(
        ticks: int = 1,
        hold_keys: list[str] | None = None,
        move: list[float] | None = None,
        look: list[float] | None = None,
        jump: bool = False,
        sprint: bool = False,
        fire: bool = False,
        ui: dict | None = None,
        execute_now: bool = True,
    ) -> dict:
        """Inject simulated keyboard/mouse/gamepad/UI input directly into FarReach Input (never touches Windows desktop)."""
        payload: dict = {"ticks": ticks, "jump": jump, "sprint": sprint, "fire": fire, "executeNow": execute_now}
        if hold_keys is not None:
            payload["holdKeys"] = hold_keys
        if move is not None:
            payload["move"] = move
        if look is not None:
            payload["look"] = look
        if ui is not None:
            payload["ui"] = ui
        return transport.request("runtime.input", **payload)

    @server.tool()
    def runtime_state(include_entities: bool = False, include_snapshot: bool = False, limit: int = 50) -> dict:
        """Read Play Mode session ID, fixed step count, camera, physics stats, and optional entities/snapshot."""
        return transport.request(
            "runtime.state",
            includeEntities=include_entities,
            includeSnapshot=include_snapshot,
            limit=limit,
        )

    @server.tool()
    def runtime_wait(condition: dict, max_ticks: int = 180) -> dict:
        """Advance fixed physics ticks until condition is met (choice_active, subtitle_contains, story_flag, ui_visible, grounded)."""
        return transport.request("runtime.wait", condition=condition, maxTicks=max_ticks)

    @server.tool()
    def runtime_diff(before: dict) -> dict:
        """Compare current Play Mode state snapshot against a previous snapshot."""
        return transport.request("runtime.diff", before=before)
