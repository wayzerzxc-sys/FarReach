"""Generate Lua reference from actual bindings. No editor launch required."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
summary = {
    # entity
    "position": "() → x, y, z в метрах",
    "render_position": "() → x, y, z для камеры и визуальных эффектов в late_update(dt), с интерполяцией между шагами физики",
    "rotation": "() → углы XYZ в градусах",
    "velocity": "() → скорость XYZ",
    "set_position": "(x, y, z) перемещает объект",
    "set_rotation": "(x, y, z) задаёт поворот",
    "set_velocity": "(x, y, z) задаёт скорость Rigidbody",
    "impulse": "(x, y, z) добавляет импульс Rigidbody",
    "ride_vehicle": "(id, x, y, z [, worldYaw]) привязывает персонажа к локальному месту транспорта на один шаг fixed_update. При заданном worldYaw координаты и угол в градусах мировые для посадки и высадки. Без повторного вызова управление возвращается персонажу.",
    "move_character": "(right, jump, forward) задаёт скорость на физический шаг",
    "look_delta": "(dx, dy) меняет обзор в градусах за кадр",
    "grounded": "() → есть ли опора под персонажем",
    "log": "(text) пишет сообщение в консоль",
    # world
    "by_guid": "(guid) → ID загруженной сущности или nil. Используйте для восстановления ссылок после загрузки слота и возврата в чанк.",
    "save_world": "(slot) → bool. Ставит дельта-сохранение мира в очередь до конца кадра. Слоты мира находятся в подпапке world. Вызов допустим и из on_autosave.",
    "load_world": "(slot) → bool. Запрашивает восстановление мира по GUID в конце кадра. Принятый запрос проверяйте через world.save_status() в следующем кадре.",
    "save_status": "() → строка. Пустая до первого запроса, затем pending, ok или failed для последнего save_world / load_world.",
    "register_chunk": "(path, x, z, loadRadius [, unloadRadius=loadRadius*1.25]) → bool. Подключает .frproj относительно корня проекта. Объекты уже в мировых координатах. Центр и радиусы в метрах управляют загрузкой по XZ.",
    "unregister_chunk": "(path) → bool. Выгружает чанк с сохранением изменений в памяти и отключает автоматическую загрузку. Чанк с активным игроком остаётся до смены игрока.",
    "chunk_status": "(path) → unloaded, loading, loaded или failed. Повторный register_chunk разрешает новую попытку после ошибки.",
    "stream_focus": "([x,z]) задаёт фокус стриминга. Вызов без аргументов возвращает слежение за игроком или, при его отсутствии, камерой.",
    "build_navmesh": "([radius=.35, height=1.8, climb=.4, slope=45, cell=.2, tileSizeCells=48]) → bool. Строит тайловую навигацию (DetourTileCache) по статическим коллайдерам, кроме триггеров",
    "follow_path": "(path [, index=1, speed=3, tolerance=.12]) → index, arrived. В fixed_update ведёт Character по точкам find_path, верните index на следующем шаге",
    "find_path": "(x,y,z, goalX,goalY,goalZ) → массив точек {x,y,z} по NavMesh или пустой массив",
    "ragdoll": "(id [, enabled=true]) → bool. Включает физику скелета или возвращает анимацию после привязки skin",
    "spawn": "(name [, sourceId, copyScript]) → ID нового объекта. При передаче sourceId копирует объект, по умолчанию без скрипта",
    "destroy": "(id) выключает объект и убирает его тело на следующем шаге. ID не переиспользуется",
    "get": "(id, field) → значение поля либо три числа для вектора",
    "set": "(id, field, value, ...) меняет поле. Например world.set(id, 'position', 1, 2, 3)",
    "find": "(name) → первый ID или nil",
    "find_all": "(name) → массив ID с этим именем",
    "tagged": "(tag) → массив ID с указанным тегом",
    "raycast": "(x, y, z, dx, dy, dz) → ID, расстояние, X, Y, Z попадания в коллайдер или nil. Второй вектор задаёт смещение до конца луча. Собственное тело исключается",
    "send": "(id, topic, text) ставит сообщение в очередь получателя. До 256 сообщений",
    "run": "(fn) → корутина. Выполняется из update",
    "after": "(seconds, fn) → отложенная задача",
    "cancel": "(task) отменяет задачу",
    "wait": "(seconds) приостанавливает текущую корутину world.run",
    "slot": "(key, string) → успех записи (атомарная запись, конверт FRSV с FNV-1a и ротацией до 3 резервных копий .bak1..bak3). world.slot(key) возвращает строку или nil (с автовосстановлением из бэкапа и поддержкой legacy raw-файлов). Ключ до 64 латинских букв, цифр, дефисов и подчёркиваний",
    "slot_info": "(key) → { exists, size, backups, corrupted, recovered } или nil при неверном ключе / отсутствии проекта",
    "slot_delete": "(key) → bool. Удаляет слот и все его резервные копии .bak1..bak3",
    "slot_list": "() → отсортированный массив уникальных ключей слотов (без дубликатов из бэкапов)",
    "autosave": "([intervalSeconds [, maxSlots]]) → intervalSeconds, maxSlots. Настраивает или возвращает автосохранение (0 выключает, по умолчанию 0; maxSlots 1..10, по умолчанию 3). Вызывает on_autosave(slotKey) на активных скриптах и атомарно сохраняет story.json",
    "autosave_now": "() → slotKey. Немедленно выполняет ротируемое автосохранение (autosave-1..autosave-N) и вызывает on_autosave(slotKey)",
    "load_scene": "(path) отложенно загружает сцену .frproj относительно корня проекта/сборки после текущего кадра, сохраняя story.* флаги",
    "player": "() → ID текущего управляемого персонажа (Character Controller) или nil",
    "set_player": "(id | nil) переключает управляемого игрока и камеру на указанный Character Controller",
    # nav
    "nav.build": "([radius=.35, height=1.8, climb=.4, slope=45, cell=.2, tileSizeCells=48]) → bool. Строит тайловый NavMesh (DetourTileCache) по статическим коллайдерам",
    "nav.clear": "() очищает NavMesh, препятствия и всех агентов DetourCrowd",
    "nav.stats": "() → { built, tiles, obstacles, agents, cell_size, tile_size_cells, origin={x,y,z} }",
    "nav.find_path": "(sx, sy, sz, gx, gy, gz) → массив точек {x, y, z} по тайловому NavMesh с учётом динамических препятствий",
    "nav.add_obstacle_cylinder": "(x, y, z, radius, height) → handle (0 при ошибке). Добавляет цилиндрическое динамическое препятствие в DetourTileCache",
    "nav.add_obstacle_box": "(x, y, z, hx, hy, hz [, yawDeg=0]) → handle (0 при ошибке). Добавляет ориентированное коробчатое динамическое препятствие",
    "nav.remove_obstacle": "(handle) → bool. Удаляет динамическое препятствие по handle",
    "nav.clear_obstacles": "() удаляет все динамические препятствия",
    "nav.flush_obstacles": "() немедленно применяет все отложенные изменения препятствий в тайлах",
    "nav.add_agent": "(entityId [, maxSpeed, maxAccel=8, radius, height]) → agentHandle (-1 при ошибке). Регистрирует сущность в DetourCrowd и связывает её с CharacterVirtual",
    "nav.remove_agent": "(agentHandle) → bool. Удаляет агента из DetourCrowd",
    "nav.set_target": "(agentHandle, x, y, z) → bool. Назначает цель движения агенту",
    "nav.stop_agent": "(agentHandle) → bool. Останавливает агента и сбрасывает цель",
    "nav.agent_state": "(agentHandle) → { active, pos={x,y,z}, vel={x,y,z}, has_target }",
    "nav.clear_agents": "() удаляет всех агентов из DetourCrowd",
    "nav.step": "(dt) вручную обновляет препятствия и шаг DetourCrowd",
    # water
    "water.height": "(x, z) → высота водной поверхности в мировых метрах (с учётом волн и ряби) или nil вне воды",
    "water.is_submerged": "(id) → bool, depth — находится ли объект в воде и глубина погружения",
    "water.splash": "(x, z [, strength, radius]) создаёт круговую волну / всплеск в сетке ряби",
    "water.set_waves": "(id, {amplitude, length, speed, steepness, wind={x,z}}) меняет параметры волн Gerstner",
    "water.list": "() → массив ID всех активных сущностей с WaterSurface",
    "water.add_dye": "(id, x, z, r, g, b [, strength, radius]) добавляет краситель в воду (жёлтый и синий дают зелёный)",
    "water.clear_dye": "(id) очищает сетку красителя воды",
    # fluid
    "fluid.emitter": "(id, opts) создаёт/настраивает FluidEmitter на объекте (enabled, rate, speed, spread, radius, particle_radius, density, viscosity, color, opacity, lifetime, gravity_scale, dye_strength, splash_strength, mode = Stream/Spray/Rain/Burst, offset, direction, max_particles)",
    "fluid.set_enabled": "(id, bool) включает/выключает эмиттер жидкости",
    "fluid.set_rate": "(id, rate) задаёт расход частиц/с (0..2000)",
    "fluid.set_color": "(id, r, g, b) задаёт линейный цвет жидкости",
    "fluid.burst": "(id [, count]) → spawned. Мгновенный выброс капель из эмиттера",
    "fluid.spawn": "(x, y, z, vx, vy, vz [, opts]) → spawned. Свободный спавн частиц (count, color, density, viscosity, radius, lifetime, spread, opacity, gravity_scale, dye_strength, splash_strength)",
    "fluid.clear": "(id) удаляет частицы, принадлежащие эмиттеру",
    "fluid.clear_all": "() удаляет все активные частицы жидкости",
    "fluid.stats": "() → { count, emitters, step_ms } — статистика PBF-симулятора",
    # particles
    "particles.config": "(id, opts) создаёт/настраивает ParticleEmitter на объекте (shape, rate, burst_count, speed_min/max, spread, gravity_scale, drag, wind, turbulence_*, radial_force, floor_collision, bounce, friction, kill_on_hit, world_collision, blend = Alpha/Additive/Distort, align = Billboard/Stretched/Horizontal, procedural, texture, flipbook_cols/rows, softness, receive_lighting, stretch_factor, hdr_intensity, distortion_strength, color_start/mid/end, size_start/mid/end, alpha, fade_in/out, lifetime_min/max)",
    "particles.play": "(id) запускает/возобновляет эмиттер частиц",
    "particles.pause": "(id) ставит эмиттер частиц на паузу",
    "particles.stop": "(id [, clear]) останавливает эмиттер (при clear=true удаляет его частицы)",
    "particles.clear": "([id]) удаляет частицы эмиттера или все активные частицы",
    "particles.burst": "(id [, count]) → spawned. Мгновенный выброс частиц из эмиттера",
    "particles.set_enabled": "(id, bool) включает/выключает эмиттер частиц",
    "particles.preset": "(id, name) применяет встроенный пресет (drizzle, rain, downpour, snow, blizzard, leaves, dust, mist, fire, smoke, steam, sparks, embers, heat_haze, explosion, shockwave, water_splash, fountain, waterfall, ripple, bubbles, fireflies, magic, stars, confetti, petals)",
    "particles.spawn": "(pos, vel [, opts]) → spawned. Однократный спавн частиц в мировом пространстве без сущности (pos={x,y,z}, vel={vx,vy,vz})",
    "particles.effect": "(name, pos [, opts]) → spawned. Запускает готовый многослойный эффект в точке мира (например, \"explosion\", \"water_splash\", \"sparks\", \"smoke\", \"shockwave\"; opts: scale, dir)",
    "particles.count": "([id]) → число активных частиц (общих или у эмиттера)",
    # vehicle
    "vehicle.set_input": "(id, throttle, steer [, brake, handbrake]) задаёт управление транспортом из Lua (throttle -1..1, steer -1..1, brake/handbrake 0..1)",
    "vehicle.release_input": "(id) снимает скриптовый перехват управления транспортом",
    "vehicle.set_gear": "(id, gear [, clutch]) задаёт передачу (-1=R, 0=N, 1..6) и сцепление (0..1) в ручной КПП",
    "vehicle.state": "(id) → { active, speed, speed_kmh, forward_speed, rpm, gear, grounded_wheels, throttle, steer, brake, handbrake, pitch, roll, yaw, wheels_count } или nil",
    "vehicle.wheel": "(id, index) → телеметрия колеса с индекса 1 (grounded, suspension_length, compression, steer_angle, rotation_angle, angular_velocity, longitudinal_slip, lateral_slip, x/y/z, rx/ry/rz, contact_x/y/z)",
    "vehicle.set_player": "(id, enabled [, auto_camera]) включает/выключает прямое управление WASD + Space и автокамеру преследования",
    "vehicle.load_json": "(id, path) → ok [, err]. Загружает конфигурацию транспорта (корпус, двигатель, КПП, массив колёс) из JSON-файла проекта и пересобирает физику",
    "vehicle.flip": "(id) ставит перевёрнутый транспорт обратно на колёса",
    "vehicle.set_stunt": "(id, enabled [, max_pitch_roll_deg]) включает/выключает режим трюков (снимает или расширяет ограничение pitch/roll до 7..180° без пересборки физики, сохраняя боковой баланс на земле и восстанавливая исходный предел при выключении)",
    "vehicle.impulse": "(id, x, y, z) добавляет мировой импульс скорости (м/с, ограничение по модулю 20 м/с) динамическому телу транспорта — для прыжков, трамплинов и отдачи",
    "vehicle.torque": "(id, pitch_nm, yaw_nm, roll_nm) прикладывает физический крутящий момент (Н·м, ±5000 на ось) через Jolt AddTorque за один шаг физики: +pitch_nm поднимает нос (вилли/бэкфлип), +yaw_nm поворачивает влево (+Y), +roll_nm кренит вокруг локальной оси forward",
    "vehicle.air_spin": "(id, pitch_rate, yaw_rate, roll_rate) задаёт целевые угловые скорости (град/с, ±540) по локальной оси тангажа (+ = нос ВВЕРХ / вилли / бэкфлип), мировой вертикали Y (рыскание) и локальной оси крена (+ = вправо)",
    "vehicle.config": "(id, opts) создаёт/настраивает любой колёсный транспорт (1–16 колёс: велик, гироскутер, авто, грузовик и т.д.; поддерживает wheels, gear_ratios, reverse_gear_ratios, mass, max_torque, yaw_torque, max_pitch_roll, chassis_size/offset, com_offset, forward и др.)",
    "vehicle.list": "() → массив ID всех активных сущностей с компонентом Vehicle",
    # perf
    "perf.frame": "() → { fps, cpu_ms, gpu_ms, visible, occluded, batches, indirect_calls, lod_switches, geometry_mb }",
    "perf.passes": "() → { shadow_ms, opaque_ms, sky_ms, ground_ms, ao_ms, water_ms, fluid_ms, particles_ms, shafts_ms, bloom_ms, post_ms } — тайминги GPU-проходов последнего завершённого слота",
    "perf.memory": "() → { vram_used_mb, vram_budget_mb, vram_alloc_mb }",
    "perf.physics": "() → { static_bodies, dynamic_bodies, characters, contacts, steps, step_ms }",
    "perf.particles": "() → { count, emitters, step_ms }",
    "perf.fluid": "() → { count, emitters, step_ms }",
    "perf.entities": "() → { total, enabled, scripted, lua_ms }",
    "perf.gpu": "() → { name, width, height, vsync, present_mode }",
    # system
    "system.time": "() → Unix epoch seconds (double, субсекундная точность)",
    "system.date": "([fmt]) → таблица { year, month, day, hour, min, sec, wday, yday, isdst } или безопасная строка std::strftime (до 256 байт, проверка спецификаторов)",
    "system.uptime": "() → монотонные секунды с запуска процесса (steady_clock)",
    "system.platform": "() → \"windows\" | \"linux\" | \"macos\"",
    "system.cpu_count": "() → число логических ядер CPU",
    "system.screen_size": "() → { width, height } окна/рендера (или { 0, 0 } без движка)",
    "system.clipboard_get": "() → строка из буфера обмена (или \"\" без окна)",
    "system.clipboard_set": "(str) записывает строку в буфер обмена (лимит 64 КБ)",
    "system.random_seed": "() → целочисленный seed (steady_clock XOR random_device)",
    # env & light
    "env.get": "() → таблица текущего солнца (azimuth, elevation, strength), exposure, shadows и ключевых полей Environment",
    "env.set": "(table) обновляет в реальном времени любое подмножество полей солнца и Environment (snake_case и camelCase, безопасный clamp)",
    "env.preset": "(name_or_index) → bool. Переключает графический пресет по имени (без учёта регистра ASCII) или индексу с 1; в редакторе восстанавливается при Stop",
    "light.get": "(id) → { enabled, type, color, power, radius, inner_cone, outer_cone, shadows } или nil без компонента Light",
    "light.set": "(id, table) обновляет параметры Light в реальном времени (безопасный clamp; enabled управляет активностью сущности)",
    # deform
    "deform.set": "(id, opts) настраивает GPU-деформацию любого меша (куб, проп, персонаж): enabled, weight, squash, bend, bend_dir, twist, taper, wave_amp, wave_freq, wave_speed, wave_dir, jelly_freq, jelly_wobble, wobble_decay, stiffness, damping, min_y, max_y (углы в градусах)",
    "deform.jelly": "(id [, strength=0.45, freq=8, damping=5.5]) включает пружинный jelly/wobble-режим с мгновенным импульсом",
    "deform.impulse": "(id, x, y, z) добавляет импульс пружине jelly любого меша",
    "deform.get": "(id) → таблица текущего состояния деформации или nil",
    "deform.clear": "(id) выключает и удаляет деформацию (возврат к нулевой нагрузке на GPU)",
    # story
    "story.set": "(key, value) сохраняет bool, number, string или удаляет ключ при nil (общее для всех скриптов и сцен)",
    "story.get": "(key [, default]) → значение флага или default/nil",
    "story.has": "(key) → есть ли ключ в story",
    "story.clear": "() очищает все флаги story",
    "story.save": "() → bool. Сохраняет story в Saves/<GUID>/story.json (атомарно с ротацией резервных копий .bak1..bak3)",
    "story.load": "() → bool. Загружает флаги из Saves/<GUID>/story.json (с автовосстановлением из резервной копии при повреждении)",
    "story.all": "() → таблица со всеми текущими ключами и значениями",
    # camera
    "camera.position": "() → x, y, z текущей позиции камеры",
    "camera.rotation": "() → pitch, yaw, roll в градусах",
    "camera.forward": "() → единичный вектор направления взгляда dx, dy, dz",
    "camera.offset": "(x, y, z) задаёт локальное смещение камеры (присед, head-bob, отдача)",
    "camera.roll": "(deg) задаёт крен камеры в градусах (-89..89)",
    "camera.fov": "(deg) задаёт вертикальный FOV (20..130; 0 сбрасывает к базовому)",
    "camera.near": "([meters]) возвращает или задаёт ближнюю плоскость отсечения (0.005..5; 0 сбрасывает к базовой)",
    "camera.ortho": "([enabled [, size]]) → enabled, size. Включает/выключает истинную ортографическую проекцию Reverse-Z (size — полувысота в метрах)",
    "camera.shake": "(intensity [, duration]) запускает плавно затухающую тряску камеры",
    "camera.set": "(x, y, z [, yaw, pitch, roll]) включает прямой режим камеры (катсцена/дрон)",
    "camera.release": "() возвращает камеру под управление игрока",
    "camera.look_at": "(x, y, z) поворачивает камеру на мировую точку",
    "camera.world_to_screen": "(x, y, z) → nx, ny, visible, depth. Переводит мировую точку (double) в нормализованные экранные координаты [0..1] (поддерживает перспективу и ортографию)",
    "camera.screen_to_world": "(nx, ny [, depth]) → ox, oy, oz, dx, dy, dz. Строит мировой луч (или точку на глубине depth) из нормализованных экранных координат [0..1] (перспектива и ортография)",
    "camera.spline_eval": "(points, t [, loop]) → x, y, z, yaw, pitch, roll, fov. Вычисляет точку сплайна Catmull-Rom в double-точности (углы — по кратчайшей дуге)",
    "camera.play_spline": "(points, duration [, opts]) запускает катсцену/рельсовую камеру по Catmull-Rom сплайну (opts: loop, ease='linear'|'smooth', look_at, look_at_entity, auto_release)",
    "camera.stop_spline": "([release=true]) останавливает проигрывание сплайна камеры",
    "camera.pause_spline": "([paused=true]) ставит на паузу или возобновляет сплайн камеры",
    "camera.spline_state": "() → { active, paused, t, duration, loop }",
    "camera.dof": "([focus [, blur]]) → focus, blur. Возвращает/меняет фокус (метры) и размытие глубины резкости в Environment",
    "camera.autofocus": "([enabled [, maxDist [, speed]]]) → enabled, maxDist, speed, currentFocus. Автофокус DoF через Jolt raycast по центру камеры",
    "camera.create_target": "(width, height) → handle (0 при ошибке). Создаёт offscreen RenderTarget (VMA RGBA8+D32, до 8 целей)",
    "camera.destroy_target": "(handle) отложенно освобождает RenderTarget",
    "camera.render_target": "(handle, x, y, z, yaw, pitch [, roll, fov, orthoSize]) → uiTextureId. Ставит в очередь рендер дополнительной камеры (CCTV/PiP/миникарта) на текущий кадр",
    "camera.target_texture": "(handle) → uiTextureId для вывода в ui.image({ texture_id = ... })",
    "camera.split_screen": "(viewsTable | nil) включает split-screen на 2–4 камеры ({ pos, yaw, pitch, roll, fov, ortho, ortho_size, rect={x,y,w,h} }); nil/пустая таблица выключает",
    # ui (legacy + universal UI widgets, themes, layout, animations)
    "ui.crosshair": "(enabled [, size, gap, r, g, b, a]) включает/настраивает прицел по центру",
    "ui.subtitle": "(text [, speaker, duration]) показывает субтитр с именем говорящего и затуханием (пусто/nil очищает)",
    "ui.prompt": "(text) показывает подсказку взаимодействия над нижней частью экрана (пусто/nil очищает)",
    "ui.text": "(id, x, y, text [, size, r, g, b, a]) или ({id, text, ...}) рисует текст (legacy или универсальный виджет)",
    "ui.bar": "(id, x, y, w, h, value [, r, g, b, a]) рисует полоску (здоровье/выносливость), value 0..1",
    "ui.choice": "(title, optionsTable) открывает меню выбора (до 9 пунктов; клик или 1..9 / Up / Down / Enter). Вызывает on_choice(index, label)",
    "ui.clear": "([\"mine\"]) очищает все элементы HUD/UI (или только виджеты текущего скрипта при \"mine\")",
    "ui.button": "(props) → id. Кнопка с полной кастомизацией состояний, иконкой, тенями, градиентами и nine-slice",
    "ui.image_button": "(props) → id. Кнопка с изображением и состояниями",
    "ui.rich_text": "(props) → id. Форматированный текст ([color=#HEX], [b], [size=N])",
    "ui.image": "(props) → id. Изображение (PNG/JPG, stretch/cover/contain, tint, nine-slice)",
    "ui.panel": "(props) → id. Панель / контейнер (layout: none/horizontal/vertical/grid, children, clip, scroll)",
    "ui.slider": "(props) → id. Ползунок (value, min, max, step, show_value, format, on_change)",
    "ui.checkbox": "(props) → id. Чекбокс (checked, text, on_change)",
    "ui.toggle": "(props) → id. Переключатель-тумблер (checked, text, on_change)",
    "ui.dropdown": "(props) → id. Выпадающий список (items, selected_index, on_change)",
    "ui.radio": "(props) → id. Радиокнопка (group, checked, text, on_change)",
    "ui.input": "(props) → id. Текстовое поле UTF-8/кириллица (placeholder, password, max_length, on_change, on_submit)",
    "ui.progress": "(props) → id. Индикатор прогресса (value, min, max, text, show_value, gradient)",
    "ui.scroll": "(props) → id. Прокручиваемая область со скроллбаром и clipping",
    "ui.list": "(props) → id. Список выбираемых элементов (items, selected_index, on_change, on_click)",
    "ui.tabs": "(props) → id. Вкладки (items/tabs, active_tab, on_change; поддержка LB/RB на геймпаде)",
    "ui.tooltip": "(props) → id. Всплывающая подсказка для виджета (target, text)",
    "ui.modal": "(props) → id. Модальное окно с затемнением фона, кнопкой закрытия, ESC и on_close",
    "ui.separator": "(props) → id. Горизонтальный или вертикальный разделитель",
    "ui.theme": "(table | name) устанавливает тему проекта (таблица) или переключает на зарегистрированную тему по имени",
    "ui.register_theme": "(name, table) регистрирует именованную тему для переключения в рантайме",
    "ui.get_theme": "() → имя активной темы",
    "ui.style": "(name, table) регистрирует переиспользуемый именованный стиль (поддерживает состояния)",
    "ui.set": "(id, props) → bool. Обновляет свойства/стили/callbacks существующего виджета",
    "ui.get": "(id) → table|nil. Возвращает состояние и вычисленный rect виджета",
    "ui.show": "(id) показывает виджет (или открывает modal)",
    "ui.hide": "(id) скрывает виджет (или закрывает modal)",
    "ui.remove": "(id) → bool. Удаляет виджет и всех его потомков",
    "ui.exists": "(id) → bool. Проверяет существование виджета",
    "ui.focus": "([id]) устанавливает фокус ввода на виджет (nil сбрасывает фокус)",
    "ui.blur": "() снимает фокус с текущего виджета",
    "ui.get_focused": "() → id|nil. ID виджета в фокусе",
    "ui.blocks_input": "() → bool. Перехватывает ли UI игровой ввод",
    "ui.viewport": "() → vw, vh, scale, virtualW, virtualH. Параметры viewport и масштабирования",
    "ui.release_unused": "() планирует освобождение неиспользуемых UI-текстур и шрифтов",
    "ui.animate": "(id, props, duration [, easing, delay, onComplete]) плавная анимация числовых и цветовых свойств (работает при паузе)",
    "ui.fade_in": "(id [, duration, easing, delay, onComplete]) плавное появление (opacity 0 → 1)",
    "ui.fade_out": "(id [, duration, easing, delay, onComplete]) плавное исчезновение (opacity → 0)",
    "ui.slide": "(id, dx, dy [, duration, easing, delay, onComplete]) смещение с анимацией",
    "ui.scale": "(id, targetScale [, duration, easing, delay, onComplete]) анимация масштаба",
    "ui.stop_anim": "(id) останавливает все активные анимации виджета",
    # game
    "game.pause": "() ставит игру на паузу (физика и симуляция стоп; UI, ввод и анимации работают)",
    "game.resume": "() снимает игру с паузы",
    "game.is_paused": "() → bool. Находится ли игра на паузе",
    "game.quit": "() завершает игру (в Play Mode возвращает в редактор)",
    "game.restart_scene": "() перезапускает текущую сцену",
    "game.time_scale": "([scale]) задаёт/возвращает масштаб времени симуляции (0..10)",
    "game.is_loading": "() → bool. Выполняется ли асинхронная загрузка сцены",
    "game.load_progress": "() → 0..1. Прогресс асинхронной загрузки сцены",
    "game.load_status": "() → string. Текст текущего этапа загрузки сцены",
    "game.load_error": "() → string. Текст ошибки загрузки сцены (или пусто)",
    "game.load_scene_async": "(path) запускает асинхронную загрузку сцены .frproj (с прогрессом для загрузочного экрана)",
    # settings
    "settings.get": "(key [, default]) → значение настройки (включая пользовательские ключи)",
    "settings.set": "(key, value) изменяет настройку (width, height, window_mode, fullscreen, vsync, fps_limit, volume, sensitivity, fov, shadows, exposure, bloom, fxaa, motion_blur, auto_exposure, tone_map и т.д.)",
    "settings.apply": "() применяет настройки к движку, окну, звуку и вводу",
    "settings.save": "() → bool. Атомарно сохраняет настройки в Saves/<GUID>/settings.json",
    "settings.load": "() → bool. Загружает и применяет настройки из Saves/<GUID>/settings.json",
    "settings.resolutions": "() → массив {width, height, refresh} доступных видеорежимов монитора",
    "settings.graphics_presets": "() → массив имён доступных графических пресетов",
    # input extensions
    "input.cursor_visible": "([bool]) задаёт/возвращает видимость курсора",
    "input.cursor_locked": "([bool]) задаёт/возвращает захват (lock) курсора",
    "input.sensitivity": "([val]) задаёт/возвращает чувствительность мыши",
    "input.bind": "(action, keyName) переназначает клавишу действия (forward/backward/left/right/jump/sprint/interact/pause)",
    "input.get_bind": "(action) → keyName|nil",
    "input.binds": "() → таблица всех назначений клавиш",
    "input.reset_binds": "() сбрасывает управление к значениям по умолчанию",
    "input.listen_key": "(cb | nil) захватывает следующее нажатие клавиши и передаёт её имя в cb(keyName)",
    # audio
    "audio.play": "(path [, volume, loop]) → handle (0 при ошибке). Воспроизводит WAV, потоковые Ogg Vorbis и MP3 относительно проекта/скрипта",
    "audio.play_3d": "(path, x, y, z [, volume, maxDist, loop]) → handle. 3D-звук с затуханием и стереопанорамой",
    "audio.stop": "(handle) останавливает звук по handle",
    "audio.stop_all": "() останавливает все активные звуки",
    "audio.volume": "([value]) задаёт/возвращает общую громкость (0..1)",
}

def extract_reg_names(source: str, var_name: str):
    marker = f"luaL_Reg {var_name}[]"
    if marker not in source:
        return set()
    block = source.split(marker, 1)[1].split("{nullptr", 1)[0]
    return set(re.findall(r'\{\s*"([a-z][a-z0-9_]*)"\s*,', block))

lines = [
    '# Lua API · FarReach 0.6',
    '',
    'Справочник собирается из кода привязок при сборке редактора.',
    '',
    'В Lua ID сущности может быть равен 0. В MCP и иерархии редактора нумерация с 0. Для поиска из скрипта используйте world.find или world.tagged.',
    '',
    '## События, модули и данные',
    '',
    '- `require("path")` подключает общий `.lua` модуль относительно каталога скрипта или корня проекта (выход за пределы проекта через `..` запрещён). Поддерживаются пути вида `"lib/math"`, `"lib/math.lua"`, `"lib.math"` и `"lib/init.lua"`, кэширование в текущей сессии и горячая перезагрузка при изменении модуля на диске. Экспорт игры копирует статически указанные модули, сцены и аудио в `Data/`.',
    '- `start()` вызывается при загрузке, `on_reload()` после горячей замены. В `state` сохраняются простые значения со строковыми ключами.',
    '- `update(dt)` вызывается за кадр, `fixed_update(dt)` перед физикой. В конце кадра после физики и IK вызывается `late_update(dt)`. Для слежения камеры используйте здесь `entity.render_position()`, а для логики — `entity.position()`. Время в секундах. Смена тела применяется в начале шага.',
    '- `on_message(from, topic, text)` получает сообщения. `on_choice(index, label)` вызывается после выбора пункта в `ui.choice` (индекс с 1).',
    '- `on_collision_enter(other)`, `on_collision_stay(other)`, `on_collision_exit(other)` и аналогичные `on_trigger_enter`, `on_trigger_stay`, `on_trigger_exit` получают ID второго объекта после шага Jolt.',
    '- `world.self` содержит ID владельца. `params` содержит числовые параметры инспектора.',
    '- `input` содержит `x`, `y`, `look_x`, `look_y`, `jump`, `sprint`, `fire`, а также функции `input.key(name)`, `input.key_down(name)` (удержание) и `input.key_pressed(name)` (нажатие в этом кадре). Поддерживаются `"a".."z"`, `"0".."9"`, `"e"`, `"r"`, `"f"`, `"q"`, `"tab"`, `"ctrl"`, `"alt"`, `"shift"`, `"space"`, `"enter"`, `"esc"`, `"up"`, `"down"`, `"left"`, `"right"`, `"backspace"`, `"f1".."f12"`.',
    '- Изменяемые поля `world.set` — `name`, `tag`, `enabled`, `position`, `rotation`, `spin`, `scale`, `light`, `color`, `power`, `velocity`, `trigger`, `size`, `offset`, `mass`, `collider` (`box`, `sphere`, `capsule`, `cylinder`, `convex`, `compound` для static/dynamic; `mesh` и `heightfield` только для static) и `body`. Типы `body` — `none`, `static`, `dynamic`. Поле `guid` доступно для чтения. Форма активного персонажа фиксируется до Stop.',
    '- Для сохранения мира храните данные в `state` (числа, строки, bool, таблицы со строковыми или целочисленными ключами, без циклов). Между загрузками сохраняйте GUID. Числовые ID действуют только пока объект загружен. У объектов чанка `start` вызывается при каждом входе. Используйте `state.n = state.n or 0` для начального значения.',
    '- В одной VM на Game у каждого объекта свои _ENV, state, модули и обработчики UI. Таймеры и корутины принадлежат объекту и сбрасываются при перезагрузке скрипта. Сохранения `world.slot` и `story.save()` хранятся в `Saves/<GUID>` рядом с проектом или сборкой.',
    '',
]

# entity & world
for namespace, file in [('entity', 'scripts'), ('world', 'world_api')]:
    source = (root / 'game' / f'{file}.cpp').read_text(encoding='utf-8-sig')
    names = extract_reg_names(source, 'api')
    names.update(re.findall(r'function world\.([a-z_]+)\(', source))
    lines.extend(['## ' + namespace, '', '| Вызов | Аргументы и результат |', '|---|---|'])
    for name in sorted(names):
        lines.append(f'| `{namespace}.{name}` | {summary[name]} |')
    lines.append('')

# story, camera, ui, game, settings, input(ext), audio
story_src = (root / 'game' / 'story_api.cpp').read_text(encoding='utf-8-sig')
ui_widgets_src = (root / 'game' / 'ui_lua_widgets.cpp').read_text(encoding='utf-8-sig')
ui_settings_src = (root / 'game' / 'ui_lua_settings.cpp').read_text(encoding='utf-8-sig')
ui_game_src = (root / 'game' / 'ui_lua_game.cpp').read_text(encoding='utf-8-sig')
for namespace, src, var in [
    ('story', story_src, 'storyApi'),
    ('camera', story_src, 'cameraApi'),
    ('audio', story_src, 'audioApi'),
    ('nav', (root / 'game' / 'nav_api.cpp').read_text(encoding='utf-8-sig'), 'navApi'),
    ('water', (root / 'game' / 'water_api.cpp').read_text(encoding='utf-8-sig'), 'waterApi'),
    ('fluid', (root / 'game' / 'fluid_api.cpp').read_text(encoding='utf-8-sig'), 'fluidApi'),
    ('particles', (root / 'game' / 'particles_api.cpp').read_text(encoding='utf-8-sig'), 'particlesApi'),
    ('vehicle', (root / 'game' / 'vehicle_api.cpp').read_text(encoding='utf-8-sig'), 'vehicleApi'),
    ('perf', (root / 'game' / 'perf_api.cpp').read_text(encoding='utf-8-sig'), 'perfApi'),
    ('system', (root / 'game' / 'system_api.cpp').read_text(encoding='utf-8-sig'), 'systemApi'),
    ('env', (root / 'game' / 'env_api.cpp').read_text(encoding='utf-8-sig'), 'envApi'),
    ('light', (root / 'game' / 'env_api.cpp').read_text(encoding='utf-8-sig'), 'lightApi'),
    ('deform', (root / 'game' / 'deform_api.cpp').read_text(encoding='utf-8-sig'), 'deformApi'),
]:
    names = extract_reg_names(src, var)
    lines.extend(['## ' + namespace, '', '| Вызов | Аргументы и результат |', '|---|---|'])
    for name in sorted(names):
        lines.append(f'| `{namespace}.{name}` | {summary[f"{namespace}.{name}"]} |')
    lines.append('')

ui_names = extract_reg_names(story_src, 'uiApi') | extract_reg_names(ui_widgets_src, 'uiWidgets')
lines.extend(['## ui', '', 'Подробное руководство по темам, вёрстке, стилям и анимациям — в [UI.md](UI.md).', '', '| Вызов | Аргументы и результат |', '|---|---|'])
for name in sorted(ui_names):
    lines.append(f'| `ui.{name}` | {summary[f"ui.{name}"]} |')
lines.append('')

for namespace, src, var in [('game', ui_game_src, 'gameApi'), ('settings', ui_settings_src, 'settingsApi')]:
    names = extract_reg_names(src, var)
    lines.extend(['## ' + namespace, '', '| Вызов | Аргументы и результат |', '|---|---|'])
    for name in sorted(names):
        lines.append(f'| `{namespace}.{name}` | {summary[f"{namespace}.{name}"]} |')
    lines.append('')

input_names = extract_reg_names(ui_game_src, 'inputExt')
lines.extend(['## input (дополнения)', '', '| Вызов | Аргументы и результат |', '|---|---|'])
for name in sorted(input_names):
    lines.append(f'| `input.{name}` | {summary[f"input.{name}"]} |')
lines.append('')

lines.append("""## Скелетная анимация, Root Motion и IK

Подробное руководство с примерами — в [Animation.md](Animation.md).

GLB/glTF с skin и до восьми влияний на вершину. Имена костей и клипов сохраняются при импорте.
Выбранный клип запускается с начала в Play и в сборке. Пауза предпросмотра в проект не записывается.
Без клипа или при неизвестном имени используется исходная поза.

### Воспроизведение и Root Motion (`animation.*`)

- `animation.play(id, "Walk", true, 0.15)` — запустить клип (цикл, длительность Crossfade).
- `animation.stop(id, 0.15)` — переход к исходной позе.
- `animation.morph(id, indexOrName, weight)` — вес morph target по индексу (с 1) или по имени из glTF `targetNames`; `nil` снимает переопределение.
- `animation.morphs(id)` → массив уникальных имён morph target у мешей сущности.
- `animation.clear_morphs(id)` — сбрасывает все переопределения morph target (по индексу и по имени).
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
- `animation.bone_offset(id, boneName, {pos={x,y,z}, rot={rx,ry,rz}, scale={sx,sy,sz}, weight=1, space="local"|"model", additive=true})` — процедурное смещение/переопределение любой кости после клипа и IK (распространяется на дочерние кости и сокеты).
- `animation.clear_bone_offsets(id [, boneName])` — снять смещение одной кости или очистить все.
- `animation.bone_offsets(id)` — список активных процедурных смещений костей.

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
""")

lines.append("""## Пример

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
""")

(root / 'docs' / 'Lua.md').write_text('\n'.join(lines), encoding='utf-8')
