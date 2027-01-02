# Архитектура FarReach 0.6

Технический справочник по устройству движка после рефакторинга (EnTT ECS, VMA, Asset Cache, double precision, timeline semaphore, JSON-пресеты и общий `env_block.glsl`).

Пользовательская инструкция и быстрый старт — в [README.md](README.md).
Краткая памятка для ИИ-агентов — в [AGENTS.md](AGENTS.md).
Справочники API — в [docs/Lua.md](docs/Lua.md), [docs/Animation.md](docs/Animation.md), [docs/UI.md](docs/UI.md) и [docs/MCP.md](docs/MCP.md).

---

## 1. Подсистемы и зависимости

```mermaid
flowchart TD
    subgraph Public["Публичный API (include/)"]
        FR["FarReach.hpp (Engine, Environment, Lighting, Draw, Asset Cache)"]
        RT["Runtime.hpp (Jobs, MeshStream, Scene + EnTT)"]
        GM["Game.hpp (ECS-компоненты, Object DTO, Project, Game, Input)"]
    end

    subgraph Core["FarReach STATIC (src/)"]
        DEV["device.cpp, memory.cpp (VMA), swapchain.cpp, renderer.cpp"]
        MAT["materials.cpp, lighting.cpp, visibility.cpp, gltf.cpp"]
        SYS["jobs.cpp, scene.cpp, graph.hpp, backend.hpp"]
    end

    subgraph GameLib["FarReachGame STATIC (game/)"]
        GRT["game.cpp, physics.cpp (Jolt DP), scripts.cpp (Lua), world_api.cpp"]
        GIO["project.cpp (.frproj, .frmeta, exportGame, presets)"]
        INP["input.cpp"]
    end

    subgraph Apps["Исполняемые цели"]
        ED["FarReachEditor.exe (src/main.cpp + editor/*.cpp + ImGui)"]
        PL["FarReachPlayer.exe (game/player.cpp)"]
        TST["RenderTest, MaterialTest, RuntimeTest, GameTest"]
    end

    MCP["mcp/server.py"]

    Core --> FR
    Core --> RT
    GameLib --> GM
    GameLib --> FR
    ED --> GameLib
    ED --> RT
    ED -.->|"friend class Editor (init/shutdown ImGui Vulkan)"| DEV
    PL --> GameLib
    TST --> FR
    TST --> RT
    TST --> GM
    MCP -->|"файлы в %LOCALAPPDATA%/FarReach/Bridge"| ED
```

### Границы слоёв
- **`FarReach` (`src/`)**: Vulkan 1.3, VMA, GLFW-окно, рендер-пайплайн, загрузка/кэш glTF и текстур, visibility/occlusion, `Jobs`, `MeshStream`, `Scene`. Не зависит от Jolt, Lua и ImGui.
- **`FarReachGame` (`game/`)**: EnTT-рантайм `Game`, физика Jolt (`DOUBLE_PRECISION`), Lua 5.4, ввод (`input.cpp`, без зависимости от Vulkan/VMA/`backend.hpp`), сериализация `.frproj` и экспорт игры.
- **`FarReachHost` / `FarReachEditor.exe` (`editor/` + `src/main.cpp`)**: Dear ImGui, Hub, редакторские операции, асинхронный импорт, Play/Stop, консоль `.frcmd`, файловый MCP-мост.
- **`FarReachPlayer.exe` (`game/player.cpp`)**: минимальный standalone-рантайм (`acquireAsset`, `hotReload = false`).

Единственное оставшееся прямое обращение к внутренностям `Engine::Impl` — `friend class Editor` в [include/FarReach.hpp](include/FarReach.hpp), необходимое в [editor/editor.cpp](editor/editor.cpp) для инициализации и завершения `ImGui_ImplVulkan`.

---

## 2. Структура каталогов

```text
E:\FarReach\Engine\
├── CMakeLists.txt          # FarReach, шейдеры (glslc -Ishaders), FarReachHost, Player, CTest
├── build.cmd               # Сборка проекта в ..\work\win64
├── include/
│   ├── FarReach.hpp        # Engine, Config, Frame, Camera, Draw, Material, Environment, Lighting
│   ├── Runtime.hpp         # Jobs, MeshStream, Pose, Model, Cluster, Member, Scene (entt::registry)
│   └── Game.hpp            # ECS-компоненты, Object (DTO), Project, StylePreset, Game, Input
├── src/
│   ├── backend.hpp         # Внутренние Vulkan/VMA-структуры, Slot, EnvBlock, Engine::Impl
│   ├── device.cpp          # VkInstance/Device (Vulkan 1.3, timeline semaphore), VMA, pool, slots
│   ├── memory.cpp          # VMA-буферы, persistent map, пулы геометрии 16 МиБ, staging, retired
│   ├── swapchain.cpp       # Swapchain, render targets, graphics/post pipelines
│   ├── renderer.cpp        # Проходы кадра, timeline sync, adaptPass, public API Engine
│   ├── lighting.cpp        # LightBlock/EnvBlock upload, shadow pass, camera basis/reprojection
│   ├── materials.cpp       # Descriptor pools, Surface/GpuImage cache, FNV-1a dedup, mipmaps
│   ├── visibility.cpp      # Double-precision delta/LOD, frustum, 80×45 software occluder, MDI
│   ├── visibility.hpp      # Структуры Geometry (refs, assetKey), Batch, Visibility
│   ├── gltf.cpp            # loadGltf/loadTexture + потокобезопасный single-flight кэш
│   ├── jobs.cpp            # Пул потоков Jobs (std::jthread) и MeshStream
│   ├── scene.cpp           # Scene::extract() для Pose/Model/Cluster/Member (HLOD)
│   ├── graph.hpp           # Статический порядок проходов кадра (RenderGraph)
│   └── main.cpp            # Точка входа (--bench или fr::runEditor)
├── game/
│   ├── CMakeLists.txt      # Jolt 5.3.0 (DOUBLE_PRECISION ON), Lua 5.4.8, FarReachGame
│   ├── internal.hpp        # Motion, Physics, ScriptContext, Scripts
│   ├── game.cpp            # spawnObject/exportObject, submitWorld, Game::Impl, reap(), пресеты
│   ├── physics.cpp         # Jolt PhysicsSystem (RVec3/double), CharacterVirtual, raycast, контакты
│   ├── scripts.cpp         # Lua 5.4 VM, sandbox, hot reload (переключаемый), rollback, state
│   ├── world_api.cpp       # Привязки world.* (spawn/destroy/find/get/set/raycast/send/slot/player)
│   ├── animation_api.cpp   # Привязки animation.* и ik.*
│   ├── story_api.cpp       # Сюжетные флаги, диалоги, сохранения, загрузка сцен
│   ├── audio.cpp / .hpp    # XAudio2, WAV, потоки MP3 и Ogg Vorbis
│   ├── hud_draw.cpp / .hpp # Legacy HUD-отрисовка
│   ├── ui_*.cpp / .hpp     # Игровой UI: types, style, context, layout, input, render, lua_{helpers,style,widgets,settings,game}
│   ├── reflect_json.hpp    # JSON-сериализация для ReflectionRegistry extensions
│   ├── project.cpp         # JSON .frproj, .frmeta GUID, bundleModel, exportGame, loadStylePresets
│   ├── input.cpp           # Клавиатура/мышь/геймпад через публичный Engine::nativeWindow()
│   └── player.cpp          # Точка входа standalone-игры (FarReachPlayer.exe)
├── editor/
│   ├── CMakeLists.txt      # Dear ImGui v1.91.9b-docking, EditorUI, comdlg32, shell32
│   ├── editor.hpp          # Editor (Project doc, PlaySession, dirty, modular states)
│   ├── editor.cpp          # Жизненный цикл, FrameLimiter (focus/bg FPS), ImGui docking, fly-камера
│   ├── panels.cpp          # Оркестратор панелей и горячих клавиш
│   ├── commands.cpp        # createObject/deleteObject/duplicate/focus/undo/redo, import, CLI
│   ├── game_tools.cpp      # openProject, save/saveAs, build, pickScript, updateGame
│   ├── hub.cpp             # FarReach Hub, createProject, persist, autosave, recent.txt
│   ├── bridge.cpp          # Тонкий адаптер Editor <-> mcp::Dispatcher (FARREACH_ENABLE_MCP)
│   ├── mcp/                # Модульный MCP 2.0: Protocol, ComponentRegistry, Dispatcher, Transactions, *Tools
│   ├── ui/                 # Theme (акцент/UI Scale/шрифты), Icons (векторные), Widgets, Dockspace
│   ├── tools/              # EditorPrefs, Selection (multi/hide/lock/pin), UndoHistory, Picking, Gizmos (+ViewCube)
│   └── panels/             # Toolbar, HierarchyPanel, InspectorPanel, MaterialInspector, AnimationInspector, EnvironmentPanel, ViewportPanel, AssetBrowserPanel, ConsolePanel, PreferencesPanel, QuickOverlays
├── shaders/
│   ├── env_block.glsl      # Общий UBO EnvBlock для world/grid/post/decal
│   ├── world.vert / .frag  # PBR (GGX), CSM+Spot+Point тени, IBL, alpha Mask/Blend, 2-octave Detail Normal (RNM), cofactor normal matrix
│   ├── shadow_mask.frag    # Перфорированные тени для alphaMode == Mask
│   ├── ibl.frag            # Процедурный sky env cubemap, irradiance, GGX prefilter, BRDF LUT
│   ├── shafts.frag         # Солнечные лучи в 1/4 ширины и высоты, 64 пробы, фильтрация в post.frag
│   ├── ao.frag             # Half-res GTAO + separable bilateral depth-aware blur
│   ├── decal.vert / .frag  # Screen-space проекционные декали поверх непрозрачной геометрии
│   ├── grid.vert / .frag   # Процедурное небо, облака, космос, горы, пол и сетка (после opaque с depth test)
│   ├── post.vert           # Полноэкранный треугольник
│   ├── bloom.frag          # 5-уровневый CoD:AW downsample / tent upsample
│   ├── adapt.frag          # Лог-яркость 16×16 + экспоненциальная адаптация глаз
│   └── post.frag           # Motion blur, CA, DoF, FXAA-like blur, sharpen, rays, flare, tonemap
├── presets/                # Встроенные графические пресеты (01.json–10.json)
├── mcp/                    # server.py, transport.py, schemas.py, tools/ (MCP 2.0 FastMCP stdio)
├── resources/              # farreach.ico и farreach.rc (Win32 иконка Editor/Player)
├── docs/                   # generate.py, Lua.md (автогенерация), Animation.md, UI.md, MCP.md
├── tests/                  # render.cpp, material.cpp, runtime.cpp, game.cpp, animation.cpp, mcp.cpp
├── licenses/               # Лицензии сторонних библиотек (включая VMA.txt)
├── FPS/                    # Редактируемый шаблон FPS Controller
└── Projects/               # Пользовательские проекты и recent.txt
```

---

## 3. Где искать конкретную функциональность

| Задача | Файлы |
|---|---|
| Инициализация Vulkan, VMA, timeline semaphore | [src/device.cpp](src/device.cpp), [src/backend.hpp](src/backend.hpp) |
| Буферы, staging, пулы геометрии 16 МиБ, отложенное освобождение | [src/memory.cpp](src/memory.cpp), [src/renderer.cpp](src/renderer.cpp) |
| Swapchain, ресайз, создание графических/пост-пайплайнов | [src/swapchain.cpp](src/swapchain.cpp) |
| Проходы кадра, `bloomPass`, `adaptPass`, `shaftsPass`, `postPass`, публичные методы `Engine` | [src/renderer.cpp](src/renderer.cpp) |
| Текстуры, мипмапы, FNV-1a дедупликация, пул дескрипторов материалов | [src/materials.cpp](src/materials.cpp) |
| Загрузка glTF/GLB/PNG и single-flight файловый кэш | [src/gltf.cpp](src/gltf.cpp) |
| Отсечение, LOD, 80×45 occlusion mask, группировка MDI | [src/visibility.cpp](src/visibility.cpp) |
| Освещение, матрица тени солнца, упаковка `EnvBlock` | [src/lighting.cpp](src/lighting.cpp), [shaders/env_block.glsl](shaders/env_block.glsl) |
| ECS-компоненты и `Game` / `submitWorld` / `reap()` | [include/Game.hpp](include/Game.hpp), [game/game.cpp](game/game.cpp) |
| Физика Jolt (`RVec3`, `CharacterVirtual`, `ray`, контакты) | [game/physics.cpp](game/physics.cpp) |
| Жизненный цикл Lua VM, sandbox, hot reload, перенос `state` | [game/scripts.cpp](game/scripts.cpp) |
| Lua API `world.*` (`spawn`, `destroy`, `get`, `set`, `raycast`, `slot`) | [game/world_api.cpp](game/world_api.cpp) |
| Lua API `perf.*`, `system.*`, `env.*`, `light.*` (профайлер GPU-проходов, безопасные системные утилиты, окружение и свет) | [game/perf_api.cpp](game/perf_api.cpp), [game/system_api.cpp](game/system_api.cpp), [game/env_api.cpp](game/env_api.cpp) |
| Универсальная система игрового UI (темы, layout, 19 виджетов, анимации, ввод, рендер) | [game/ui_types.hpp](game/ui_types.hpp), [game/ui_style.cpp](game/ui_style.cpp), [game/ui_context.cpp](game/ui_context.cpp), [game/ui_layout.cpp](game/ui_layout.cpp), [game/ui_input.cpp](game/ui_input.cpp), [game/ui_lua_internal.hpp](game/ui_lua_internal.hpp), [game/ui_lua_helpers.cpp](game/ui_lua_helpers.cpp), [game/ui_lua_style.cpp](game/ui_lua_style.cpp), [game/ui_lua_widgets.cpp](game/ui_lua_widgets.cpp), [game/ui_lua_settings.cpp](game/ui_lua_settings.cpp), [game/ui_lua_game.cpp](game/ui_lua_game.cpp), [game/ui_render.cpp](game/ui_render.cpp) |
| Справочник игрового UI и примеры Lua | [docs/UI.md](docs/UI.md) |
| Сериализация `.frproj`, `.frmeta` GUID, `exportGame`, пресеты | [game/project.cpp](game/project.cpp), [presets/](presets/) |
| Единое состояние редактора, Play/Stop, асинхронный импорт | [editor/editor.hpp](editor/editor.hpp), [editor/commands.cpp](editor/commands.cpp), [editor/game_tools.cpp](editor/game_tools.cpp) |
| UI-панели редактора, инспектор, докинг, гизмо, undo/redo | [editor/panels/](editor/panels/), [editor/ui/](editor/ui/), [editor/tools/](editor/tools/), [editor/panels.cpp](editor/panels.cpp) |
| MCP 2.0 инструменты, ReflectionRegistry и файловый мост | [include/Reflection.hpp](include/Reflection.hpp), [src/reflection.cpp](src/reflection.cpp), [editor/mcp/](editor/mcp/), [editor/bridge.cpp](editor/bridge.cpp), [mcp/](mcp/) |

---

## 4. Модель данных: EnTT ECS и точность координат

### Единый источник состояния в рантайме
В `Game` (`game/game.cpp`) состоянием мира владеет **`Scene` (`entt::registry`)**. `Object` в [include/Game.hpp](include/Game.hpp) сохранён **только как плоский DTO** для сериализации `.frproj`, передачи в `Game` и хранения редактируемого документа `Editor::doc`.

Компоненты сущности:
- **`Identity`**: `name`, `tag`, `guid`, `enabled`.
- **`Transform`**: `glm::dvec3 position` (double), `glm::vec3 angles` (град.), `glm::vec3 scale` (non-uniform), `float spin`.
- **`AssetRef`**: `source` (путь) и `std::vector<Mesh>`.
- **`MaterialOverride`** *(ReflectionRegistry extension)*: переопределение цвета, opacity, metallic, roughness, emission, normalScale, occlusionStrength, `alphaMode`, `alphaCutoff`, `doubleSided`, `uvScale`, `uvOffset`, Detail Normal (`detailNormal`, `detailTiling`, `detailStrength`, `detailFadeDistance`, `detailNormalAttenuation`, `detailRoughness`, `detailAlbedo`), multi-slot `slots` и путей к текстурам без дублирования мешей в VRAM.
- **`Decal`** *(ReflectionRegistry extension)*: проекционный бокс (`size`, `texture`, `normal`, `color`, `opacity`, `roughness`, `normalStrength`, `fadeDistance`, `layer`).
- **`WaterSurface`** *(ReflectionRegistry extension)*: водная поверхность (`src/water.cpp`, `src/water_render.cpp`, `shaders/water.vert/frag`, `game/water_api.cpp`, `editor/panels/WaterInspector.cpp`) — 5-волновые Gerstner-волны (общая CPU/GPU математика), Beer–Lambert поглощение глубины, преломление (с копией `hdrTarget` → `refractColor` и lazy-аллокацией при наличии воды или плёнки на полу), береговая и гребневая пена, каустики, IBL-отражения, тени CSM, CPU-сетка ряби 128×128 (целочисленное смещение по миру, 64 КиБ VRAM), ленивая сетка смешивания красителей `WaterDyeGrid` 256×256 (0 байт до первого `addDye`, два CPU-буфера RGBA32F, текстура RGBA16F 512 КиБ). Перенос в плоскости XZ сочетает течение с двумя поперечными сдвигами переменной скорости, имитирующими вихри. Консервативная реконструкция с ограничителем minmod сохраняет тонкие пряди при диффузии и выцветании. Шейдер интегрирует поглощение по лучу с экспоненциальным убыванием концентрации по глубине. Также поддерживаются пигментное смешивание, плавучесть Jolt для `Rigidbody` и `CharacterVirtual`, Lua API `water.*` и авто-экспонирование через MCP 2.0.
- **`FluidEmitter`** *(ReflectionRegistry extension)*: CPU multi-species PBF/SPH симулятор жидкости (`include/Fluid.hpp`, `src/fluid.cpp`, `src/fluid_render.cpp`, `shaders/fluid.vert/frag`, `game/fluid_api.cpp`, `editor/panels/FluidInspector.cpp`) — заранее выделенный пул до 4096 частиц и рабочие массивы решателя, double-precision якорь, spatial hash grid, Poly6/Spiky/`s_corr`, XSPH-вязкость, многовидовая плавучесть по плотности, параллелизация через `Jobs` (при ≥256 частицах), прямые коллизии Jolt (`CollideShape`), взаимодействие с `WaterSurface` (вторичные брызги, рябь, окраска `WaterDyeGrid` по направлению удара, плавучесть/растворение), экранная реконструкция свободной поверхности. В режиме `Stream` узкое сопло выпускает порции с учётом времени рождения внутри шага и поступательной скорости источника. Для радиуса струи r₀ = min(radius, particleRadius) объём одной порции равен πr₀²·speed/rate. Во время свободного полёта сечение меняется по закону непрерывности потока. Для широкого сопла это приближение распределяет порции по апертуре. `Spray`, `Rain` и явный `burst` сохраняют дискретный выброс. Для летящих частиц `fluid_front.frag` записывает ближайшую Reverse-Z глубину (D32), `fluid_mass.frag` суммирует оптическую толщину и цвет переднего слоя (RGBA16F), `fluid_resolve.frag` восстанавливает нормали взвешенной аппроксимацией глубины и вычисляет преломление, поглощение, Fresnel, IBL и GGX. Эти две текстуры занимают 12 байт на пиксель, создаются при первом рендере капель и освобождаются при пересоздании целей рендера. При контакте с горизонтальной опорой частицы образуют общую плёнку. Рендерер группирует их по участкам 40 × 40 см и передаёт списки соседей через SSBO текущего слота. `fluid.frag` вычисляет контур, нормаль и оптическую толщину по сумме вкладов частиц. Экранные отражения и преломление используют общую с водой текстуру `refractColor`. Перед отрисовкой струй `snapshotRefraction` обновляет её с учётом уже нарисованных воды и плёнки. Lua API `fluid.*` и авто-экспонирование через MCP 2.0.
- **`ParticleEmitter`** *(ReflectionRegistry extension)*: универсальная система частиц ParticleSystem V1 (`include/Particles.hpp`, `src/particles.cpp`, `src/particles_render.cpp`, `shaders/particle.vert/frag`, `game/particles_api.cpp`, `editor/panels/ParticleInspector.cpp`) — преаллоцированный пул до 16384 частиц с `double`-якорем, 6 форм спавна (`Point`/`Sphere`/`Box`/`Cone`/`Circle`/`MeshSurface` — сэмплирование треугольников по площади с box-отбором, фильтром `AlphaMask` листва / `Opaque` ветки, авто-поиском меша, нормальным отступом/скоростью и прогрессивным распространением огня `ignitionSpreadSpeed`), prewarm/burst/duration/wind/curl-турбулентность/коллизии с полом и опционально Jolt, 3-точечные кривые цвета и размера, компактный 80B `std430` `ParticleInstance` SSBO (готов для будущего compute `particle_sim.comp`), 3 режима рендера (`Alpha` с сортировкой сзади-вперёд + освещением и forward-scattering silver lining, `Additive` с HDR-эмиссией для bloom, `Distort` для рефракции теплового марева и ударных волн с depth guard), 13 процедурных форм + опциональные пользовательские текстуры/flipbook, 26 встроенных пресетов, Lua API `particles.*` (включая одноразовые эффекты `particles.spawn` / `particles.effect` без сущности) и авто-экспонирование через MCP 2.0.
  В режиме редактирования выбранный процедурный эмиттер использует отдельный экземпляр `ParticleSystem` в `Editor::run`. Он не изменяет ECS и отключается при запуске Play. Для текстур, MeshSurface и коллизий Jolt используется Play. Пользовательские пресеты в `%LOCALAPPDATA%/FarReach/ParticlePresets` сохраняют карту компонента в формате проекта, с высотой пола относительно объекта. При применении в сцену записывается независимая копия компонента. Процедурный дождь при контакте с плоскостью пола переиспользует часть капель для коротких колец.
- **`Vehicle`** *(ReflectionRegistry extension)*: универсальный колёсный транспорт (1–16 колёс: от моноколеса, гироскутера и велосипеда до авто и грузовиков) на базе `JPH::VehicleConstraint` + `JPH::WheeledVehicleController` (`include/Vehicle.hpp`, `game/physics.cpp`, `game/vehicle_api.cpp`, `editor/panels/VehicleInspector.cpp`, `editor/panels/ViewportPanel.cpp`) — автоматическое создание динамического корпуса со смещённым центром масс (`OffsetCenterOfMassShape` + `RotatedTranslatedShape`), цилиндрический каст колёс (`VehicleCollisionTesterCastCylinder`), поштучная настройка каждого колеса (позиция, радиус, подвеска, поворот, ведущее/ручник, сцепление, привязка `visualEntity`), произвольные передаточные числа КПП, опциональный момент поворота на месте (`yawTorque`), осевые стабилизаторы (`VehicleAntiRollBar`), встроенное управление игрока (`playerControlled` + `autoCamera`), брызги в `WaterSurface`, 3D-гизмо во вьюпорте, Lua API `vehicle.*` (включая `vehicle.config` с таблицей `wheels` и загрузку конфигурации из JSON через `vehicle.load_json`) и авто-экспонирование через MCP 2.0. Без захардкоженных пресетов.
- **`Light`**: `color`, `power`, `radius`, `type` (`Point`/`Spot`), `innerCone`, `outerCone`, `castShadows`.
- **`PhysicsBody`**: `type` (`None`/`Static`/`Dynamic`/`Character`), `size`, `offset`, `mass`, `trigger`, `collider` (Box по умолчанию, Mesh или HeightField для Static).
- **`Character`**: `speed`, `jump`, `height`, `width`, `follow`.
- **`Script`**: `path`, `parameters` (`map<string, double>`).
- **`Motion`** *(внутренний, `game/internal.hpp`)*: состояние скорости, импульсов, контактов, почтового ящика сообщений, `grounded`, флагов `teleport`/`rebuild`/`velocityChanged`.
- **`PendingDestroy`** *(тег)*: маркер отложенного удаления до `Game::Impl::reap()`.

### Идентификация сущностей
- В рантайме и физике используется **`entt::entity` (с поколениями)** — удаление и переиспользование слота не приводит к обращению к чужому объекту.
- Для сохранения и перекрёстных ссылок между сессиями используется **GUID** (`Game::findByGuid`).
- Lua использует `world.self` и числовые дескрипторы, отображаемые на `entt::entity` (`id_cast`).

### Двойная точность (Double Precision)
- Мировые позиции (`Camera::position`, `Draw::position`, `PointLight::position`, `Pose::position`, `Transform::position`, `Object::pos`) хранятся в **`glm::dvec3`**.
- Jolt собран с `DOUBLE_PRECISION=ON` ([game/CMakeLists.txt](game/CMakeLists.txt)), внутри `physics.cpp` используются `JPH::RVec3`.
- В [src/visibility.cpp](src/visibility.cpp) вычисление `delta = position - cam.position`, дистанций LOD и `shadowRadius` выполняется в `double`, после чего на GPU отправляются camera-relative `float`-матрицы.

---

### Скелетная анимация, Root Motion и IK

Подробное руководство и примеры Lua — в [docs/Animation.md](docs/Animation.md).

- `src/gltf_rig.cpp` читает иерархию узлов (с сохранением имён костей и построением индексов `nodeByName`/`clipByName`), обратные матрицы привязки и TRS-клипы STEP, LINEAR и CUBICSPLINE. Меши одного скина разделяют неизменяемые данные через `Skin`.
- `Animator` хранит независимое время, переход Crossfade и монотонные счётчики `playSerial`/`seekSerial` для защиты от телепортации.
- Новые модули ядра (`include/` + `src/`): `BoneMapping`, `RootMotion`, `AnimationEvents`, `Sockets`, `IK` (`ik_two_bone.cpp`, `ik_fabrik.cpp`, `ik_look_at.cpp`, `ik_foot_placement.cpp`) и оркестратор `AnimationSystem`.
- ECS разделяет сериализуемую конфигурацию `AnimationConfig` (DTO `Object::animConfig`), состояние воспроизведения `Animator` и рантайм-буферы `AnimationRuntime` (с кэшированными индексами костей, scratch-стеками и палитрой `skinPalette`).
- В `Game` расчёт игровой позы вынесен из рендера:
  1. На каждом fixed step (`1/60` с): `AnimationSystem::updatePoseAndRootMotion` → события `on_animation_event` → применение `ApplyToTransform` или передача дельты в `Motion` для `JPH::CharacterVirtual` (`physics.cpp`).
  2. После физики: `AnimationSystem::finalizePoseAndIK` (детерминированный порядок: Foot Placement с Jolt `rayFull` → Two-Bone/Hand → FABRIK → Look-At) → двойная точность `Sockets` и синхронизация `SocketAttachment` → независимые палитры для каждого `Skin`.
  3. Для кадра `RenderMotion` интерполирует положение и поворот персонажей и динамических тел с долей оставшегося шага. `Transform` остаётся физическим. Телепорт сбрасывает историю. До IK смешиваются две исходные локальные позы, чтобы результат IK не накапливался между шагами.
  4. После IK камера в Lua может читать `entity.render_position()` в `late_update(dt)`. Обычный `entity.position()` возвращает физические координаты. При явном `tickFixed` показывается точная конечная поза.
- `Engine::skin(Mesh)` и `Draw::skinPalette` + `Draw::paletteSkin` — `AnimationRuntime` хранит независимые палитры для каждого уникального `Skin` модели (по точному указателю `Skin*`, а не по количеству костей), вычисляя общую позу `Rig` один раз на сущность и переиспользуя её во всех мешах, камерах и shadow pass.
- В `Game` реализована автоматическая событийная привязка и освобождение скелетов через сигналы EnTT (`on_construct<AssetRef>`, `on_update<AssetRef>`, `on_destroy<AssetRef>`) и очередь `dirtyAssetQueue` (без сканирования всего мира каждый кадр и без сброса анимации существующих персонажей). `Game::bindEngine(engine)` регистрирует `Engine::skin(Mesh)` как `SkinResolver` в редакторе, плеере и при смене сцен.
- `game/physics.cpp` поддерживает произвольное число независимых `JPH::CharacterVirtual` (один общий `PhysicsSystem` + `JPH::CharacterVsCharacterCollisionSimple`). Управляемый игрок (`playerEntity`) отделён от NPC: только игрок получает пользовательский ввод и привязку камеры, NPC управляются через Lua (`entity.move_character`) и Root Motion. Переключение игрока доступно через `world.set_player(id)` / `world.player()`.
- Lua API расширен в `game/animation_api.cpp` (таблицы `animation.*` и `ik.*`, справочник генерируется в `docs/Lua.md`).
- Редактор: секция `editor/panels/AnimationInspector.cpp`, отладочные оверлеи (`showSkeleton`, `showBoneNames`, `showIKTargets`, `showFootRays`, `showRootMotionPath`) в `Picking.cpp` и перетаскивание выбранной IK-цели штатным Gizmo (`GizmoState::selectedIkIndex`).

### Этап 1 — материалы и рендеринг (оптимизировано под GTX 1050 2GB)
- **Non-uniform Scale (`vec3`)**: в `Transform`, `Object`, `Pose`, `Draw`, `Visibility`, `Physics` (для `CharacterVirtual` радиус = `max(x, z)`, высота = `y`), `Gizmos`, `InspectorPanel` (RGB X/Y/Z + `linkScale`), `world_api.cpp`, `ReflectionRegistry` и `.frproj` (обратная совместимость при чтении скаляра и массива `[x, y, z]`). В `world.vert` нормали трансформируются через cofactor-матрицу (для корректных нормалей при неравномерном масштабе и GPU skinning).
- **Alpha Mode (`Opaque` / `Mask` / `Blend`) и `doubleSided`**: `gltf.cpp` принимает `OPAQUE`/`MASK`/`BLEND` и не дублирует геометрию для `doubleSided` (`VK_CULL_MODE_NONE` + переворот нормали по `gl_FrontFacing`). `Mask` использует `discard` в основном и shadow pass (`shadow_mask.frag`). `Blend` рендерится отдельным проходом после непрозрачной геометрии с сортировкой back-to-front в `double`.
- **Material Instances (`MaterialOverride`)**: переопределения материалов на сущность/слот без дублирования мешей, с редактором `editor/panels/MaterialInspector.cpp` (включая drag-and-drop PNG/JPG), Undo/Redo, `.frproj`, автоэкспортом текстур в `exportGame` и доступом через MCP 2.0.
- Для статичной геометрии при загрузке вычисляется локальный AABB. Видимость проверяется по плоскостям камеры и отдельно для каждого слоя теней. Скелетные меши сохраняют консервативную проверку по радиусу позы. Непрозрачные поверхности используют вариант `world.frag` с ранним тестом глубины, а маски сохраняют расчёт покрытия MSAA.
- Все слои теней используют общий массив инстансов с отдельными диапазонами MDI. В каждом слоте кадра `ShadowSnapshot` хранит проекции, кости и параметры объектов. После ожидания fence карты теней можно повторно читать при совпадении этих данных. Замена изображений сбрасывает снимок.
- **Объёмные облака**. В `src/materials.cpp` при инициализации IBL загружается периодическая текстура шума 64³ RGBA8 (1 МиБ, set 0, binding 9). Шейдер `shaders/clouds.glsl` интегрирует плотность и освещение вдоль луча в сферическом слое с учётом положения камеры и ветра. Для неба используется до 16 шагов с переменным интервалом в мировых координатах, для отражений пола до 6. При нулевом покрытии расчёт облаков пропускается. Рассеяние света в чистой атмосфере для неба и IBL описано в `shaders/atmosphere.glsl`. Облачный слой в карту IBL не запекается.
- **Освещение и тени**: 3-каскадные CSM для солнца (`D32_SFLOAT` `2D_ARRAY`, practical split, texel snapping, плавный blend между каскадами; настраиваемые `shadowCascades` и `shadowResolution`), `Spot` и `Point` источники с сортировкой ближайших 16 к камере, опциональными тенями (`Spot` — до 4 слотов `512²`, `Point` — до 2 кубмап-атласов `256²×6`; при выключенных тенях проходы пропускаются).
- **Процедурный IBL и half-res GTAO**: `ibl.frag` генерирует `envCube` (`64²`), `irradianceCube` (`16²`), `prefilterCube` (`64²`, 5 мипов) и `brdfLut` (`128²` RG16F — единожды при старте, всего ~0.5 МиБ VRAM); кубмапы пересчитываются только по `iblDirty`. `ao.frag` реализует half-res GTAO + bilateral depth-aware blur (полный skip при `!aoEnabled || aoIntensity == 0`), умножая только долю ambient/IBL, сохранённую в `hdrTarget.a`.
- **Проекционные декали (`Decal`)**: forward HDR screen-space projection после непрозрачной геометрии (перед прозрачными объектами), camera-relative восстановление позиции из `depthTarget`, wireframe-бокс в `ViewportPanel`, автоэкспорт текстур в `exportGame`, полный skip при отсутствии декалей.
- **GPU-профилирование.** В `perf.passes()` поле `opaque_ms` охватывает непрозрачные объекты и материалы с маской. Отдельные вызовы `gridPipeline` рисуют верхнее (`sky_ms`) и нижнее (`ground_ms`) полушария по знаку вертикальной компоненты луча. Время нижнего включает отражения, тени на процедурной земле и сетку. Горизонт смешивается по исходной формуле. Для пропущенного полушария время равно нулю. Границы проходов измеряются на одной стадии `BOTTOM_OF_PIPE`, вне проходов остаются в том числе разрешение MSAA и интерфейс.
- Для слабых отражений на шероховатом мокром асфальте используется существующая фильтрованная карта IBL. При скользящем угле и на гладком покрытии шейдер плавно переходит к процедурному небу. Для первых двух каскадов PBR фильтр сначала проверяет центр и внешнее кольцо диска Фогеля. Если все девять проб освещены, остальные семь пропускаются.
- **Оптимизация неба/сетки**: `gridPipeline` перенесён **после** непрозрачной геометрии с `depthTestEnable = true`, `depthWriteEnable = false`, `VK_COMPARE_OP_GREATER_OR_EQUAL` (Reverse-Z clear = `0.0`), чтобы исключить overdraw неба под зданиями.

## 5. Рендерер, память (VMA) и Asset Cache

### Сглаживание
- `Environment::msaa4x` включает MSAA 4× для непрозрачной геометрии, MASK и неба при поддержке HDR, D32 и MAX resolve. Для MASK шейдер пишет покрытие в `gl_SampleMask`, сохраняя альфу HDR для AO. Цвет усредняется, для обратной глубины берётся максимум. Декали, BLEND, постэффекты и UI используют одно значение на пиксель. FXAA управляется отдельно.
- При 1600×900 дополнительные вложения цвета и глубины требуют примерно 66 МиБ. Переключатель находится в «Окружение → Bloom и эффекты».

### Синхронизация и frames in flight
- Используются **2 слота кадров** (`Slot slots[2]`), каждый со своим `VkCommandBuffer`, `VkFence`, `VkSemaphore ready`, `draw`/`shadowDraw`/`staging`/`lights`/`envBuf` и `VkQueryPool`.
- Для защиты **общих** render targets (`hdrTarget`, `depthTarget`, `bloomMips[5]`, `lumGrid`, ping-pong `adaptTex[2]`) между кадрами в полёте используется **Vulkan 1.3 timeline semaphore (`frameTimeline`)** в [src/renderer.cpp](src/renderer.cpp): новый кадр на GPU ждёт завершения предыдущего (`ALL_GRAPHICS_BIT`) без CPU-ожиданий (`vkDeviceWaitIdle`) и без дублирования дорогих буферов под **GTX 1050 2GB**.
- История автоэкспозиции защищена флагами `adaptLayoutReady` и `adaptHistoryValid`: обе текстуры `adaptTex[0..1]` явно очищаются в `{1, 0, 0, 1}`, а при выключении/повторном включении `autoExposure` выполняется чистый cold start. В `shaders/adapt.frag` добавлена защита от `NaN`/`Inf`/`<= 0`.

### Управление памятью (VMA)
- Все принадлежащие движку буферы и изображения создаются через **Vulkan Memory Allocator (`v3.2.1`)** в [src/device.cpp](src/device.cpp), [src/memory.cpp](src/memory.cpp), [src/materials.cpp](src/materials.cpp).
- Host-буферы (`staging`, `draw`, `lights`, `envBuf`) постоянно замаплены; синхронизация выполняется через `vmaFlushAllocation` / `vmaInvalidateAllocation`.
- Геометрия размещается в общих device-local блоках (страницы от 16 МиБ) с переиспользованием дыр после сигнала fence слота.
- Освобождение буферов и изображений отложено через `Slot::retiredBuffers` / `Slot::retiredImages` (`flushRetired` после ожидания fence слота).
- Мониторинг VRAM (`Engine::memoryStats()`) использует `vmaGetHeapBudgets` (с учётом `VK_EXT_memory_budget`, если доступен).

### Asset Cache и дедупликация
1. **Файловый уровень ([src/gltf.cpp](src/gltf.cpp)):** потокобезопасный single-flight кэш (`std::shared_future` + `std::weak_ptr`) для `loadGltf` и `loadTexture` с ключом `(canonicalPath, mtime, fileSize)`. Параллельные загрузки одного файла разделяют одну операцию декодирования.
2. **GPU-уровень мешей ([src/renderer.cpp](src/renderer.cpp), [src/backend.hpp](src/backend.hpp)):** `Engine::tryAcquireAsset` / `acquireAsset` / `uploadAsset` / `invalidateAsset`. Каждый `Geometry` хранит `refs` и `assetKey`; `Engine::release` освобождает GPU-регион только при `refs == 0`. Одинаковые модели, загруженные несколькими объектами в редакторе или плеере, делят одни и те же `Mesh` ID → работает GPU instancing и экономится VRAM.
3. **GPU-уровень текстур ([src/materials.cpp](src/materials.cpp), [src/texture_compress.cpp](src/texture_compress.cpp)):** помимо кэша по `std::weak_ptr<const Image>`, добавлен `textureByContent` по FNV-1a хэшу `(width, height, TextureUsage, rgba)` — одинаковые встроенные текстуры из разных glTF/glb не дублируются в VRAM. При поддержке `textureCompressionBC` (GTX 1050 2GB и выше) текстуры размером `≥ 16×16` сжимаются в zero-dependency C++23 BCn-энкодере с полной генерацией мипов **до** сжатия (linear-space sRGB с alpha-взвешиванием для вырезов, ренормализация XYZ для нормалей, box-фильтр для линейных данных), edge-clamping для не-кратных 4 размеров и параллелизацией по строкам блоков (до 4 потоков):
   - `Albedo` (непрозрачный sRGB): `BC7_SRGB_BLOCK` (Mode 6, 4× экономия, без 5:6:5 бэндинга на коже)
   - `Albedo` (с альфой sRGB): `BC3_SRGB_BLOCK` (4× экономия, отдельный 8-битный блок альфы для волос/ресниц)
   - `MetalRough` (`UNORM`): `BC7_UNORM_BLOCK` (4× экономия, точность выше 5:6:5 для `.bg`)
   - `Normal` / `DetailNormal` / `DecalNormal` (`UNORM`): `BC5_UNORM_BLOCK` (4× экономия, реконструкция `n.z = sqrt(max(1 - dot(n.xy, n.xy), 0))` в `world.frag` и `decal.frag`)
   - `Occlusion` (`UNORM`): `BC4_UNORM_BLOCK` (8× экономия, `.r`)
   - `Emissive` (sRGB): `BC1_RGB_SRGB_BLOCK` (8× экономия)
   - Текстуры `< 16×16` и UI-текстуры (`createUITexture`) остаются несжатыми `RGBA8`.
   - Сжатые мипы загружаются напрямую через `vkCmdCopyBufferToImage` (без `vkCmdBlitImage`, смещение выровнено по 16 байтам) и кэшируются на диске в `%LOCALAPPDATA%\FarReach\TexCache` (формат `FRBC` v1, проверка заголовка и хэша, атомарная запись `.tmp → rename`).

### Шейдеры и пресеты
- `EnvBlock` определён в одном файле [shaders/env_block.glsl](shaders/env_block.glsl) и подключается через `#include "env_block.glsl"` в `world.frag`, `grid.frag`, `post.frag` (`glslc -Ishaders` в `CMakeLists.txt`).
- Встроенные графические пресеты хранятся в JSON-файлах [presets/](presets/) (`01.json`–`10.json`) и загружаются через `loadStylePresets()`.

---

## 6. Игровой рантайм и редактор

### Сохранение мира и стриминг

`Game` владеет `WorldRuntime` ([состояние](game/world_persistence.cpp), [стриминг](game/world_streaming.cpp)). Основная сцена остаётся загруженной. Дополнительные сцены подключаются явно из C++ через `Game::registerChunk` или из Lua. Для каждого загруженного файла хранится исходный набор DTO, по которому вычисляется дельта. Симуляция и чтение актуальных свойств идут через ECS.

- `Game::saveWorld(slot)` и `Game::loadWorld(slot)` работают синхронно между шагами. Lua ставит один запрос до конца кадра, когда все обработчики вернулись из VM. `world.save_status()` возвращает `pending`, `ok` или `failed`. Слоты мира живут в `Saves/<GUID>/world/` и используют атомарную запись, проверку целостности и три резервные копии из `save_store`. Сюжет и произвольные строки `world.slot` хранятся отдельно.
- Версия 1 хранит изменения по GUID для основной сцены и каждого относительного пути чанка. `deleted` содержит GUID удалённых авторских объектов. `objects` содержит изменённые поля, созданные объекты и GUID прототипов клонов. Положение хранится в double. Восстанавливаются линейная и угловая скорости, сон динамических тел Jolt, активный персонаж и сериализуемая таблица `state` каждого скрипта. Временные ID EnTT, корутины, контакты, GPU-ресурсы и позы отдельных костей в слот не входят. Для ссылок используйте `world.get(id, "guid")` и `world.by_guid(guid)`.
- У компонента из `ReflectionRegistry` выставьте `ComponentDesc::persistable` и задайте `onExport`, `onSpawn` и `remove`. Это делает `bindCustomStorage<T>` вместе с явным флагом. Проверяется `schemaVersion`. Удаление компонента кодируется значением null. Встроенные MaterialOverride, Decal, WaterSurface, FluidEmitter, ParticleEmitter и Vehicle подключены.
- Задавайте объектам разных сцен уникальные GUID и мировые координаты. Путь задаётся относительно корня проекта. Центр и радиусы чанка определяют расстояние по XZ. По умолчанию фокус следует за активным персонажем, затем за камерой. `world.stream_focus(x,z)` и `world.stream_focus()` задают и сбрасывают ручной фокус. Чанк активного персонажа закреплён.
- Чтение .frproj и декодирование выполняются через Jobs. Ближайший чанк загружается первым. AssetLoader ограничивает GPU-загрузки за кадр. Модели разделяют ссылки через `Engine::retain`, последние 16 путей хранятся в кэше. При декодировании готовятся сеточные коллайдеры Jolt, кэш хранит до 32 форм. При выгрузке дельта остаётся в памяти, сущности удаляются через `PendingDestroy` и `reap()`. Следующее сохранение включает и выгруженные чанки.
- После первоначального `nav.build()` изменения статических коллайдеров обновляют затронутые тайлы DetourTileCache с учётом границы Recast. Интеграция ECS, обновление тайлов и сериализация выполняются в игровом потоке. Разбивайте крупные сцены по бюджету кадра.

Пример для скрипта основной сцены с существующим файлом `Chunks/east.frproj`

```lua
function start()
  assert(world.register_chunk("Chunks/east.frproj", 256, 0, 180, 220))
end

function on_autosave(slot)
  world.save_world(slot)
end
```

Запрос `world.load_world("autosave-1")` восстанавливает сохранённые изменения. При повторном входе в чанк скрипты получают сохранённую таблицу до вызова `start`. В ней поддерживаются числа, строки, логические значения и вложенные таблицы со строковыми и целочисленными ключами. Ограничения на скрипт составляют 16 уровней и 100 000 значений. Цикл или неподдерживаемое значение прерывает запись. При такой ошибке чанк остаётся загруженным.

### Игровой цикл (`Game`)
- Физика работает с фиксированным шагом **60 Гц** (накопитель с ограничением `dt <= 0.1f`).
- Порядок кадра: `scripts.update(dt)` → обновление угла камеры → цикл fixed-step (`scripts.fixed(1/60)` → `spin` для тел без физики → `physics.step(1/60)` → `reap()`) → `reap()` → вычисление позиции камеры (с интерполяцией для персонажа от первого лица).
- Уничтожение сущности из Lua (`world.destroy`) вешает тег `PendingDestroy`; в `reap()` вызываются `scripts.detach(e)`, `physics.remove(e)` и `world.entities.destroy(e)` — утечки Lua VM и тел Jolt устранены.
- Флаг `hotReload` конструктора `Game` включён в редакторе и тестах и **выключен (`false`) в `FarReachPlayer.exe`**.

### Геометрия, навигация и скелет

Для статических тел game/physics.cpp загружает треугольники модели через loadGltf. MeshShape сохраняет треугольники с масштабом объекта. HeightFieldShape использует локальную сетку XZ и сжимает высоты до 8 бит в блоке. Смещение, поворот и мировые координаты применяются при создании тела Jolt. Смена статической геометрии сбрасывает NavMesh. game/navigation.cpp строит его по треугольникам тел, исключая сенсоры. Recast и Detour работают в локальных float-координатах относительно double-якоря. Запрос возвращает полный маршрут либо пустой массив.

В game/ragdoll.cpp RagdollPose сохраняет смещения костей относительно физических тел в момент переключения. Jolt заменяет контроллер или одиночное тело набором связанных частей. После шага физики матрицы частей определяют палитры и сокеты, пока ragdoll активен. При отключении пересоздаётся исходное тело. Обычное удаление сущности освобождает и ragdoll.

Размеры и масса зависят от пропорций скелета в исходной позе. При переходе в физику каждая часть наследует поступательную и угловую скорость тела, а также движение кости между двумя последними шагами анимации. Для пассажира `Motion::ridingVehicle` хранит транспорт последнего завершённого шага, чтобы при падении учесть скорость в точке посадки даже после отпускания управления. Пока рэгдолл движется, Jolt делит шаг 1/60 с на два. При отрисовке `RagdollPose::apply` интерполирует повороты между шагами и совмещает точки крепления суставов, не меняя состояние физики.

### Модели и материалы

src/gltf_access.hpp проверяет диапазоны и разворачивает sparse-аксессоры. src/morph.cpp читает веса узла или меша и каналы weights, включая STEP, LINEAR и CUBICSPLINE. SkinFrame смешивает дельты позиций, нормалей и касательных на CPU до скиннинга. Оба вершинных прохода используют shaders/deform.glsl. Биты 1–5 detailFlags выбирают UV для albedo, metal/rough, normal, occlusion и emissive независимо. Затенение по альфа-маске использует UV albedo.

### Lua и аудио

Scripts::Impl владеет одной Lua 5.4 VM на Game. ScriptEnvironment хранит ссылку в registry на собственные глобальные переменные, результаты require и обработчики UI. Перед вызовом скрипта меняется LUA_RIDX_GLOBALS, поэтому компилируемые чанки получают нужный _ENV. Для hot reload создаётся временное окружение. При успешном вызове on_reload оно заменяет прежнее. Текст скрипта хранится один раз на путь. При опросе время изменения и размер проверяются один раз на файл за интервал независимо от числа объектов.

Для MP3 и Ogg Vorbis game/audio_decoder.cpp декодирует PCM float по блокам. XAudio2 получает три буфера по 32 КиБ на голос. После первого блока их пополняет отдельный поток, который останавливается перед уничтожением голоса. WAV сохраняет прежний кэш. Исходники декодеров, Recast и Detour находятся в third_party для автономной сборки.

### Редактор (`Editor`)
- **`Project doc`** — единый источник состояния редактируемого проекта (отдельная копия полей в `Editor` и `snapshot()` удалены).
- Вложенные структуры **`PlaySession`** (`active`, `paused`, `singleFrame`, `editCamera`, `input`, `game`) и **`AssetBrowser`** (`root`, `files`, `queue`) группируют runtime- и import-состояние.
- Операции **`createObject`**, **`deleteObject`**, **`selectObject`** переиспользуются из UI, консоли (`.frcmd`) и MCP-моста ([editor/bridge.cpp](editor/bridge.cpp)).
- В Play Mode `Game` получает копию `doc.objects`, поэтому выход по Stop гарантированно восстанавливает исходный проект.

---

## 7. Как добавлять новые компоненты и системы

### Новый ECS-компонент (рекомендуемый путь — `ReflectionRegistry`)
1. Объявите структуру компонента и зарегистрируйте её поля/диапазоны/описания/действия через `ReflectionRegistry::bindCustomStorage<T>` ([include/Reflection.hpp](include/Reflection.hpp), [src/reflection.cpp](src/reflection.cpp), [editor/mcp/ComponentRegistry.cpp](editor/mcp/ComponentRegistry.cpp)).
2. Зарегистрированный компонент автоматически появляется в `Object::extensions` (секция `"components"` в `.frproj`), `entt::registry`, `UndoHistory`, инспекторе ([editor/panels/InspectorPanel.cpp](editor/panels/InspectorPanel.cpp)) и **MCP 2.0** (без правки `mcp/server.py` и `editor/bridge.cpp`).
3. Для встроенных базовых компонентов (`Light`, `PhysicsBody`, `Script` и т.д.) также обновляются `spawnObject()` / `exportObject()` ([game/game.cpp](game/game.cpp)) и `writeProject()` / `readProject()` ([game/project.cpp](game/project.cpp)) с `j.value(..., default)`.
4. Если менялись привязки Lua — пересоберите `FarReachHost` (таргет `LuaReference` обновит [docs/Lua.md](docs/Lua.md) автоматически).

### Новый параметр окружения / постобработки
1. Добавьте поле в `struct Environment` ([include/FarReach.hpp](include/FarReach.hpp)).
2. Добавьте поле в [shaders/env_block.glsl](shaders/env_block.glsl) и его зеркало `EnvBlock` в [src/backend.hpp](src/backend.hpp) (строго с тем же выравниванием `vec4`).
3. Заполните его в `Engine::Impl::updateLights()` ([src/lighting.cpp](src/lighting.cpp)).
4. Добавьте в `envToJson` / `envFromJson` ([game/project.cpp](game/project.cpp)) и контрол в `Editor::inspector()` ([editor/panels.cpp](editor/panels.cpp)).
5. Обеспечьте корректный `early-out`, если эффект выключен (по умолчанию `0` / `false`).

### Новый графический пресет
Добавьте JSON-файл в [presets/](presets/) по образцу [presets/01.json](presets/01.json) — `loadStylePresets()` подхватит его автоматически без перекомпиляции C++.

---

## 8. Принятые архитектурные решения и почему

| Решение | Обоснование |
|---|---|
| **EnTT как единый рантайм-источник + `Object` DTO** | Даёт генерационные ID, компонентное расширение и совместимость с существующими `.frproj` и редактором без переписывания UI. |
| **VMA вместо собственного аллокатора** | Убирает риск упереться в `maxMemoryAllocationCount` (4096 на NVIDIA), экономит время solo-разработчика, поддерживает `VK_EXT_memory_budget`. |
| **Timeline semaphore вместо дублирования render targets** | На GTX 1050 2GB удвоение HDR/depth/bloom целей стоит лишних десятков МБ VRAM; timeline semaphore даёт корректную GPU-синхронизацию без CPU-stalls. |
| **Double для позиций + camera-relative float для GPU** | Позволяет строить большие открытые миры без дрожания физики и камеры при сохранении полной скорости `float32` в шейдерах. |
| **Single-flight `AssetCache` + FNV-1a дедуп текстур** | Исключает двойные парсинги и копии в VRAM, возвращает настоящий GPU instancing для повторяющихся `.glb`. |
| **JSON-пресеты вместо хардкода в `game.cpp`** | Упрощает итерации над стилем графики и сократило `game/game.cpp` более чем вдвое. |
| **Файловый IPC для MCP** | Нет открытых сетевых портов, просто отлаживать, нулевые внешние C++ зависимости. |

---

## 9. Правила разработки и сборки

- **Сборка:** `E:\FarReach\Engine\build.cmd` (build-каталог `..\work\win64`, `-j 4`, приоритет `BelowNormal`; авто-включает `FETCHCONTENT_FULLY_DISCONNECTED=ON`, если существует `..\work\release\_deps`).
- **Версии зависимостей (FetchContent):** GLFW 3.4, GLM 1.0.1, EnTT 3.15.0, TinyGLTF 2.9.5, VMA 3.2.1, Dear ImGui 1.91.9b-docking, Jolt Physics 5.3.0 (`DOUBLE_PRECISION=ON`), Lua 5.4.8.
- **Шейдеры:** компилируются `glslc -O -Ishaders -mfmt=c` в `.inc` и вшиваются в библиотеку `FarReach`.
- **Тесты:**
  ```powershell
  ctest --test-dir ..\work\win64 --output-on-failure
  ..\work\win64\RenderTest.exe --validation
  # Дополнительные короткие замеры, по 80 кадров после прогрева
  ..\work\win64\RenderTest.exe --bench-ground
  ..\work\win64\RenderTest.exe --bench-shadows
  .\bin\FarReachEditor.exe "FPS\FPS.frproj" --play-fullscreen
  ..\work\win64\MaterialTest.exe --validation
  ..\work\win64\RuntimeTest.exe --validation
  .\bin\FarReachEditor.exe FPS\FPS.frproj --smoke
  ```
- При любом изменении архитектуры, границ модулей или модели владения ресурсами обновляйте этот файл. Не дублируйте его содержимое в `README.md` и `AGENTS.md`.

---

## 10. Известные ограничения и оставшийся технический долг

**Ограничения рендера и графики:**
- В `post.frag` порог `d <= 1e-5` для `godRays`/`lensFlare` принимает объекты дальше ~10 км за небо; режим `fxaa` реализован как 4-tap HDR box blur; одновременные `motionBlur` и `chromaticAberration` делают до 36 HDR-выборок на пиксель.
- `EnvBlock` вынесен в общий файл, но всё ещё объединён в один UBO (не разбит на `Frame`/`Sky`/`Post`).
- glTF допускает TEXCOORD_0 и TEXCOORD_1, до восьми влияний на вершину. Смешанные дельты активных morph targets занимают 64 байта на вершину экземпляра и делят лимит SSBO в 128 МиБ с палитрами.
- Пулы геометрии `pages` растут до пика и не сжимаются. Загрузочные буферы `s.staging` больше 16 МиБ освобождаются после сигнала fence слота при пустой очереди загрузки. На дискретных GPU с локальной памятью до 2 ГиБ предпочтительный размер крупных блоков VMA составляет 32 МиБ. Пока нет `VkPipelineCache`, при ресайзе пересоздаются все пайплайны.
- Декали в forward HDR используют простое затенение (солнце + hemisphere ambient по экранным нормалям из глубины) без полного G-buffer.

**Игровые системы и редактор:**
- NavMesh строится синхронно одним участком до 4 млн ячеек и 2 млн входных треугольников. Динамические препятствия не перестраивают маршрут автоматически.
- `world.slot` пишет файлы синхронно и неатомарно (без `.tmp -> rename`); в `bundleModel` нет защиты от `../` в URI glTF.
- В `physics.cpp` контакты хранятся через `std::set`/`std::map` под общим мьютексом, а углы `Transform::angles` возвращаются через Euler (риск gimbal lock для динамических тел).
- `openProject()` вызывает `acquireAsset()` синхронно на главном потоке.
- `editor/panels/ViewportPanel.cpp` реализует ортографический вид через малый FOV (10°), а не отдельную матрицу ортографической проекции в шейдерах/рендерере.
- В `editor/editor.cpp` при блокировке курсора (`look` / `GLFW_CURSOR_DISABLED`) включается `ImGuiConfigFlags_NoMouse` со сбросом позиции мыши и восстановлением координат после отпускания ПКМ, чтобы ImGui не подсвечивал элементы панелей во время вращения камеры.
- В `editor/editor.cpp` сохраняется `friend class Editor` для инициализации `ImGui_ImplVulkan`.
- `Scene` / `Cluster` / `Member` (HLOD) и `MeshStream` подключены в `RuntimeTest`, но ещё не используются напрямую в редакторе и плеере (`submitWorld` не передаёт `Draw::lods`/`occluder`).
- Мелкое предупреждение MSVC `C4834` на `reg.remove<Light>(e)` в [game/world_api.cpp](game/world_api.cpp).
- `exportGame`, `localAsset` и загрузка пресетов пока находятся в `FarReachGame` (`game/project.cpp`).
