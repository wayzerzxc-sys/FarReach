# Lua API · FarReach 0.6

Справочник собирается из кода привязок при сборке редактора.

В Lua ID сущности может быть равен 0. В MCP и иерархии редактора нумерация с 0. Для поиска из скрипта используйте world.find или world.tagged.

## События, модули и данные

- `require("path")` подключает общий `.lua` модуль относительно каталога скрипта или корня проекта (выход за пределы проекта через `..` запрещён). Поддерживаются пути вида `"lib/math"`, `"lib/math.lua"`, `"lib.math"` и `"lib/init.lua"`, кэширование в текущей сессии и горячая перезагрузка при изменении модуля на диске. Экспорт игры копирует статически указанные модули, сцены и аудио в `Data/`.
- `start()` вызывается при загрузке, `on_reload()` после горячей замены. В `state` сохраняются простые значения со строковыми ключами.
- `update(dt)` вызывается за кадр, `fixed_update(dt)` перед физикой. В конце кадра после физики и IK вызывается `late_update(dt)`. Для слежения камеры используйте здесь `entity.render_position()`, а для логики — `entity.position()`. Время в секундах. Смена тела применяется в начале шага.
- `on_message(from, topic, text)` получает сообщения. `on_choice(index, label)` вызывается после выбора пункта в `ui.choice` (индекс с 1).
- `on_collision_enter(other)`, `on_collision_stay(other)`, `on_collision_exit(other)` и аналогичные `on_trigger_enter`, `on_trigger_stay`, `on_trigger_exit` получают ID второго объекта после шага Jolt.
- `world.self` содержит ID владельца. `params` содержит числовые параметры инспектора.
- `input` содержит `x`, `y`, `look_x`, `look_y`, `jump`, `sprint`, `fire`, а также функции `input.key(name)`, `input.key_down(name)` (удержание) и `input.key_pressed(name)` (нажатие в этом кадре). Поддерживаются `"a".."z"`, `"0".."9"`, `"e"`, `"r"`, `"f"`, `"q"`, `"tab"`, `"ctrl"`, `"alt"`, `"shift"`, `"space"`, `"enter"`, `"esc"`, `"up"`, `"down"`, `"left"`, `"right"`, `"backspace"`, `"f1".."f12"`.
- Изменяемые поля `world.set` — `name`, `tag`, `enabled`, `position`, `rotation`, `spin`, `scale`, `light`, `color`, `power`, `velocity`, `trigger`, `size`, `offset`, `mass`, `collider` (для static — box, mesh, heightfield) и `body`. Типы `body` — `none`, `static`, `dynamic`. Поле `guid` доступно для чтения. Форма активного персонажа фиксируется до Stop.
- В одной VM на Game у каждого объекта свои _ENV, state, модули и обработчики UI. Таймеры и корутины принадлежат объекту и сбрасываются при перезагрузке скрипта. Сохранения `world.slot` и `story.save()` хранятся в `Saves/<GUID>` рядом с проектом или сборкой.

## entity

| Вызов | Аргументы и результат |
|---|---|
| `entity.grounded` | () → есть ли опора под персонажем |
| `entity.impulse` | (x, y, z) добавляет импульс Rigidbody |
| `entity.log` | (text) пишет сообщение в консоль |
| `entity.look_delta` | (dx, dy) меняет обзор в градусах за кадр |
| `entity.move_character` | (right, jump, forward) задаёт скорость на физический шаг |
| `entity.position` | () → x, y, z в метрах |
| `entity.render_position` | () → x, y, z для камеры и визуальных эффектов в late_update(dt), с интерполяцией между шагами физики |
| `entity.rotation` | () → углы XYZ в градусах |
| `entity.set_position` | (x, y, z) перемещает объект |
| `entity.set_rotation` | (x, y, z) задаёт поворот |
| `entity.set_velocity` | (x, y, z) задаёт скорость Rigidbody |
| `entity.velocity` | () → скорость XYZ |

## world

| Вызов | Аргументы и результат |
|---|---|
| `world.after` | (seconds, fn) → отложенная задача |
| `world.build_navmesh` | ([radius=.35, height=1.8, climb=.4, slope=45, cell=.2]) → bool. Строит навигацию по статическим коллайдерам, кроме триггеров |
| `world.cancel` | (task) отменяет задачу |
| `world.destroy` | (id) выключает объект и убирает его тело на следующем шаге. ID не переиспользуется |
| `world.find` | (name) → первый ID или nil |
| `world.find_all` | (name) → массив ID с этим именем |
| `world.find_path` | (x,y,z, goalX,goalY,goalZ) → массив точек {x,y,z} по NavMesh или пустой массив |
| `world.follow_path` | (path [, index=1, speed=3, tolerance=.12]) → index, arrived. В fixed_update ведёт Character по точкам find_path, верните index на следующем шаге |
| `world.get` | (id, field) → значение поля либо три числа для вектора |
| `world.load_scene` | (path) отложенно загружает сцену .frproj относительно корня проекта/сборки после текущего кадра, сохраняя story.* флаги |
| `world.player` | () → ID текущего управляемого персонажа (Character Controller) или nil |
| `world.ragdoll` | (id [, enabled=true]) → bool. Включает физику скелета или возвращает анимацию после привязки skin |
| `world.raycast` | (x, y, z, dx, dy, dz) → ID, расстояние, X, Y, Z попадания в коллайдер или nil. Второй вектор задаёт смещение до конца луча. Собственное тело исключается |
| `world.run` | (fn) → корутина. Выполняется из update |
| `world.send` | (id, topic, text) ставит сообщение в очередь получателя. До 256 сообщений |
| `world.set` | (id, field, value, ...) меняет поле. Например world.set(id, 'position', 1, 2, 3) |
| `world.set_player` | (id | nil) переключает управляемого игрока и камеру на указанный Character Controller |
| `world.slot` | (key, string) → успех записи. world.slot(key) возвращает строку или nil. Ключ до 64 латинских букв, цифр, дефисов и подчёркиваний |
| `world.spawn` | (name [, sourceId, copyScript]) → ID нового объекта. При передаче sourceId копирует объект, по умолчанию без скрипта |
| `world.tagged` | (tag) → массив ID с указанным тегом |
| `world.wait` | (seconds) приостанавливает текущую корутину world.run |

## story

| Вызов | Аргументы и результат |
|---|---|
| `story.all` | () → таблица со всеми текущими ключами и значениями |
| `story.clear` | () очищает все флаги story |
| `story.get` | (key [, default]) → значение флага или default/nil |
| `story.has` | (key) → есть ли ключ в story |
| `story.load` | () → bool. Загружает флаги из Saves/<GUID>/story.json |
| `story.save` | () → bool. Сохраняет story в Saves/<GUID>/story.json (атомарно) |
| `story.set` | (key, value) сохраняет bool, number, string или удаляет ключ при nil (общее для всех скриптов и сцен) |

## camera

| Вызов | Аргументы и результат |
|---|---|
| `camera.forward` | () → единичный вектор направления взгляда dx, dy, dz |
| `camera.fov` | (deg) задаёт вертикальный FOV (20..130; 0 сбрасывает к базовому) |
| `camera.look_at` | (x, y, z) поворачивает камеру на мировую точку |
| `camera.near` | ([meters]) возвращает или задаёт ближнюю плоскость отсечения (0.005..5; 0 сбрасывает к базовой) |
| `camera.offset` | (x, y, z) задаёт локальное смещение камеры (присед, head-bob, отдача) |
| `camera.position` | () → x, y, z текущей позиции камеры |
| `camera.release` | () возвращает камеру под управление игрока |
| `camera.roll` | (deg) задаёт крен камеры в градусах (-89..89) |
| `camera.rotation` | () → pitch, yaw, roll в градусах |
| `camera.set` | (x, y, z [, yaw, pitch, roll]) включает прямой режим камеры (катсцена/дрон) |
| `camera.shake` | (intensity [, duration]) запускает плавно затухающую тряску камеры |

## audio

| Вызов | Аргументы и результат |
|---|---|
| `audio.play` | (path [, volume, loop]) → handle (0 при ошибке). Воспроизводит WAV, потоковые Ogg Vorbis и MP3 относительно проекта/скрипта |
| `audio.play_3d` | (path, x, y, z [, volume, maxDist, loop]) → handle. 3D-звук с затуханием и стереопанорамой |
| `audio.stop` | (handle) останавливает звук по handle |
| `audio.stop_all` | () останавливает все активные звуки |
| `audio.volume` | ([value]) задаёт/возвращает общую громкость (0..1) |

## water

| Вызов | Аргументы и результат |
|---|---|
| `water.add_dye` | (id, x, z, r, g, b [, strength, radius]) добавляет краситель в воду (жёлтый и синий дают зелёный) |
| `water.clear_dye` | (id) очищает сетку красителя воды |
| `water.height` | (x, z) → высота водной поверхности в мировых метрах (с учётом волн и ряби) или nil вне воды |
| `water.is_submerged` | (id) → bool, depth — находится ли объект в воде и глубина погружения |
| `water.list` | () → массив ID всех активных сущностей с WaterSurface |
| `water.set_waves` | (id, {amplitude, length, speed, steepness, wind={x,z}}) меняет параметры волн Gerstner |
| `water.splash` | (x, z [, strength, radius]) создаёт круговую волну / всплеск в сетке ряби |

## fluid

| Вызов | Аргументы и результат |
|---|---|
| `fluid.burst` | (id [, count]) → spawned. Мгновенный выброс капель из эмиттера |
| `fluid.clear` | (id) удаляет частицы, принадлежащие эмиттеру |
| `fluid.clear_all` | () удаляет все активные частицы жидкости |
| `fluid.emitter` | (id, opts) создаёт/настраивает FluidEmitter на объекте (enabled, rate, speed, spread, radius, particle_radius, density, viscosity, color, opacity, lifetime, gravity_scale, dye_strength, splash_strength, mode = Stream/Spray/Rain/Burst, offset, direction, max_particles) |
| `fluid.set_color` | (id, r, g, b) задаёт линейный цвет жидкости |
| `fluid.set_enabled` | (id, bool) включает/выключает эмиттер жидкости |
| `fluid.set_rate` | (id, rate) задаёт расход частиц/с (0..2000) |
| `fluid.spawn` | (x, y, z, vx, vy, vz [, opts]) → spawned. Свободный спавн частиц (count, color, density, viscosity, radius, lifetime, spread, opacity, gravity_scale, dye_strength, splash_strength) |
| `fluid.stats` | () → { count, emitters, step_ms } — статистика PBF-симулятора |

## particles

| Вызов | Аргументы и результат |
|---|---|
| `particles.burst` | (id [, count]) → spawned. Мгновенный выброс частиц из эмиттера |
| `particles.clear` | ([id]) удаляет частицы эмиттера или все активные частицы |
| `particles.config` | (id, opts) создаёт/настраивает ParticleEmitter на объекте (shape, rate, burst_count, speed_min/max, spread, gravity_scale, drag, wind, turbulence_*, radial_force, floor_collision, bounce, friction, kill_on_hit, world_collision, blend = Alpha/Additive/Distort, align = Billboard/Stretched/Horizontal, procedural, texture, flipbook_cols/rows, softness, receive_lighting, stretch_factor, hdr_intensity, distortion_strength, color_start/mid/end, size_start/mid/end, alpha, fade_in/out, lifetime_min/max) |
| `particles.count` | ([id]) → число активных частиц (общих или у эмиттера) |
| `particles.effect` | (name, pos [, opts]) → spawned. Запускает готовый многослойный эффект в точке мира (например, "explosion", "water_splash", "sparks", "smoke", "shockwave"; opts: scale, dir) |
| `particles.pause` | (id) ставит эмиттер частиц на паузу |
| `particles.play` | (id) запускает/возобновляет эмиттер частиц |
| `particles.preset` | (id, name) применяет встроенный пресет (drizzle, rain, downpour, snow, blizzard, leaves, dust, mist, fire, smoke, steam, sparks, embers, heat_haze, explosion, shockwave, water_splash, fountain, waterfall, ripple, bubbles, fireflies, magic, stars, confetti, petals) |
| `particles.set_enabled` | (id, bool) включает/выключает эмиттер частиц |
| `particles.spawn` | (pos, vel [, opts]) → spawned. Однократный спавн частиц в мировом пространстве без сущности (pos={x,y,z}, vel={vx,vy,vz}) |
| `particles.stop` | (id [, clear]) останавливает эмиттер (при clear=true удаляет его частицы) |

## perf

| Вызов | Аргументы и результат |
|---|---|
| `perf.entities` | () → { total, enabled, scripted, lua_ms } |
| `perf.fluid` | () → { count, emitters, step_ms } |
| `perf.frame` | () → { fps, cpu_ms, gpu_ms, visible, occluded, batches, indirect_calls, lod_switches, geometry_mb } |
| `perf.gpu` | () → { name, width, height, vsync, present_mode } |
| `perf.memory` | () → { vram_used_mb, vram_budget_mb, vram_alloc_mb } |
| `perf.particles` | () → { count, emitters, step_ms } |
| `perf.passes` | () → { shadow_ms, opaque_ms, sky_ms, ground_ms, ao_ms, water_ms, fluid_ms, particles_ms, shafts_ms, bloom_ms, post_ms } — тайминги GPU-проходов последнего завершённого слота |
| `perf.physics` | () → { static_bodies, dynamic_bodies, characters, contacts, steps, step_ms } |

## system

| Вызов | Аргументы и результат |
|---|---|
| `system.clipboard_get` | () → строка из буфера обмена (или "" без окна) |
| `system.clipboard_set` | (str) записывает строку в буфер обмена (лимит 64 КБ) |
| `system.cpu_count` | () → число логических ядер CPU |
| `system.date` | ([fmt]) → таблица { year, month, day, hour, min, sec, wday, yday, isdst } или безопасная строка std::strftime (до 256 байт, проверка спецификаторов) |
| `system.platform` | () → "windows" | "linux" | "macos" |
| `system.random_seed` | () → целочисленный seed (steady_clock XOR random_device) |
| `system.screen_size` | () → { width, height } окна/рендера (или { 0, 0 } без движка) |
| `system.time` | () → Unix epoch seconds (double, субсекундная точность) |
| `system.uptime` | () → монотонные секунды с запуска процесса (steady_clock) |

## env

| Вызов | Аргументы и результат |
|---|---|
| `env.get` | () → таблица текущего солнца (azimuth, elevation, strength), exposure, shadows и ключевых полей Environment |
| `env.preset` | (name_or_index) → bool. Переключает графический пресет по имени (без учёта регистра ASCII) или индексу с 1; в редакторе восстанавливается при Stop |
| `env.set` | (table) обновляет в реальном времени любое подмножество полей солнца и Environment (snake_case и camelCase, безопасный clamp) |

## light

| Вызов | Аргументы и результат |
|---|---|
| `light.get` | (id) → { enabled, type, color, power, radius, inner_cone, outer_cone, shadows } или nil без компонента Light |
| `light.set` | (id, table) обновляет параметры Light в реальном времени (безопасный clamp; enabled управляет активностью сущности) |

## ui

Подробное руководство по темам, вёрстке, стилям и анимациям — в [UI.md](UI.md).

| Вызов | Аргументы и результат |
|---|---|
| `ui.animate` | (id, props, duration [, easing, delay, onComplete]) плавная анимация числовых и цветовых свойств (работает при паузе) |
| `ui.bar` | (id, x, y, w, h, value [, r, g, b, a]) рисует полоску (здоровье/выносливость), value 0..1 |
| `ui.blocks_input` | () → bool. Перехватывает ли UI игровой ввод |
| `ui.blur` | () снимает фокус с текущего виджета |
| `ui.button` | (props) → id. Кнопка с полной кастомизацией состояний, иконкой, тенями, градиентами и nine-slice |
| `ui.checkbox` | (props) → id. Чекбокс (checked, text, on_change) |
| `ui.choice` | (title, optionsTable) открывает меню выбора (до 9 пунктов; клик или 1..9 / Up / Down / Enter). Вызывает on_choice(index, label) |
| `ui.clear` | (["mine"]) очищает все элементы HUD/UI (или только виджеты текущего скрипта при "mine") |
| `ui.crosshair` | (enabled [, size, gap, r, g, b, a]) включает/настраивает прицел по центру |
| `ui.dropdown` | (props) → id. Выпадающий список (items, selected_index, on_change) |
| `ui.exists` | (id) → bool. Проверяет существование виджета |
| `ui.fade_in` | (id [, duration, easing, delay, onComplete]) плавное появление (opacity 0 → 1) |
| `ui.fade_out` | (id [, duration, easing, delay, onComplete]) плавное исчезновение (opacity → 0) |
| `ui.focus` | ([id]) устанавливает фокус ввода на виджет (nil сбрасывает фокус) |
| `ui.get` | (id) → table|nil. Возвращает состояние и вычисленный rect виджета |
| `ui.get_focused` | () → id|nil. ID виджета в фокусе |
| `ui.get_theme` | () → имя активной темы |
| `ui.hide` | (id) скрывает виджет (или закрывает modal) |
| `ui.image` | (props) → id. Изображение (PNG/JPG, stretch/cover/contain, tint, nine-slice) |
| `ui.image_button` | (props) → id. Кнопка с изображением и состояниями |
| `ui.input` | (props) → id. Текстовое поле UTF-8/кириллица (placeholder, password, max_length, on_change, on_submit) |
| `ui.list` | (props) → id. Список выбираемых элементов (items, selected_index, on_change, on_click) |
| `ui.modal` | (props) → id. Модальное окно с затемнением фона, кнопкой закрытия, ESC и on_close |
| `ui.panel` | (props) → id. Панель / контейнер (layout: none/horizontal/vertical/grid, children, clip, scroll) |
| `ui.progress` | (props) → id. Индикатор прогресса (value, min, max, text, show_value, gradient) |
| `ui.prompt` | (text) показывает подсказку взаимодействия над нижней частью экрана (пусто/nil очищает) |
| `ui.radio` | (props) → id. Радиокнопка (group, checked, text, on_change) |
| `ui.register_theme` | (name, table) регистрирует именованную тему для переключения в рантайме |
| `ui.release_unused` | () планирует освобождение неиспользуемых UI-текстур и шрифтов |
| `ui.remove` | (id) → bool. Удаляет виджет и всех его потомков |
| `ui.rich_text` | (props) → id. Форматированный текст ([color=#HEX], [b], [size=N]) |
| `ui.scale` | (id, targetScale [, duration, easing, delay, onComplete]) анимация масштаба |
| `ui.scroll` | (props) → id. Прокручиваемая область со скроллбаром и clipping |
| `ui.separator` | (props) → id. Горизонтальный или вертикальный разделитель |
| `ui.set` | (id, props) → bool. Обновляет свойства/стили/callbacks существующего виджета |
| `ui.show` | (id) показывает виджет (или открывает modal) |
| `ui.slide` | (id, dx, dy [, duration, easing, delay, onComplete]) смещение с анимацией |
| `ui.slider` | (props) → id. Ползунок (value, min, max, step, show_value, format, on_change) |
| `ui.stop_anim` | (id) останавливает все активные анимации виджета |
| `ui.style` | (name, table) регистрирует переиспользуемый именованный стиль (поддерживает состояния) |
| `ui.subtitle` | (text [, speaker, duration]) показывает субтитр с именем говорящего и затуханием (пусто/nil очищает) |
| `ui.tabs` | (props) → id. Вкладки (items/tabs, active_tab, on_change; поддержка LB/RB на геймпаде) |
| `ui.text` | (id, x, y, text [, size, r, g, b, a]) или ({id, text, ...}) рисует текст (legacy или универсальный виджет) |
| `ui.theme` | (table | name) устанавливает тему проекта (таблица) или переключает на зарегистрированную тему по имени |
| `ui.toggle` | (props) → id. Переключатель-тумблер (checked, text, on_change) |
| `ui.tooltip` | (props) → id. Всплывающая подсказка для виджета (target, text) |
| `ui.viewport` | () → vw, vh, scale, virtualW, virtualH. Параметры viewport и масштабирования |

## game

| Вызов | Аргументы и результат |
|---|---|
| `game.is_loading` | () → bool. Выполняется ли асинхронная загрузка сцены |
| `game.is_paused` | () → bool. Находится ли игра на паузе |
| `game.load_error` | () → string. Текст ошибки загрузки сцены (или пусто) |
| `game.load_progress` | () → 0..1. Прогресс асинхронной загрузки сцены |
| `game.load_scene_async` | (path) запускает асинхронную загрузку сцены .frproj (с прогрессом для загрузочного экрана) |
| `game.load_status` | () → string. Текст текущего этапа загрузки сцены |
| `game.pause` | () ставит игру на паузу (физика и симуляция стоп; UI, ввод и анимации работают) |
| `game.quit` | () завершает игру (в Play Mode возвращает в редактор) |
| `game.restart_scene` | () перезапускает текущую сцену |
| `game.resume` | () снимает игру с паузы |
| `game.time_scale` | ([scale]) задаёт/возвращает масштаб времени симуляции (0..10) |

## settings

| Вызов | Аргументы и результат |
|---|---|
| `settings.apply` | () применяет настройки к движку, окну, звуку и вводу |
| `settings.get` | (key [, default]) → значение настройки (включая пользовательские ключи) |
| `settings.graphics_presets` | () → массив имён доступных графических пресетов |
| `settings.load` | () → bool. Загружает и применяет настройки из Saves/<GUID>/settings.json |
| `settings.resolutions` | () → массив {width, height, refresh} доступных видеорежимов монитора |
| `settings.save` | () → bool. Атомарно сохраняет настройки в Saves/<GUID>/settings.json |
| `settings.set` | (key, value) изменяет настройку (width, height, window_mode, fullscreen, vsync, fps_limit, volume, sensitivity, fov, shadows, exposure, bloom, fxaa, motion_blur, auto_exposure, tone_map и т.д.) |

## input (дополнения)

| Вызов | Аргументы и результат |
|---|---|
| `input.bind` | (action, keyName) переназначает клавишу действия (forward/backward/left/right/jump/sprint/interact/pause) |
| `input.binds` | () → таблица всех назначений клавиш |
| `input.cursor_locked` | ([bool]) задаёт/возвращает захват (lock) курсора |
| `input.cursor_visible` | ([bool]) задаёт/возвращает видимость курсора |
| `input.get_bind` | (action) → keyName|nil |
| `input.listen_key` | (cb | nil) захватывает следующее нажатие клавиши и передаёт её имя в cb(keyName) |
| `input.reset_binds` | () сбрасывает управление к значениям по умолчанию |
| `input.sensitivity` | ([val]) задаёт/возвращает чувствительность мыши |

## Скелетная анимация, Root Motion и IK

Подробное руководство с примерами — в [Animation.md](Animation.md).

GLB/glTF с skin и до восьми влияний на вершину. Имена костей и клипов сохраняются при импорте.
Выбранный клип запускается с начала в Play и в сборке. Пауза предпросмотра в проект не записывается.
Без клипа или при неизвестном имени используется исходная поза.

### Воспроизведение и Root Motion (`animation.*`)

- `animation.play(id, "Walk", true, 0.15)` — запустить клип (цикл, длительность Crossfade).
- `animation.stop(id, 0.15)` — переход к исходной позе.
- `animation.morph(id, index, weight)` — вес morph target (индекс с 1), nil снимает переопределение.
- `animation.speed(id, 1.5)` — множитель скорости (поддерживаются отрицательные значения).
- `animation.pause(id, true)` — пауза / продолжение.
- `animation.time(id [, seconds])` — прочитать или безопасно перемотать время клипа (защита от телепортации Root Motion).
- `animation.root_motion(id, {enabled, mode, bone, x, y, z, rotation, weight})` — режимы: `"disabled"`, `"extract"`, `"transform"`, `"character"`.
- `animation.root_delta(id)` → `dx, dy, dz, yawDeg`.
- `animation.root_velocity(id)` → `vx, vy, vz, yawRateDeg`.
- `animation.bones(id)` → массив имён костей скелета.
- `animation.clips(id)` → массив имён клипов.
- `animation.bone_transform(id, boneName)` → `px, py, pz, rx, ry, rz` (мировые double-precision координаты и углы).
- `animation.bone_position(id, boneName)` → `px, py, pz`.
- `animation.bone_rotation(id, boneName)` → `rx, ry, rz`.
- `animation.auto_map(id [, overwrite])` → автосопоставление Humanoid Bone Mapping.
- `animation.bone_mapping(id, {hips="...", head="...", ...})` → ручная настройка соответствия костей.
- `animation.add_event(id, clip, timeSec, name [, payload])` / `animation.clear_events(id)` — события по времени клипа (вызывают `on_animation_event(name, clip, time, payload)`).
- `animation.socket(id, name, bone [, ox, oy, oz, rx, ry, rz])` — создать/обновить сокет.
- `animation.attach_socket(childId, targetId, socketName)` / `animation.detach_socket(childId)`.
- `animation.socket_transform(id, name)` → `px, py, pz, rx, ry, rz`.
- `animation.lod(id, {enabled, ik_half_rate, ik_disable, pose_throttle})` — LOD обновления IK/позы (не отключает Root Motion).

### Inverse Kinematics (`ik.*`)

- `ik.two_bone(id, {id, root, mid, tip, target, pole, weight, smoothing, space, rotation, stretch, max_stretch, target_entity, local_offset, local_rotation})`
- `ik.hand(id, {id, root, mid, tip, target, target_entity, local_offset, local_rotation, pole, weight})`
- `ik.fabrik(id, {id, bones, target, limits, tolerance, iterations, weight, smoothing, space})`
- `ik.look_at(id, {id, bones, bone_weights, target, max_yaw, max_pitch, forward, up, weight, smoothing, space})`
- `ik.foot_placement(id, {enabled, pelvis, left, right, ray_length, ray_above, foot_offset, smoothing, max_pelvis_drop, max_tilt, knee_pole, foot_locking, lock_break_dist, weight})`
- `ik.foot_contact(id, leftContact, rightContact)` — явные фазы контакта стоп (nil, nil сбрасывает переопределение).
- `ik.set_target(id, chain, x, y, z [, rx, ry, rz])`
- `ik.set_target_entity(id, chain, targetEntity [, ox, oy, oz])`
- `ik.set_pole(id, chain, x, y, z)`
- `ik.set_weight(id, chain, weight [, smoothSpeed])` / `ik.get_weight(id, chain)`
- `ik.enable(id, chain, enabled)`
- `ik.remove(id, chain)` / `ik.clear(id)`

## Пример

```lua
local dialog = require("lib/dialog")

function start()
    story.load()
    ui.crosshair(true, 8, 4, 1, 1, 1, 0.9)
    ui.subtitle("Нажмите E рядом с дверью", "Система", 4)
end

function update(dt)
    local x, y, z = camera.position()
    local dx, dy, dz = camera.forward()
    local hit, dist = world.raycast(x, y, z, dx * 3, dy * 3, dz * 3)
    if hit then
        ui.prompt("[E] Открыть")
        if input.key_pressed("e") then
            story.set("door_opened", true)
            story.save()
            audio.play("sfx/door.wav", 0.8)
            world.load_scene("level2.frproj")
        end
    else
        ui.prompt("")
    end
end
```
