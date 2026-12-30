# Анимация, Root Motion и Inverse Kinematics (FarReach 0.6)

Руководство по скелетной анимации, извлечению Root Motion, решению Inverse Kinematics (IK), сокетам, событиям анимаций и настройке в редакторе.

---

## 1. Архитектура и порядок обработки кадра

CPU рассчитывает скелетную позу один раз на сущность (независимо от видимости, числа мешей и прохода теней), а GPU выполняет скиннинг через Vulkan SSBO.

Последовательность обработки в `Game`:
1. Обновление времени анимаций (`fixed timestep` 60 Гц, независимо от FPS).
2. Выборка и смешивание локальной позы (`PoseSampler`, STEP / LINEAR / CUBICSPLINE, Crossfade).
3. Извлечение `RootMotion` (и удаление применённых осей из визуальной позы) + проверка `AnimationEvents`.
4. Физический шаг Jolt (`CharacterVirtual::ExtendedUpdate` для режима `character`, учитывая стены, склоны, гравитацию и скорость платформы).
5. Вычисление model-space и world-space трансформаций костей (с сохранением `double precision` мировых координат).
6. Детерминированный стек IK:
   - `FootPlacement` (raycast через Jolt, коррекция таза, ориентация стоп, foot locking, отключение в прыжке/падении)
   - `TwoBoneIK` и `HandIK`
   - `FabrikIK`
   - `LookAtIK`
7. Обновление зависимых костей и `Sockets` (перенос прикреплённых сущностей).
8. Формирование финальной палитры `global[j] * inverseBind[j]`.
9. Передача готовой палитры через `Draw::skinPalette` в основной проход и карту теней без повторных вычислений.

Модули ядра (`include/` + `src/`):
- `BoneMapping` — автоматическое и ручное сопоставление костей (Mixamo, UE, Unity, Blender, нестандартные риги).
- `RootMotion` — извлечение дельты перемещения/поворота, зацикливание, отрицательная скорость, Crossfade, защита от телепортации, траектория.
- `IK` (`ik_two_bone.cpp`, `ik_fabrik.cpp`, `ik_look_at.cpp`, `ik_foot_placement.cpp`) — аналитические и итеративные солверы.
- `AnimationEvents` — срабатывание событий по времени клипа с поддержкой циклов и отрицательной скорости.
- `Sockets` — привязка объектов к костям после применения IK.
- `AnimationSystem` — единая оркестрация и `AnimationLodConfig` (визуальный LOD не отключает Root Motion).

---

## 2. Root Motion

### Режимы
- `disabled` (`Disabled`) — обычное воспроизведение без извлечения движения.
- `extract` (`ExtractOnly`) — только извлечение дельт для Lua (`animation.root_delta`, `animation.root_velocity`).
- `transform` (`ApplyToTransform`) — прямое применение к `Transform` (для нефизических объектов).
- `character` (`ApplyToCharacter`) — перемещение через Jolt `CharacterVirtual` с учётом столкновений, стен, склонов и гравитации.

> Для сущностей с `Body::Character` режим `transform` автоматически направляется через Jolt `CharacterVirtual`, чтобы никогда не перемещать физического персонажа напрямую через `Transform`.

### Пример Lua

```lua
function start()
    animation.play(world.self, "Walk", true, 0.15)
    animation.root_motion(world.self, {
        enabled = true,
        mode = "character",
        bone = "Root", -- пусто = автоопределение
        x = true,
        y = false,     -- вертикальная раскачка остаётся визуальной
        z = true,
        rotation = true,
        weight = 1.0
    })
end

function update(dt)
    local dx, dy, dz, dyaw = animation.root_delta(world.self)
    local vx, vy, vz, yawRate = animation.root_velocity(world.self)
end
```

---

## 3. Inverse Kinematics (IK)

### Two-Bone IK и Hand IK

```lua
ik.two_bone(world.self, {
    id = "right_arm",
    root = "UpperArm_R",
    mid = "Forearm_R",
    tip = "Hand_R",
    target = {1.0, 1.5, 0.0},
    pole = {0, 0, -1},
    weight = 1.0,
    smoothing = 14.0,
    space = "world", -- или "local"
    stretch = false
})

-- Привязка руки к объекту (дверь, рычаг, предмет) с локальным смещением
local lever = world.find("Lever")
if lever then
    ik.hand(world.self, {
        id = "left_hand_lever",
        root = "UpperArm_L",
        mid = "Forearm_L",
        tip = "Hand_L",
        target_entity = lever,
        local_offset = {0, 0.1, 0},
        weight = 1.0
    })
end
```

### FABRIK

```lua
ik.fabrik(world.self, {
    id = "tail",
    bones = {"Tail_01", "Tail_02", "Tail_03", "Tail_04"},
    target = {0.5, 1.1, -0.8},
    limits = {45, 45, 45}, -- макс. угол отклонения сустава (град.)
    tolerance = 0.005,
    iterations = 12,
    weight = 0.9
})
```

### Look-At IK

```lua
ik.look_at(world.self, {
    id = "head",
    bones = {"Neck", "Head"},
    bone_weights = {0.35, 0.65},
    target = {0, 1.8, 5},
    max_yaw = 75,
    max_pitch = 45,
    forward = {0, 0, 1},
    up = {0, 1, 0},
    weight = 0.85,
    smoothing = 10.0
})
```

### Foot Placement IK

```lua
ik.foot_placement(world.self, {
    enabled = true,
    pelvis = "Hips",
    left = {"LeftUpLeg", "LeftLeg", "LeftFoot"},
    right = {"RightUpLeg", "RightLeg", "RightFoot"},
    ray_length = 1.0,
    foot_offset = 0.08,
    smoothing = 12.0,
    max_pelvis_drop = 0.45,
    max_tilt = 45.0,
    foot_locking = true,
    lock_break_dist = 0.35
})

-- Необязательное управление фазами контакта стоп (для foot locking)
ik.foot_contact(world.self, true, false)
```

### Динамическое управление

```lua
ik.set_target(world.self, "right_arm", 1.2, 1.4, 0.3)
ik.set_pole(world.self, "right_arm", 0, 0.5, -1)
ik.set_weight(world.self, "right_arm", 0.5, 8.0) -- плавное изменение веса
ik.enable(world.self, "right_arm", false)
ik.remove(world.self, "right_arm")
ik.clear(world.self)
```

---

## 4. События анимаций, сокеты и интроспекция

```lua
animation.add_event(world.self, "Walk", 0.25, "footstep", "left")
animation.add_event(world.self, "Walk", 0.75, "footstep", "right")

function on_animation_event(name, clip, time, payload)
    if name == "footstep" then
        audio.play("sfx/step.wav", 0.5)
    end
end

-- Сокет на правой руке и привязка меча
animation.socket(world.self, "weapon", "RightHand", 0, 0.05, 0, 0, 90, 0)
local sword = world.find("Sword")
if sword then
    animation.attach_socket(sword, world.self, "weapon")
end

-- Получение позиции и поворота любой кости (мировые координаты double)
local hx, hy, hz, rx, ry, rz = animation.bone_transform(world.self, "Head")
```

---

## 5. Редактор

В инспекторе объекта с анимированной моделью доступны секции:
- **Root Motion** — режим, корневая кость (с автоопределением), оси X/Y/Z/Поворот, вес.
- **Humanoid Bone Mapping** — автосопоставление (`Автосопоставление костей`) и ручной выбор любой кости скелета.
- **Inverse Kinematics (IK)** — добавление/удаление `Two-Bone`, `Hand`, `FABRIK`, `Look-At`, настройка целей, ограничений и кнопка «Двигать цель Gizmo» для перемещения цели во вьюпорте.
- **Foot Placement IK** — лучи, смещение стоп, опускание таза, foot locking.
- **Сокеты (Sockets)** и **События анимаций**.

В меню вьюпорта «Сетка» доступны переключатели визуализации:
- Скелет, Имена костей, IK цели и pole, Лучи ног (Foot IK), Траектория Root Motion.

Все настройки сохраняются в `.frproj`, поддерживают Undo/Redo, Play/Stop и экспорт игры (`Export`). Предпросмотр анимации в редакторе не меняет сохранённый `Transform` объекта.

## 6. Несколько персонажей, несколько Skin и автопривязка

- **Несколько Character Controller:** каждая сущность с `Body::Character` получает независимый `JPH::CharacterVirtual` в едином мире Jolt с взаимными столкновениями (`CharacterVsCharacterCollisionSimple`). Пользовательский ввод и камера привязаны только к активному игроку; NPC управляются через Lua и Root Motion. Переключить игрока можно через `world.set_player(npcId)` (текущий ID возвращает `world.player()`).
- **Несколько Skin одной модели:** тело, одежда и волосы с разными наборами костей и `inverseBind` получают независимые палитры матриц (ключ — точный указатель `Skin*`), при этом общая поза `Rig` рассчитывается один раз на сущность.
- **Автоматическая привязка скелетов:** сигналы EnTT (`AssetRef`) автоматически регистрируют и освобождают скелеты при создании, `world.spawn`/клонировании, замене модели, загрузке/переключении сцен и удалении сущности без сброса состояния уже играющих персонажей.
