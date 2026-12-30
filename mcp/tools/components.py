"""Universal component tools — auto-discovers every C++ component registered in ReflectionRegistry."""
from mcp.server.fastmcp import FastMCP
from schemas import SchemaCache
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport, cache: SchemaCache) -> None:
    @server.tool()
    def components_list(entity: str | int | None = None, detailed: bool = False) -> dict:
        """List all registered components (or components attached to a specific entity)."""
        payload: dict = {"detailed": detailed}
        if entity is not None:
            payload["entity"] = entity
        return transport.request("component.list", **payload)

    @server.tool()
    def component_schema(type: str) -> dict:
        """Get full field/action schema for any registered component type."""
        return cache.get_schema(transport, type)

    @server.tool()
    def component_add(entity: str | int, type: str, properties: dict | None = None) -> dict:
        """Add any registered component to an entity with validated initial properties."""
        return transport.request("component.add", entity=entity, type=type, properties=properties or {})

    @server.tool()
    def component_get(entity: str | int, type: str, fields: list[str] | None = None) -> dict:
        """Read component properties (with optional field projection)."""
        payload: dict = {"entity": entity, "type": type}
        if fields:
            payload["fields"] = fields
        return transport.request("component.get", **payload)

    @server.tool()
    def component_set(entity: str | int, type: str, properties: dict) -> dict:
        """Modify validated properties of a component on an entity."""
        return transport.request("component.set", entity=entity, type=type, properties=properties)

    @server.tool()
    def component_remove(entity: str | int, type: str) -> dict:
        """Remove a non-implicit component from an entity."""
        return transport.request("component.remove", entity=entity, type=type)

    @server.tool()
    def component_reset(entity: str | int, type: str) -> dict:
        """Reset a component's properties back to registered defaults."""
        return transport.request("component.reset", entity=entity, type=type)

    @server.tool()
    def component_copy(source: str | int, target: str | int, type: str) -> dict:
        """Copy a component and its properties from source entity to target entity."""
        return transport.request("component.copy", source=source, target=target, type=type)

    @server.tool()
    def component_invoke(entity: str | int, type: str, action: str, arguments: dict | None = None) -> dict:
        """Invoke a registered action on a component (e.g. PhysicsBody.impulse, Animator.play, Transform.look_at)."""
        return transport.request(
            "component.invoke", entity=entity, type=type, action=action, arguments=arguments or {}
        )
