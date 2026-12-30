# FarReach MCP 2.0

Универсальный интерфейс управления движком FarReach через ИИ-агентов (протокол `2.0.0`, stdio-транспорт, локальный файловый IPC в `%LOCALAPPDATA%\FarReach\Bridge`). Сетевые порты не открываются; MCP не попадает в экспортируемые игры (`Game.exe`) и полностью отключается при сборке с `-DFARREACH_ENABLE_MCP=OFF`.

## Быстрый старт для ИИ-агентов

1. `editors()` → список PID запущенных окон с включённым MCP (`FARREACH / HUB → Подключить MCP` или `--mcp`).
2. `connect(pid=...)` (или `connect(launch=True)` для нового окна).
3. `engine_info()` / `capabilities()` → версия протокола, `schemaHash`, список всех зарегистрированных компонентов, подсистем и явно неподдерживаемых операций.
4. `schema_list(kind="all", detailed=False)` / `schema_search(query=...)` / `schema_get(type=...)` → получение актуальных схем прямо из C++ `ReflectionRegistry` без чтения исходников движка.

## Архитектура и автоматическое обнаружение компонентов

- `include/Reflection.hpp` + `src/reflection.cpp` — единый `ReflectionRegistry` (C++23).
- Поддерживаемые типы: `bool`, `int`, `float`, `double`, `string`, `enum`, `vec2`, `vec3`, `dvec3`, `vec4`, `quaternion`, `color`, `asset`, `entity`, `struct`, `array`, `map`.
- Для каждого компонента регистрируются: имя, стабильный `typeId` (FNV-1a), категория, описание, `schemaVersion`, поля (default, min/max, unit, enum, readOnly, editMode/playMode), зависимости, уведомления подсистем и действия.
- Встроенные компоненты (`Identity`, `Transform`, `AssetRef`, `Light`, `PhysicsBody`, `CharacterController`, `Script`, `Animator`, `AnimationConfig`, `SocketAttachment`) и подсистемы (`environment`, `physics`, `animation`, `story`, `ui`, `audio`, `render`) регистрируются в `editor/mcp/ComponentRegistry.cpp`.
- Новые пользовательские компоненты, зарегистрированные через `ReflectionRegistry::bindCustomStorage<T>`, автоматически сохраняются в `Object::extensions` (`.frproj` секция `"components"`), переносятся в `entt::registry` при `spawnObject` / `exportObject`, отображаются в Inspector и становятся доступны через MCP без изменения `mcp/server.py` и `editor/bridge.cpp`.

## Группы инструментов

| Группа | Инструменты |
|---|---|
| Discovery & Schema | `editors`, `connect`, `engine_info`, `capabilities`, `schema_list`, `schema_get`, `schema_search`, `events` |
| Entities & World | `entity_create`, `entity_get`, `entity_update`, `entity_delete`, `entity_duplicate`, `entity_find`, `entity_query`, `spatial_query`, `selection` |
| Components (универсальные) | `components_list`, `component_schema`, `component_add`, `component_get`, `component_set`, `component_remove`, `component_reset`, `component_copy`, `component_invoke` |
| Subsystems | `system_list`, `system_get`, `system_set`, `system_invoke` |
| Batch & History | `batch`, `transaction_begin`, `transaction_commit`, `transaction_rollback`, `undo`, `redo`, `history`, `checkpoint_create`, `checkpoint_restore`, `checkpoint_list` |
| Projects | `project_manage` (`info`, `list`, `structure`, `new`, `open`, `save`, `save_as`, `settings_get`, `settings_set`, `autosave`, `recover`, `scenes`, `switch_scene`, `dependencies`, `check_missing`, `changes`, `build`, `build_status`) |
| Assets | `asset_list`, `asset_import`, `asset_mkdir`, `asset_move`, `asset_search`, `asset_info`, `asset_dependencies`, `asset_used_by`, `asset_reimport`, `asset_check` |
| Lua Scripts | `script_list`, `script_create`, `script_read`, `script_write`, `script_patch`, `script_attach`, `script_detach`, `script_validate`, `script_reload`, `script_errors`, `script_api` |
| Play Mode & Tests | `playback`, `runtime_input`, `runtime_state`, `runtime_wait`, `runtime_diff` |
| Viewport & Camera | `screenshot` (`editor`/`scene`/`game`/`object`, resize), `camera`, `viewport_query`, `debug_overlays` |
| Diagnostics & Docs | `diagnostics`, `logs`, `docs_export` |
| Legacy 1.0 | `state`, `project`, `object_edit`, `model_import`, `build` |

## Примеры JSON-запросов

### Универсальное изменение компонента

```json
{
  "op": "component.set",
  "entity": "8FC2D11A-0000-4000-8000-000000000001",
  "type": "CharacterController",
  "properties": {
    "speed": 6.5,
    "jump": 4.2,
    "height": 1.8
  }
}
```

### Атомарный `batch` с `$ref` и одной записью Undo

```json
{
  "op": "batch",
  "atomic": true,
  "dry_run": false,
  "commands": [
    {"op": "entity.create", "ref": "player", "name": "Player", "position": [0, 1, 0]},
    {"op": "component.add", "entity": "$player", "type": "CharacterController", "properties": {"speed": 5.5}},
    {"op": "script.attach", "entity": "$player", "path": "Scripts/Player.lua"}
  ]
}
```

### Запрос с фильтрацией, пагинацией и проекцией полей (экономия токенов)

```json
{
  "op": "entity.query",
  "components": ["Light"],
  "fields": ["guid", "position", "power"],
  "limit": 50,
  "offset": 0
}
```

### Автопроверка в Play Mode

```json
{"op": "playback", "action": "play"}
{"op": "runtime.input", "holdKeys": ["w"], "ticks": 120}
{"op": "runtime.input", "holdKeys": ["e"], "ticks": 2}
{"op": "runtime.wait", "condition": {"type": "choice_active", "value": true}, "maxTicks": 120}
{"op": "system.invoke", "name": "story", "action": "select_choice", "arguments": {"index": 2}}
{"op": "system.invoke", "name": "story", "action": "get", "arguments": {"key": "met_npc"}}
{"op": "viewport.screenshot", "mode": "game", "width": 640, "height": 360}
{"op": "playback", "action": "stop"}
```

## Повторная установка MCP в Codex

Из папки `Engine` в PowerShell:

```powershell
python -m venv ..\work\mcp-env
..\work\mcp-env\Scripts\python.exe -m pip install -r mcp\requirements.txt
codex mcp add farreach -- (Resolve-Path ..\work\mcp-env\Scripts\python.exe).Path (Resolve-Path mcp\server.py).Path
```

## Безопасность и ограничения

- Файловые операции (`script.*`, `asset.*`) строго ограничены корнем активного проекта.
- Произвольное выполнение команд ОС (PowerShell/cmd) и прямая запись в память запрещены.
- Необратимые операции (`project.save`, `build`, `asset.import`, `script.write`) явно отклоняются при `batch(atomic=True)`.
- Проверка синтаксиса Lua (`script_validate`) использует `luaL_loadbufferx` без исполнения кода.
- Симуляция ввода (`runtime_input`) проходит напрямую через внутренние `Actions` / `UIContext` движка, без управления рабочим столом Windows.
- Генерация актуального справочника компонентов и подсистем: вызовите `docs_export(format="markdown")` или `docs_export(format="json")`.
