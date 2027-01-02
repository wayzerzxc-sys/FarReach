"""Universal subsystem access (environment, physics, nav, world, vehicle, ragdoll, animation, camera, story, ui, audio, render)."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def system_list(detailed: bool = False) -> dict:
        """List all registered engine subsystems, their fields, actions, and unsupported ops."""
        return transport.request("system.list", detailed=detailed)

    @server.tool()
    def system_get(name: str, fields: list[str] | None = None, schema: bool = False) -> dict:
        """Read current properties of an engine subsystem (environment, physics, nav/navigation, world, vehicle, ragdoll, animation, camera, story, ui, audio, render)."""
        payload: dict = {"name": name, "schema": schema}
        if fields:
            payload["fields"] = fields
        return transport.request("system.get", **payload)

    @server.tool()
    def system_set(name: str, properties: dict) -> dict:
        """Modify writable properties of an engine subsystem (e.g. environment sky/fog/bloom/toneMap, render vsync, audio volume)."""
        return transport.request("system.set", name=name, properties=properties)

    @server.tool()
    def system_invoke(name: str, action: str, arguments: dict | None = None) -> dict:
        """Invoke a subsystem action (e.g. nav.build/find_path/add_agent, world.save/load/register_chunk, vehicle.list/state/set_input/impulse, ragdoll.get/set, animation.set_morph/bone_offset/deform_set, camera.ortho/dof/autofocus/world_to_screen, physics.raycast, story.set, ui.click, audio.play)."""
        return transport.request("system.invoke", name=name, action=action, arguments=arguments or {})
