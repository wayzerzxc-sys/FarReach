# AGENTS.md — памятка для ИИ-агентов

Рабочий корень движка: `E:\FarReach\Engine`. Build-каталог: `E:\FarReach\work\win64`. Зависимости: `E:\FarReach\work\release\_deps`.
**Перед правками** прочитайте [ARCHITECTURE.md](ARCHITECTURE.md) (карта кода, модель данных, память, техдолг) — не анализируйте заново все исходники. Для Lua/анимаций/UI/MCP используйте [docs/Lua.md](docs/Lua.md), [docs/Animation.md](docs/Animation.md), [docs/UI.md](docs/UI.md) и [docs/MCP.md](docs/MCP.md).

## Работа с играми и проектами
1. Управляйте редактором через MCP-сервер `farreach` (MCP 2.0): `editors` → `connect` (по PID нужного проекта) → `engine_info` / `capabilities` → универсальные `entity_*`, `component_*`, `system_*`, `batch`, `script_*`, `asset_*`, `runtime_*`, `viewport_query`, `diagnostics`. Вручную MCP включается в Hub.
2. Игровую логику храните в `.lua` проекта; компоненты, ссылки и параметры — в `.frproj`. Не создавайте уровни или отдельные C++-exe без запроса пользователя.
3. Останавливайте Play перед правкой данных проекта. Для hot reload правьте привязанный исходный `.lua`. Не перезаписывайте несохранённый проект и не меняйте `FPS/FPS.frproj` без задачи.
4. Собирайте игры штатным Build редактора в новую папку.

## Инварианты при изменении движка
- **ECS:** единый источник рантайм-состояния `Game` — `Scene` (`entt::registry`). `Object` — только DTO для `.frproj` и редактора (`spawnObject` / `exportObject`). Используйте `entt::entity` и GUID, не индексы массива. Удаление — через тег `PendingDestroy` → `reap()`.
- **Precision:** мировые позиции (`Transform::position`, `Object::pos`, `Camera::position`, `Draw::position`) — `glm::dvec3`; Jolt собран с `DOUBLE_PRECISION=ON`. На GPU отправляйте camera-relative `float`.
- **Vulkan / VMA:** все буферы и изображения выделяются через VMA и освобождаются отложенно по слотам (`retiredBuffers` / `retiredImages`). Не добавляйте `vkDeviceWaitIdle` в цикл кадра и не ломайте синхронизацию через `frameTimeline`.
- **Asset Cache:** загружайте модели в редакторе и плеере через `Engine::acquireAsset` / `uploadAsset` (с refcount и дедупликацией текстур).
- **Границы слоёв:** `Editor` работает с одним `Project doc` и публичным API `Engine`; не протаскивайте `src/backend.hpp` в `game/` или новые файлы `editor/`.
- **Lua / Шейдеры / Пресеты:** в `FarReachPlayer` передаётся `hotReload = false`. Поля `EnvBlock` меняйте только через `shaders/env_block.glsl` (+ `src/backend.hpp`). Встроенные пресеты лежат в `presets/*.json`.
- **Документация:** при архитектурных изменениях обновляйте `ARCHITECTURE.md` (не дублируйте детали здесь и в `README.md`). При изменении привязок Lua пересоберите `FarReachHost` (автообновление `docs/Lua.md`).
- **Git:** делайте локальные коммиты по этапам; не пушьте без явного разрешения.

## Сборка и короткие проверки
```powershell
.\build.cmd
ctest --test-dir ..\work\win64 --output-on-failure
..\work\win64\RenderTest.exe --validation
..\work\win64\MaterialTest.exe --validation
.\bin\FarReachEditor.exe FPS\FPS.frproj --smoke
```
Не запускайте длительные тесты и бенчмарки без необходимости.
