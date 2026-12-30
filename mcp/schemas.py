"""Lightweight client-side schema cache keyed by (editor PID, schemaHash).

No component or subsystem definitions are duplicated in Python: everything is
fetched dynamically from the running engine's ReflectionRegistry.
"""
from transport import EditorTransport


class SchemaCache:
    def __init__(self) -> None:
        self._key: tuple[int | None, str | None] = (None, None)
        self._components: dict[str, dict] = {}
        self._systems: dict[str, dict] = {}

    def invalidate(self) -> None:
        self._key = (None, None)
        self._components.clear()
        self._systems.clear()

    def get_schema(self, transport: EditorTransport, type_name: str, refresh: bool = False) -> dict:
        if not refresh and (type_name in self._components or type_name in self._systems):
            if self._key[0] == transport.pid:
                if type_name in self._components:
                    return {"kind": "component", "schema": self._components[type_name]}
                return {"kind": "system", "schema": self._systems[type_name]}
        res = transport.request("schema.get", type=type_name)
        kind = res.get("kind")
        if kind == "component":
            self._components[type_name] = res["schema"]
        elif kind == "system":
            self._systems[type_name] = res["schema"]
        self._key = (transport.pid, self._key[1])
        return res

    def sync_hash(self, transport: EditorTransport, schema_hash: str) -> None:
        if self._key != (transport.pid, schema_hash):
            self._components.clear()
            self._systems.clear()
            self._key = (transport.pid, schema_hash)
