# FarReach 0.6

Игровой движок на **C++23** и **Vulkan 1.3** с редактором на Dear ImGui, ECS (EnTT), физикой **Jolt** (`DOUBLE_PRECISION`), навигацией **Recast / Detour (`TileCache` + `Crowd`)**, скриптами **Lua 5.4** и локальной автоматизацией через MCP.

- [Архитектура](ARCHITECTURE.md) — слои, рендер, память (VMA), Asset Cache, BC1–BC7, ECS.
- [Анимация, Root Motion и IK](docs/Animation.md) — скиннинг, Bone Mapping, сокеты, события, примеры Lua.
- [Игровой UI](docs/UI.md) — 19 виджетов, темы, layout, анимации, настройки.
- [Геймплейные примеры](docs/Gameplay.md) — коллизии, навигация, ragdoll, мимика, звук.
- [Lua API](docs/Lua.md) — автогенерируемый справочник привязок.
- [MCP 2.0](docs/MCP.md) — локальная автоматизация редактора и автотесты через ИИ-агентов.
- [Правила для агентов](AGENTS.md) · [Пример FPS Controller](FPS/README.md)

## Что реально умеет

### Рендер и материалы (Vulkan 1.3 + VMA)
- **Reverse-Z** и camera-relative `double` precision; `Opaque` / `Mask` (с перфорированными тенями) / `Blend` (back-to-front) / `doubleSided`.
- **Оптимизации прохода:** depth-only pre-pass для `Opaque`, специализированный шейдер `world_opaque_noskin` для не-кожаной геометрии, флаги наличия карт (`metalRough`, `occlusion`, `emissive`) без лишних выборок.
- **Тени:** 3-каскадный CSM солнца (`D32_SFLOAT`, texel snapping, плавный blend между каскадами) с разделённым **статическим/динамическим кэшем** (`staticShadow` → копия → динамика поверх); до `16` ближайших `Point`/`Spot` источников, опциональные тени `Spot` (до `4× 512²`) и `Point` (до `2× 256²×6`).
- **Материалы и текстуры:** `MaterialOverride` (multi-slot + редактор в инспекторе), 2-octave Detail Normal (RNM), кожа с мягким SSS на терминаторе и тонкой просвечивающейся кромкой, встроенный C++23 **BC1–BC7** энкодер (в воркерах, дисковый кэш `%LOCALAPPDATA%\FarReach\TexCache`).
- **Окружение и пост-эффекты:** процедурные небо/атмосфера/объёмные облака/IBL, half-res **GTAO** с bilateral-размытием и **depth-aware upsample**, **MSAA 4×**, **FXAA 3.11**, Bloom (CoD:AW), Auto-Exposure, Motion Blur, Chromatic Aberration, DoF + autofocus, God Rays, Lens Flare, ACES / AgX / Filmic, проекционные **Decals**.
- **Вода, жидкости, частицы:**
  - `WaterSurface` — 5-волновые Gerstner-волны, Beer–Lambert поглощение, преломление, пена, каустики, рябь `128×128`, ленивая сетка смешивания красителей `256×256`, плавучесть в Jolt.
  - `FluidEmitter` — CPU PBF/SPH (до `4096` частиц), многовидовая плотность, экранная реконструкция струй и поверхностной плёнки, взаимодействие с водой и Jolt.
  - `ParticleEmitter` — до `16384` частиц, 6 форм спавна (вкл. `MeshSurface`), `Alpha` / `Additive` / `Distort` (рефракция по screen-space bbox активных частиц), 26 пресетов.
- **Камеры:** настоящая **orthographic** проекция, offscreen **`RenderTarget`** (вывод в `ui.image`), **Split-Screen**, `world_to_screen` / `screen_to_world`, Catmull-Rom сплайн-рельсы для катсцен, `camera.dof` / `autofocus`.

### Физика, навигация и транспорт
- **Jolt Physics 5.3 (`DOUBLE_PRECISION`):** `Box`, `Mesh`, `HeightField`, `Sphere`, `Capsule`, `Cylinder`, `ConvexHull`, `Compound`; множественные `CharacterVirtual` (игрок + NPC с взаимными столкновениями).
- **Anatomical Ragdoll:** 1-DOF `HingeConstraint` на коленях и локтях (`0°..+135°`), реальные **self-collisions**, авто-маппинг CC4/CC5 и split-pelvis ригов, безопасный выход с подъёмом по raycast.
- **Колёсный транспорт (`Vehicle`, 1–16 колёс):** `JPH::VehicleConstraint` / `WheeledVehicleController`, JSON-конфиги (`vehicle.load_json`), `vehicle.torque` (честный `AddTorque` для вилли/стоппи/сальто с инерцией), `vehicle.impulse`, `vehicle.set_stunt`, `vehicle.flip`, синхронизация визуальных колёс, инспектор.
- **Навигация (`Recast` + `DetourTileCache` + `DetourCrowd`):** тайловый навмеш с частичным ребилдом затронутых тайлов при загрузке/выгрузке чанков, динамические препятствия (cylinder/box), локальное избегание толпы.

### Анимация и процедурка
- **GPU Skinning** (до 8 влияний), несколько независимых `Skin` на одну модель, Crossfade, Root Motion (через Jolt), IK (`Two-Bone`, `Hand`, `FABRIK`, `Look-At`, `Foot Placement`), Bone Mapping, сокеты, события.
- **Процедурные деформации и морфы:** `animation.bone_offset*` (универсальные оффсеты костей, в т.ч. для мимики без морфов), GPU-деформеры мешей (`deform.*`: squash/bend/twist/taper/wave/jelly), именованные morph targets (`targetNames`, `animation.morph(id, indexOrName, weight)`).

### Скрипты, сейвы, стриминг и асинхронная загрузка
- **Lua 5.4** с изолированным окружением, hot reload в редакторе (перенос `state` с откатом при ошибке) и авто-генерацией `docs/Lua.md`.
- **Атомарные сохранения (`save_store`):** `world.slot` с ротацией бэкапов, проверкой целостности и автосейвами.
- **World Persistence & Chunk Streaming:** дельта-сейвы мира (`world.save_world` / `load_world` — GUID, tombstones, `sleep`/скорости тел, вложенный Lua `state`, `persistable`-компоненты из `ReflectionRegistry`, откат при ошибке); фоновая подгрузка/выгрузка вторичных `.frproj` чанков (`world.register_chunk` / `loadRadius` / `unloadRadius`, гистерезис, `Engine::retain(Mesh)` + LRU-кэш).
- **Фоновая загрузка сцен и ресурсов (`AssetLoader`):** воркеры декодируют glTF и сжимают BC1–BC7 вне главного потока с покадровым бюджетом аплоада (не вешает окно).
- **Аудио и UI:** WAV и потоковый MP3/Ogg Vorbis (XAudio2); 19 Lua UI-виджетов (строковые ID в `children`, `RichText`, темы, layout, анимации).

### Редактор и автоматизация
- Docking-интерфейс (Dear ImGui), Hub, 3D-гизмо (Move/Rotate/Scale, Local/World, Snap), parent-child иерархия, Undo/Redo, консоль (`.frcmd`), Asset Browser с миниатюрами и `.frmeta` GUID.
- **MCP 2.0** с автообнаружением компонентов через `ReflectionRegistry`.
- Честный профайлер `perf.*`: отдельные **`cpu_ms`** (работа CPU), **`cpu_wait_ms`** (ожидание GPU/презента) и тайминги всех GPU-проходов.

## Что ещё НЕ сделано (честные ограничения)

- **Только Windows x64:** звук завязан на **XAudio2 (`ole32`)**, диалоги редактора — на `comdlg32` / `explorer.exe`. Под Linux нужно заменить `game/audio.cpp` (например на `miniaudio`), диалоги (`NFD` / `zenity`) и нормализовать `\` в путях.
- **Освещение:** жёсткий лимит **`16`** ближайших `Point`/`Spot` ламп; нет Forward+/Clustered, SSR, Reflection Probes и GI (лайтмап/probe grid).
- **Открытый мир / рендер больших сцен:** нет редактора террейна со splatting слоёв, нет инстансинга растительности/леса и автогенерации LOD/impostors, нет Hi-Z/GPU occlusion culling. В `flushNavTiles()` треугольники пока собираются со всей сцены, дельта-сейв мира пишется одним JSON, LRU-кэш чанков фиксирован на `16` файлов.
- **Персонажи и тулинг:** нет Animation State Machine / Blend Trees / слоёвых масок (пишется в Lua), нет физики ткани/волос (XPBD), нет off-mesh links в навигации, нет таймлайна/Sequencer для катсцен, нет 3D-окклюзии/реверберации звука.
- **Сцены в редакторе:** в рантайме смена сцен (`world.load_scene`) и аддитивные чанки (`world.register_chunk`) работают, но в редакторе каждая сцена — отдельный `.frproj` (нет единого списка сцен / `Build Settings` и общих Prefabs как в Unity).
- **Мультиплеера** нет.

## Требования и запуск

- Windows x64, драйвер **Vulkan 1.3** (`dynamicRendering`, `timelineSemaphore`, `multiDrawIndirect`, `drawIndirectFirstInstance`) и Visual C++ Runtime x64.
- Редактор: `bin\FarReachEditor.exe`. Шаблон экспорта игры: `bin\FarReachPlayer.exe`.

### Основные горячие клавиши редактора
- `ПКМ + WASD / QE + Shift` — камера; колесо — зум; `F` — фокус; `Home` — сброс; `G` — сетка
- `W / E / R` — Move / Rotate / Scale; `F2` — переименовать; `Ctrl+D` — дублировать; `Delete` — удалить
- `Ctrl+Z / Ctrl+Y` — Undo / Redo; `Ctrl+S / Ctrl+Shift+S` — сохранить; `Ctrl+B` — экспорт
- `Ctrl+P` — поиск ресурсов; `Ctrl+Shift+P` — палитра команд; `` ` `` — консоль; `F5` — Play / Stop; `F11` — полный экран

В Play: `WASD`, `Shift`, `Space`, мышь, геймпад. Hot reload `.lua` работает каждые `0.25 с` только в Play (в `Game.exe` выключен).

## Экспорт и CLI

**Build** / **Ctrl+B** собирает автономную папку с `Game.exe`, `Data.frproj`, `Data/` и `Licenses/`.

```powershell
.\bin\FarReachEditor.exe --script "C:\Projects\commands.frcmd"
```

## Сборка и тесты

Требуются Windows x64, Visual Studio 2022 (C++23), CMake ≥ 3.24, Ninja, Git, Vulkan SDK (`glslc`).

```powershell
.\build.cmd
ctest --test-dir ..\work\win64 --output-on-failure
```

В `ctest` входят **19 наборов тестов**:
`gameplay`, `editor`, `render`, `runtime`, `material`, `compress`, `animation`, `procedural_anim`, `water`, `fluid`, `particles`, `vehicle`, `camera_features`, `save_store` (вкл. `tests/world.cpp`), `physics_shapes`, `async_loader`, `navigation`, `ragdoll`, `mcp`.

Проверка с Vulkan Validation Layers:
```powershell
..\work\win64\RenderTest.exe --validation
..\work\win64\CameraFeaturesTest.exe --validation
..\work\win64\ProceduralAnimTest.exe --validation
..\work\win64\AsyncLoaderTest.exe --validation
..\work\win64\WaterTest.exe --validation
..\work\win64\FluidTest.exe --validation
```

## Интеграция C++ API

Подключите каталог через `add_subdirectory` и слинкуйте `FarReach` (`include/FarReach.hpp`, `include/Runtime.hpp`, `include/Game.hpp`, `include/Vehicle.hpp`, `include/AssetLoader.hpp`).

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

## Реальные замеры (GTX 1050 2GB)

- **Реальная игровая сцена (`Vetrodolsk_Test`, `1600×899`, `IMMEDIATE`, MSAA 4×, 3× CSM 2048², GTAO, Bloom, GodRays, FXAA, Motion Blur, CA, ~874k tris в ассетах):** после оптимизаций `depth pre-pass` + `world_opaque_noskin` + флаги карт + правки `post.frag` — **~59–60 FPS** (`GPU ~15.7–16.0 ms`, честный `CPU ~0.9–1.0 ms`, VRAM `~888 / 1871 MB`). Главное оставшееся узкое место — `Объекты (PBR)` (`~6.9–7.8 ms`) и `Тени CSM` (`~4.1 ms`, в т.ч. из-за `vkCmdCopyImage` `staticShadow → shadow` ~100 MB/кадр и `doubleSided`-геометрии).
- **Синтетика (`RuntimeTest --validation`, `1280×720`, `IMMEDIATE`, 10 000 инстансов простых мешей, без теней/текстур/игровых систем):** ~**754 FPS** (`wall 1.26 ms`, `GPU 0.51 ms`).
