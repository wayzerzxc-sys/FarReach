"""Entity CRUD, query, spatial queries, and selection."""
from mcp.server.fastmcp import FastMCP
from transport import EditorTransport


def register(server: FastMCP, transport: EditorTransport) -> None:
    @server.tool()
    def entity_create(
        name: str = "Entity",
        tag: str = "",
        parent: str | None = None,
        position: list[float] | None = None,
        rotation: list[float] | None = None,
        scale: float = 1.0,
        model: str = "",
        enabled: bool = True,
        components: dict | None = None,
        detailed: bool = False,
    ) -> dict:
        """Create an entity in Edit Mode and optionally attach components inline."""
        payload: dict = {"name": name, "tag": tag, "scale": scale, "enabled": enabled, "detailed": detailed}
        if parent:
            payload["parent"] = parent
        if position is not None:
            payload["position"] = position
        if rotation is not None:
            payload["rotation"] = rotation
        if model:
            payload["model"] = model
        if components:
            payload["components"] = components
        return transport.request("entity.create", **payload)

    @server.tool()
    def entity_get(entity: str | int, detailed: bool = True, fields: list[str] | None = None) -> dict:
        """Get entity by GUID, runtime handle (session:id:gen), or legacy index."""
        payload: dict = {"entity": entity, "detailed": detailed}
        if fields:
            payload["fields"] = fields
        return transport.request("entity.get", **payload)

    @server.tool()
    def entity_update(
        entity: str | int,
        name: str | None = None,
        tag: str | None = None,
        parent: str | None = None,
        position: list[float] | None = None,
        rotation: list[float] | None = None,
        scale: float | None = None,
        enabled: bool | None = None,
        spin: float | None = None,
        relative_to: str | None = None,
        offset: list[float] | None = None,
    ) -> dict:
        """Update entity identity, hierarchy, or transform."""
        payload: dict = {"entity": entity}
        for k, v in (
            ("name", name), ("tag", tag), ("parent", parent),
            ("position", position), ("rotation", rotation), ("scale", scale),
            ("enabled", enabled), ("spin", spin), ("relativeTo", relative_to), ("offset", offset),
        ):
            if v is not None:
                payload[k] = v
        return transport.request("entity.update", **payload)

    @server.tool()
    def entity_delete(entity: str | int, recursive: bool = False) -> dict:
        """Delete an entity (and optionally its children) in Edit Mode."""
        return transport.request("entity.delete", entity=entity, recursive=recursive)

    @server.tool()
    def entity_duplicate(entity: str | int, name: str | None = None, offset: list[float] | None = None) -> dict:
        """Duplicate an entity with a new GUID."""
        payload: dict = {"entity": entity}
        if name is not None:
            payload["name"] = name
        if offset is not None:
            payload["offset"] = offset
        return transport.request("entity.duplicate", **payload)

    @server.tool()
    def entity_find(name: str = "", tag: str = "", guid: str = "", components: list[str] | None = None, limit: int = 50) -> dict:
        """Find entities matching name substring, tag, GUID, or required components."""
        payload: dict = {"limit": limit}
        if name:
            payload["name"] = name
        if tag:
            payload["tag"] = tag
        if guid:
            payload["guid"] = guid
        if components:
            payload["components"] = components
        return transport.request("entity.find", **payload)

    @server.tool()
    def entity_query(
        name: str = "",
        tag: str = "",
        parent: str = "",
        components: list[str] | None = None,
        fields: list[str] | None = None,
        center: list[float] | None = None,
        radius: float | None = None,
        detailed: bool = False,
        limit: int = 50,
        offset: int = 0,
    ) -> dict:
        """Paginated entity query with component, tag, name, spatial radius, and field projection filters."""
        payload: dict = {"detailed": detailed, "limit": limit, "offset": offset}
        if name:
            payload["name"] = name
        if tag:
            payload["tag"] = tag
        if parent:
            payload["parent"] = parent
        if components:
            payload["components"] = components
        if fields:
            payload["fields"] = fields
        if center is not None and radius is not None:
            payload["center"] = center
            payload["radius"] = radius
        return transport.request("entity.query", **payload)

    @server.tool()
    def spatial_query(action: str, params: dict | None = None) -> dict:
        """Spatial ops: bounds, distance, raycast, group, align, distribute, snap_to_surface."""
        return transport.request("spatial.query", action=action, **(params or {}))

    @server.tool()
    def selection(action: str = "get", entity: str | None = None, entities: list[str] | None = None) -> dict:
        """Selection control: get, set, clear, focus."""
        payload: dict = {"action": action}
        if entity is not None:
            payload["entity"] = entity
        if entities is not None:
            payload["entities"] = entities
        return transport.request("selection", **payload)
