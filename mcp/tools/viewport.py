"""Viewport screenshots, editor camera control, spatial screen queries, and debug overlays."""
from mcp.server.fastmcp import FastMCP, Image
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def screenshot(mode: str = "editor", entity: str | None = None, width: int = 0, height: int = 0) -> Image:
        """Capture PNG screenshot. mode: editor|scene|game|object. Optional width/height resize."""
        payload: dict = {"mode": mode, "width": width, "height": height}
        if entity is not None:
            payload["entity"] = entity
        return transport.request("viewport.screenshot", **payload)

    @server.tool()
    def camera(
        action: str = "get",
        position: list[float] | None = None,
        yaw: float | None = None,
        pitch: float | None = None,
        fov: float | None = None,
        view: str | None = None,
        entity: str | None = None,
        target: list[float] | None = None,
        distance: float = 10.0,
    ) -> dict:
        """Editor camera control: get, set, preset (top/bottom/front/back/left/right/perspective), focus."""
        payload: dict = {"action": action, "distance": distance}
        for k, v in (
            ("position", position), ("yaw", yaw), ("pitch", pitch), ("fov", fov),
            ("view", view), ("entity", entity), ("target", target),
        ):
            if v is not None:
                payload[k] = v
        return transport.request("camera", **payload)

    @server.tool()
    def viewport_query(action: str = "visible", params: dict | None = None) -> dict:
        """Viewport queries: visible, screen_bounds, world_to_screen, screen_to_world, pick."""
        return transport.request("viewport.query", action=action, **(params or {}))

    @server.tool()
    def debug_overlays(settings: dict | None = None) -> dict:
        """Get or toggle viewport debug overlays (showGrid, showBoundingBox, showColliders, showLightGizmos, showSkeleton, showBoneNames, showIKTargets, showFootRays, showRootMotionPath)."""
        payload: dict = {}
        if settings is not None:
            payload["set"] = settings
        return transport.request("debug.overlays", **payload)
