# FarReach 0.6

Компактный игровой движок на C++23 и Vulkan 1.3 с редактором на Dear ImGui, ECS (EnTT), физикой Jolt (`double precision`), скриптами Lua 5.4 и локальной автоматизацией через MCP.

- [Архитектура движка](ARCHITECTURE.md) — устройство подсистем, память (VMA), Asset Cache, ECS, техдолг.
- [Анимация, Root Motion и IK](docs/Animation.md) — скелетная анимация, Bone Mapping, сокеты, события и примеры Lua.
- [Игровой UI](docs/UI.md) — универсальная система интерфейса на Lua (19 виджетов, темы, анимации, настройки).
- [Lua API](docs/Lua.md) — автогенерируемый справочник привязок.
- [Подключение MCP 2.0](docs/MCP.md) — 79 инструментов управления редактором, схем и автотестирования через ИИ-агентов.
- [Правила для агентов](AGENTS.md) — краткая памятка для ИИ.
- [Проект FPS Controller](FPS/README.md) — пример редактируемого проекта от первого лица.

## Возможности FarReach 0.6

- **Рендер и материалы (Vulkan 1.3 + VMA):** Reverse-Z, camera-relative `double` precision, `Opaque` / `Mask` (с перфорированными тенями) / `Blend` (back-to-front сортировка) / `doubleSided`, `MaterialOverride` + редактор материалов в инспекторе, 3-каскадные CSM-тени с texel snapping, `Spot`/`Point` источники (до 16 ближайших, опциональные тени), процедурный **IBL** от неба, half-res **GTAO**, проекционные **Decals**, Bloom, Auto-Exposure, Motion Blur, DoF, God Rays, Lens Flare, ACES/AgX/Filmic.
- **Мир, ECS и физика:** EnTT ECS с генерационными `entt::entity` и GUID, `vec3` non-uniform scale, Jolt Physics (`DOUBLE_PRECISION`), множественные `CharacterVirtual` (игрок + NPC с взаимными столкновениями), Mesh и HeightField для статических тел, ragdoll и поиск пути Recast/Detour.
- **Персонажи и анимации:** GPU Skinning (до 8 влияний), morph targets, несколько независимых `Skin` на одну модель, Crossfade, Root Motion (через Jolt), Two-Bone / Hand / FABRIK / Look-At / Foot Placement IK, Bone Mapping, сокеты, события, animation LOD.
- **Скрипты, сюжет, аудио и UI:** Lua 5.4 с hot reload в редакторе, сюжетные флаги/диалоги/сохранения, 3D-аудио (WAV и потоки Ogg Vorbis / MP3 через XAudio2), 19 кастомизируемых UI-виджетов с темами, layout и анимациями, асинхронная загрузка сцен.
- **Редактор и автоматизация:** docking-интерфейс (графитовая тема + мятный акцент), 3D-гизмо (Move/Rotate/Scale, Local/World, Snap), parent-child иерархия, Asset Browser с асинхронными миниатюрами и сохранением GUID, консоль, Undo/Redo, настройки редактора и **MCP 2.0** с автообнаружением компонентов (`ReflectionRegistry`).

## Требования и запуск

- Windows x64, драйвер **Vulkan 1.3** (`dynamicRendering`, `timelineSemaphore`, `multiDrawIndirect`, `drawIndirectFirstInstance`) и Visual C++ Runtime x64.
- Запускайте `bin\FarReachEditor.exe`. Редактор открывается с пустой сеткой; `bin\FarReachPlayer.exe` используется как шаблон экспорта игры.

## FarReach Hub и проекты

В левом верхнем углу нажмите **FARREACH / HUB**, чтобы создать новую игру (`Projects/<имя>` с `.frproj`, `Assets` и `Builds`), открыть существующий проект, настроить заголовок, разрешение, VSync, интервал автокопии и подключить MCP.

- **Ctrl+S** сохраняет проект. Внешние Lua и модели копируются в `Assets` с относительными путями; файлы `.frmeta` хранят GUID для поиска ресурса при переносе (перемещайте их вместе с ассетом).
- Автокопия `<имя>.frproj.autosave` создаётся в режиме редактирования (интервал по умолчанию 60 с, `0` выключает).
- В инспекторе доступны тег, числовые параметры Lua (`params.<имя>`) и флаг «Триггер» для коллайдеров.

## Редактор и игровой цикл

- Перетащите GLB/glTF в окно или вьюпорт, либо нажмите «Импорт». Панель «Ресурсы» (в стиле Unity Project: дерево каталогов, сетка/список, breadcrumbs, асинхронные миниатюры изображений, создание папок/Lua, сохранение GUID `.frmeta`) сканирует `Assets` проекта.
- Глобальные настройки неба, освещения, постобработки и пресетов вынесены во вкладку «Окружение».
- **Горячие клавиши редактора:**
  - `ПКМ + WASD / QE + Shift` — полёт камеры; колесо мыши — зум
  - `W / E / R` — инструменты Перемещение / Поворот / Масштаб (3D-гизмо, Local/World, Snap)
  - `F` — плавный фокус камеры на объекте; `Home` — сброс камеры; `G` — сетка
  - `F2` — переименование в иерархии; `Ctrl+D` — дублирование; `Delete` — удаление
  - `Ctrl+Z / Ctrl+Y` — Undo / Redo (создание, удаление, трансформации, свойства, MCP, команды)
  - `Ctrl+S / Ctrl+Shift+S` — сохранить / сохранить как; `Ctrl+B` — сборка
  - `Ctrl+P` — быстрый поиск ресурсов; `Ctrl+Shift+P` — палитра команд
  - `Shift+Space` — развернуть / свернуть вьюпорт; `` ` `` — консоль; `F5` — Play / Stop
- **F5** запускает изолированную копию мира (Play: EnTT + Jolt 60 Гц + Lua). «Пауза» и «Шаг» (1/60 с) работают во время Play; **F5** или кнопка Stop завершают Play. **F11** или **☰ → Max** запускают игру на весь экран. Повторное **F11** возвращает панели без остановки игры. **Esc** доступна игровым скриптам.
- В Play: WASD (движение), Shift (бег), Пробел (прыжок), мышь (свободный обзор от первого лица или с зажатой ПКМ от третьего), геймпад (стики, A, нажатие L3, RT).
- Типы тел: `Box Collider` (статический), `Rigidbody + Box` (динамический), `Character Controller` (`CharacterVirtual`, точка объекта у ног; `follow = 0` — вид от первого лица).
- Графические пресеты хранятся в JSON-файлах каталога `presets/` (пользовательские сохраняются в `Presets/`).

## Lua 5.4 и Hot Reload

Каждый скрипт получает своё изолированное окружение, коллбеки `start()`, `update(dt)`, `fixed_update(dt)` и `on_reload()`. Подробнее обо всех методах `entity.*` и `world.*` — в [docs/Lua.md](docs/Lua.md).

- **В редакторе (Play)** изменённые `.lua`-файлы подхватываются каждые 0,25 с игрового времени с переносом простых значений `state` (числа, строки, bool) и откатом при ошибках компиляции или `on_reload`.
- **В экспортированной игре (`Game.exe`)** файловый hot reload отключён.
- На один вызов действует лимит инструкций. Используйте доверенные проекты и скрипты.

## Экспорт Windows x64

**Build** или **Ctrl+B** экспортирует текущее состояние проекта (вне Play) в новую папку с `Game.exe`, `Data.frproj`, `Data/` и `Licenses/`. Передавайте папку целиком; Vulkan SDK и редактор для запуска игры не требуются. В сборке **F11** переключает полноэкранный режим. Для выхода нажмите **Alt+F4**.

## Консоль и автоматизация

Вкладка «Консоль» принимает команды построчно (`help` выводит список). Файл команд `.frcmd` (UTF-8, `#` — комментарий) можно запустить из CLI:

```powershell
.\bin\FarReachEditor.exe --script "C:\Projects\commands.frcmd"
```

Поддерживаются: `new`, `light`, `import`, `list`, `select`, `name`, `enabled`, `move`, `rotate`, `scale`, `spin`, `lamp`, `delete`, `body`, `box`, `lua`, `camera`, `view`, `home`, `grid`, `shadows`, `sun`, `exposure`, `preset`, `play`, `pause`, `step`, `stop`, `build`.

## Сборка и тесты

Требуются Windows x64, Visual Studio 2022 (C++23), CMake ≥ 3.24, Ninja, Git, Vulkan SDK с `glslc`.

```powershell
.\build.cmd
ctest --test-dir ..\work\win64 --output-on-failure
..\work\win64\RenderTest.exe --validation
..\work\win64\MaterialTest.exe --validation
..\work\win64\RuntimeTest.exe --validation
.\bin\FarReachEditor.exe FPS\FPS.frproj --smoke
.\bin\FarReachEditor.exe --bench
```

`build.cmd` собирает проект в `..\work\win64` в 4 потока с пониженным приоритетом (`BelowNormal`), чтобы компиляция не подвешивала систему и сеть; при наличии кэша `..\work\release\_deps` включается офлайн-режим (`FETCHCONTENT_FULLY_DISCONNECTED=ON`), а на чистом клоне CMake сам скачивает GLFW 3.4, GLM 1.0.1, EnTT 3.15.0, TinyGLTF 2.9.5, VMA 3.2.1, Dear ImGui 1.91.9b-docking, Jolt Physics 5.3.0 (`DOUBLE_PRECISION`) и Lua 5.4.8.

В `ctest` входят 7 наборов проверок: `gameplay`, `editor`, `render`, `runtime`, `material`, `animation` и `mcp`.

## Интеграция C++ API

Подключите каталог через `add_subdirectory` и слинкуйте цель `FarReach` (публичный заголовок — `include/FarReach.hpp`, подсистемы `Jobs`/`MeshStream`/`Scene` — `include/Runtime.hpp`, игровой рантайм — `include/Game.hpp`).

```cpp
std::vector<fr::Draw> draws;
for (auto& mesh : engine.acquireAsset(path))
    draws.push_back({mesh});
fr::Lighting lights;
lights.shadowRadius = 40.f;
engine.setLighting(lights);
while (engine.poll())
    engine.render(camera, draws);
for (auto& draw : draws)
    engine.release(draw.mesh);
```

- Один `fr::Engine` на процесс; все вызовы выполняются в главном потоке.
- Доступны `acquireAsset` / `uploadAsset` / `tryAcquireAsset` / `invalidateAsset`, `memoryStats()`, `setViewport()`, `setVsync()`, `waitIdle()`.
- Координаты камеры и объектов — `double` (`glm::dvec3`), камера смотрит вдоль `−Z`, вверх `+Y`, FOV задаётся по вертикали в градусах.

## Ограничения импорта и рендера

- glTF/GLB поддерживает два UV-канала, до восьми влияний на вершину, sparse-аксессоры и morph targets. Текстуры должны декодироваться в RGBA8. Обязательные расширения glTF пока не поддерживаются.
- До 16 ближайших динамических источников света (`Point`/`Spot`), до 3 каскадов CSM солнца, опциональные тени `Spot` (до 4× `512²`) и `Point` (до 2× `256²×6`), пул до 2048 материалов.
- Потоковое аудио поддерживает моно и стерео. Для HeightField нужна равномерная квадратная сетка XZ. Для пещер и навесов выбирайте Mesh.
- [Примеры настройки коллизий, навигации, ragdoll, мимики и звука](docs/Gameplay.md) и [справочник Lua](docs/Lua.md).

## Замеры

Release, GTX 1050 2GB, 1280×720, `IMMEDIATE`: `RuntimeTest --validation` после прогрева показал около **754 FPS** (`wall 1.261 ms`, `GPU 0.508 ms`, `pages 16 MiB`) на 10 000 экземплярах двух однотреугольных мешей (2 косвенные команды, 1 `vkCmdDrawIndexedIndirect`) с включённой синхронизацией `frameTimeline`, VMA и Vulkan Validation Layers. Это синтетический тест отправки геометрии без игровых систем, текстур и теней.
