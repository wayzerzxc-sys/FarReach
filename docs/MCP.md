# FarReach MCP 2.0

Сервер `farreach` управляет открытым редактором. В проекте храните сцену и настройки в `.frproj`, а поведение — в `.lua`. Экспортированная игра работает без MCP. Протокол `2.0.0` использует stdio и файловый IPC в `%LOCALAPPDATA%\FarReach\Bridge`. Сетевые порты не открываются. Сборка с `-DFARREACH_ENABLE_MCP=OFF` отключает мост.

## Быстрый старт для ИИ-агентов

1. Вызовите `editors()` и `connect(pid=...)` для нужного окна. MCP включается в Hub или флагом `--mcp`. Вызов `connect(launch=True)` открывает новое окно.
2. Проверьте `engine_info()`, особенно `project`, `playing`, `paused`, `dirty` и `revision`. Перед правкой сцены перейдите в Edit. Учитывайте уже запущенный сеанс пользователя и не перезаписывайте несохранённый проект. Изменения живых сущностей в Play теряются при Stop, правки файлов Lua остаются на диске.
3. Запросите `capabilities()` и `system_list(detailed=True)`. Для конкретного типа используйте `schema_get(type="PhysicsBody", refresh=True)`. После смены версии или `schemaHash` заново проверьте поля и доступные действия. Поиск по Lua выполняет `script_api(query="world.find_path")`.
4. Найдите объект через `entity_find(name="NPC")`. Сверьте имя и GUID при нескольких совпадениях. В примерах `guid` — значение поля `guid` выбранного объекта из массива `items`. Дескриптор `sessionId:index:version` действует только внутри текущего сеанса Play. В Lua нужны `world.self` или результат `world.find("NPC")`.

### Карта возможностей

| Задача | Через MCP редактора | Через Lua в игре |
|---|---|---|
| Скалы, пещеры, холмы | `PhysicsBody` со статической формой Mesh или HeightField. В Play доступны `physics.raycast` и `physics.contacts` | `world.set(id, "collider", "mesh")` для статики, `world.raycast` для попадания и ID объекта |
| Навигация NPC | В Play подсистема `nav` (алиас `navigation`): `build`, `clear`, `stats`, `find_path`, `add_obstacle_cylinder`/`add_obstacle_box`/`remove_obstacle`/`clear_obstacles`/`flush_obstacles`, `add_agent`/`remove_agent`/`set_agent_target`/`stop_agent`/`agent_state`/`clear_agents` | `world.build_navmesh` → `world.find_path` → `world.follow_path` |
| Мир и стриминг | В Play подсистема `world`: `save`, `load`, `register_chunk`, `unregister_chunk`, `chunk_status`, `set_stream_focus` | `world.save_world`, `world.load_world`, `world.register_chunk` |
| Транспорт | Компонент `Vehicle` + в Play подсистема `vehicle`: `list`, `state`, `set_input`, `set_stunt`, `impulse`, `torque`, `flip` | `vehicle.*` |
| Клип, IK, сокеты, Root Motion | `Animator`, `AnimationConfig`, `SocketAttachment`, действия `animation` (`skeleton`, `play`, `stop`, `seek`, `bone_transform`, `socket_transform`, `root_delta`, `auto_map`, `bone_offset`, `clear_bone_offsets`, `deform_get`, `deform_set`, `deform_clear`) | `animation.*`, `ik.*`, `deform.*`, `on_animation_event` |
| Ragdoll | В Play подсистема `ragdoll`: `get`, `set` (плюс проверка `animation.skeleton`, `animation.auto_map`, `physics.stats`) | `world.ragdoll(id, true)` / `world.ragdoll(id, false)` |
| Мимика и импорт | `asset_import` для glTF/GLB; в Play действия `animation`: `morph_list`, `set_morph` (0-based индекс или имя, `null` снимает вес), `clear_morphs` | `animation.morph(id, 1, 0.7)` задаёт вес (1-based), `nil` снимает его |
| Камера (Play) | Подсистема `camera`: `ortho`, `dof`, `autofocus`, `world_to_screen`, `screen_to_world`, `reset_override` (камера *редактора* — отдельный инструмент `camera`) | `camera.*` |
| Диагностика кадра | `diagnostics()` возвращает `frame.cpuMs`, `frame.cpuWaitMs`, `frame.gpuMs`, VRAM, ECS и статистику физики | — |
| Звук | В Play действия `audio.play`, `audio.play_3d`, `audio.stop` | `audio.play` и `audio.play_3d` выбирают потоковое воспроизведение MP3 и Ogg Vorbis автоматически. WAV кэшируется |
| Диалоги и интерфейс | Подсистемы `story` и `ui`, проверка условий через `runtime_wait` | Сценарий и обработчики интерфейса описаны в [Lua.md](Lua.md) и [UI.md](UI.md) |
| Много NPC | `script_attach` с параметрами на каждом объекте, `script_errors` для проверки | Одна VM на `Game`, у каждого объекта свои `_ENV`, `state` и обработчики |

> **Как читать `capabilities().unsupported`.** Действия `nav`/`navigation`, `world`, `vehicle`, `ragdoll`, `camera` и `animation` (`morph_list`/`set_morph`/`clear_morphs`/`bone_offset`/`clear_bone_offsets`/`deform_*`) доступны напрямую через `system_get` и `system_invoke` в режиме Play. Запись `audio.ogg_mp3_streaming` устарела, штатные `play` и `play_3d` уже декодируют сжатый звук потоком. Проверяйте список действий отдельно от возможностей игрового API.

См. [Animation.md](Animation.md) для требований к моделям и скелетам, [Gameplay.md](Gameplay.md) для примера NPC и [Lua.md](Lua.md) для сигнатур. `script_api` ищет строки в `docs/Lua.md`, а `docs_export` описывает зарегистрированные компоненты и подсистемы.

## Архитектура и автоматическое обнаружение компонентов

- `include/Reflection.hpp` + `src/reflection.cpp` — единый `ReflectionRegistry` (C++23).
- Реестр поддерживает типы `bool`, `int`, `float`, `double`, `string`, `enum`, `vec2`, `vec3`, `dvec3`, `vec4`, `quaternion`, `color`, `asset`, `entity`, `struct`, `array`, `map`.
- Для каждого компонента регистрируются имя, стабильный `typeId` (FNV-1a), категория, описание, `schemaVersion`, поля (default, min/max, unit, enum, readOnly, editMode/playMode), зависимости, уведомления подсистем и действия.
- Встроенные компоненты (`Identity`, `Transform`, `AssetRef`, `Light`, `PhysicsBody`, `CharacterController`, `Script`, `Animator`, `AnimationConfig`, `SocketAttachment`) и подсистемы (`environment`, `physics`, `nav`/`navigation`, `world`, `vehicle`, `ragdoll`, `animation`, `camera`, `story`, `ui`, `audio`, `render`) регистрируются в `editor/mcp/ComponentRegistry.cpp`.
- В `game/game.cpp` регистрируются дополнительные компоненты, включая `MaterialOverride`, `Decal`, `WaterSurface`, `FluidEmitter` и `ParticleEmitter`. Проверяйте состав текущей сборки через `schema_list(kind="components")`. Для материала одного объекта ищите `MaterialOverride`.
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

## Как вызывать инструменты

Далее блоки `python` показывают имена MCP-инструментов и именованные аргументы в порядке вызова. Клиент передаёт аргументы каждого вызова отдельным объектом JSON. Обозначение `physics.raycast` означает `system_invoke(name="physics", action="raycast", arguments=...)`.

### Статическая коллизия и проверка лучом

Для объекта с импортированной моделью сначала прочитайте `components_list(entity=guid)`. Если `PhysicsBody` отсутствует, используйте `component_add` с теми же полями. Для существующего тела в Edit выполните следующие вызовы.

```python
schema_get(type="PhysicsBody", refresh=True)
component_set(entity=guid, type="PhysicsBody",
              properties={"type": 1, "collider": 1, "trigger": False})
component_get(entity=guid, type="PhysicsBody")
```

`type` задаёт тип тела (0 — None, 1 — Static, 2 — Dynamic, 3 — Character). `collider` выбирает форму (0 — Box, 1 — Mesh, 2 — HeightField). Две последние требуют статического тела и модели с исходной геометрией. Для навесов выбирайте Mesh. Для HeightField нужна равномерная квадратная сетка XZ с одной высотой на точку, 3–4096 отсчётов по стороне. `size` задаёт размеры коробки. Чтобы вернуться к Box, задайте `collider` равным 0 явно.

В Play подставьте точку над нужной поверхностью. `delta` — вектор от начала до конца луча. Для исключения персонажа добавьте `ignoreGuid` с его GUID.

```python
system_invoke(name="physics", action="stats")
hit = system_invoke(name="physics", action="raycast",
                    arguments={"origin": [0, 10, 0], "delta": [0, -20, 0]})
```

При попадании ответ содержит `hit=true`, `distance`, `point` и `normal`. GUID в ответе луча отсутствует. Для текущих контактов тела запросите `contacts` с аргументом `entity`.

### Анимация в Edit и Play

```python
rig = system_invoke(name="animation", action="skeleton", arguments={"entity": guid})
if rig["hasRig"] and "Walk" in rig["clips"]:
    system_invoke(name="animation", action="play",
                  arguments={"entity": guid, "clip": "Walk", "loop": True, "fade": 0.15})
```

- `skeleton` возвращает `hasRig`, `bones` и `clips`. После загрузки модели проверьте их ещё раз, если привязка скелета не завершилась. Действие `auto_map` с аргументами `{"entity": guid, "overwrite": False}` дополняет ручную разметку.
- `play` в Edit меняет документ, в Play — живой объект. `seek` принимает `time`, `stop` принимает `fade`, оба значения в секундах. Всем этим действиям нужен `entity`.
- `Animator` содержит `clip`, `loop`, `speed`, `paused` и `time`. В `AnimationConfig` находятся `rootMotion`, `boneMapping`, `ikConstraints`, `footPlacement`, `sockets`, `events` и `lod`. До замены вложенного массива прочитайте его через `component_get` и сохраните нужные элементы.
- Только в Play доступны `bone_transform` с `bone` и `socket_transform` с `socket`. Они возвращают мировую `position` и углы `rotation` в градусах. Действие `root_delta` возвращает `valid`, `translation` и `yawDegrees`.

### Игровая логика через Lua

Для нового файла и объекта без `Script` пример ниже задаёт вес первой цели мимики при старте. Замените путь и код под задачу.

```python
path = "Scripts/Expression.lua"
source = "function start() animation.morph(world.self, 1, 0.7) end"
check = script_validate(content=source)
if check["valid"]:
    script_create(path=path, content=source, overwrite=False)
    script_attach(entity=guid, path=path)
```

У сущности одна привязка `Script`. Если она уже есть, изучите `script_read` и внесите изменения через `script_patch`. Повторное объявление `start` или `update` заменит прежний обработчик. При горячей замене в редакторе вызывается `on_reload`. Простые значения `state` со строковыми ключами сохраняются, таймеры и корутины сбрасываются. В экспортированной игре горячая перезагрузка выключена.

Для группы NPC один управляющий скрипт строит NavMesh по статическим коллайдерам, кроме триггеров. Сборка синхронная, один участок до 4 млн ячеек и 2 млн входных треугольников. После изменения статических тел дождитесь физического шага, перестройте сетку и запросите новые пути. `world.find_path` возвращает пустой массив, если полного пути нет. Передавайте обновлённый индекс в `world.follow_path` на каждом `fixed_update`. Поведение NPC и выбор цели задаёт скрипт.

### Потоковый звук в Play

```python
handle = system_invoke(name="audio", action="play_3d",
                       arguments={"path": "audio/river.ogg", "position": [2, 0, 1],
                                  "volume": 0.5, "maxDist": 25, "loop": True})
```

Используйте существующий путь относительно проекта. Для MP3 и Ogg Vorbis поддерживаются один или два канала, 8–192 кГц. Нулевой дескриптор означает ошибку. После проверки остановите именно этот звук через `system_invoke(name="audio", action="stop", arguments={"handle": handle})`.

## Примеры JSON-запросов

Ниже приведён формат сообщений моста. Поле `op` используется внутри команд `batch`. Для отдельного вызова MCP выбирайте имя инструмента с подчёркиванием, например `component_set` для `component.set`, и передавайте остальные поля без `op`. Внешнему инструменту `batch` передайте `commands`, `atomic` и `dry_run`. Для пробной правки сцены используйте `atomic=True, dry_run=True` в Edit вне открытой транзакции. Автоматический откат пробного запуска действует при этих условиях. Файл `Scripts/Player.lua` из примера должен уже существовать.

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

## Автопроверка в Play Mode

Запускайте пример из Edit на тестовой сцене с управляемым персонажем. Здесь проверяется, как изменилось состояние после двух секунд движения. Блок `finally` завершает только сеанс, запущенный этим примером.

```python
if not engine_info()["playing"]:
    playback(action="play")
    try:
        playback(action="pause")
        before = runtime_state(include_snapshot=True)
        runtime_input(hold_keys=["w"], ticks=120)
        after = runtime_state(include_snapshot=True)
        delta = runtime_diff(before=before["snapshot"])
        errors = script_errors()
        frame = screenshot(mode="game", width=640, height=360)
    finally:
        playback(action="stop")
```

Сверьте `sessionId`, прирост `fixedSteps` и позиции в `snapshot.entities` по GUID. Проверьте `errorsCount`, `script_errors()` и результат на кадре. Для ragdoll дополнительно сравните `physics.characters` и `physics.dynamicBodies` до и после события. Для мимики сделайте два кадра с одинаковой камерой и временем клипа. Веса целей в `runtime_diff` не входят.

Для сценария диалога в Play можно передать `runtime_input(hold_keys=["e"], ticks=2)` и затем `runtime_wait(condition={"type":"choice_active","value":True}, max_ticks=120)`. Вызов продвигает симуляцию до условия или лимита шагов. Только при `satisfied=True` выбирайте существующий вариант через `story.select_choice` с `index`. Итоговый флаг проверяйте условием `{"type":"story_flag","key":"met_npc","equals":True}`. При тайм-ауте посмотрите `elapsedTicks` и `logs()`.

## Повторная установка MCP в Codex

Выполните команды в PowerShell из папки `Engine`.

```powershell
python -m venv ..\work\mcp-env
..\work\mcp-env\Scripts\python.exe -m pip install -r mcp\requirements.txt
codex mcp add farreach -- (Resolve-Path ..\work\mcp-env\Scripts\python.exe).Path (Resolve-Path mcp\server.py).Path
```

## Безопасность и ограничения

- Файловые операции (`script.*`, `asset.*`) строго ограничены корнем активного проекта.
- Произвольное выполнение команд ОС (PowerShell/cmd) и прямая запись в память запрещены.
- Необратимые операции (`project.save`, `build`, `asset.import`, `script.write`) явно отклоняются при `batch(commands=commands, atomic=True)`.
- Проверка синтаксиса Lua (`script_validate`) использует `luaL_loadbufferx` без исполнения кода.
- Симуляция ввода (`runtime_input`) проходит напрямую через внутренние `Actions` / `UIContext` движка, без управления рабочим столом Windows.
- Для генерации актуального справочника компонентов и подсистем вызовите `docs_export(format="markdown")` или `docs_export(format="json")`.
