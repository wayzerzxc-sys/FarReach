# Анимация FarReach

## Быстрый выбор для агента

| Задача | С чего начать | Что проверить |
|---|---|---|
| Проиграть клип | `animation.play(id, "Walk", true, 0.15)` | Имя из `animation.clips(id)`, переход в секундах |
| Вести персонажа движением из клипа | `animation.root_motion`, режим `"character"` | Есть `CharacterController` и движущаяся корневая кость |
| Вести NPC по маршруту | `world.find_path` → `world.follow_path` в `fixed_update` | Клип ходьбы на месте, Root Motion выключен |
| Поставить ноги на склон, направить взгляд | `ik.foot_placement`, `ik.look_at` | Имена из `animation.bones(id)`, коллайдеры под ногами |
| Синхронизировать звук и предмет в руке | `animation.add_event`, `animation.socket`, `animation.attach_socket` | Время события в секундах, положение сокета после IK |
| Управлять мимикой | Канал `weights` в glTF или `animation.morph(id, 1, weight)` | Номер цели с 1, `nil` возвращает управление клипу |
| Переключить персонажа на физику | `world.ragdoll(id, true)` и `world.ragdoll(id, false)` | Привязанный скелет, равномерный масштаб, результат `true` |

В Lua `id` — идентификатор живой сущности, например `world.self`. В [MCP](MCP.md) используйте GUID и запрос `system_invoke(name="animation", action="skeleton", arguments={"entity": guid})`. Он возвращает `hasRig`, `bones` и `clips`. Подставляйте имена из конкретной модели.

После загрузки сцены или `world.spawn` привязка скелета может завершиться позже `start()`. Если список костей пуст, повторите проверку после загрузки ассетов. Для моделей без скелета с анимированными весами см. раздел 7. Сигнатуры собраны в [Lua.md](Lua.md), готовый сценарий движения NPC — в [Gameplay.md](Gameplay.md). Примеры ниже независимы. Встраивайте их в существующие обработчики, чтобы второе объявление функции не заменило первое.

## 1. Архитектура и порядок обработки кадра

CPU вычисляет общую позу один раз для каждого `Rig` сущности с учётом LOD. Несколько мешей могут использовать эту позу. GPU выполняет скиннинг через Vulkan SSBO. Ниже приведён обычный путь для скелетного клипа. При активном ragdoll источником позы служит Jolt (раздел 8).

Последовательность обработки в `Game`

1. Обновление времени анимаций (`fixed timestep` 60 Гц, независимо от FPS).
2. Выборка и смешивание локальной позы (`PoseSampler`, STEP / LINEAR / CUBICSPLINE, Crossfade).
3. Извлечение `RootMotion` (и удаление применённых осей из визуальной позы) + проверка `AnimationEvents`.
4. Физический шаг Jolt (`CharacterVirtual::ExtendedUpdate` для режима `character`, учитывая стены, склоны, гравитацию и скорость платформы).
5. Вычисление model-space и world-space трансформаций костей (с сохранением `double precision` мировых координат).
6. Стек IK в порядке применения
   - `FootPlacement` (raycast через Jolt, коррекция таза, ориентация стоп, foot locking, отключение в прыжке/падении)
   - `TwoBoneIK` и `HandIK`
   - `FabrikIK`
   - `LookAtIK`
7. Обновление зависимых костей и `Sockets` (перенос прикреплённых сущностей).
8. Формирование финальной палитры `global[j] * inverseBind[j]`.
9. Передача готовой палитры через `Draw::skinPalette` в основной проход и карту теней без повторных вычислений.

Модули ядра (`include/` + `src/`)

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

### Как избежать двойного движения

Для ходьбы по NavMesh выберите клип на месте и задайте `animation.root_motion(world.self, {enabled=false, mode="disabled"})`. Сохраните путь и индекс следующей точки между вызовами `fixed_update(dt)`. Вызов `index, arrived = world.follow_path(path, index, 3)` уже управляет персонажем. Одновременная подача движения из клипа может исказить скорость и траекторию. Если длину шага задаёт сам клип, используйте режим `"character"` и на это время приостановите следование пути.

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

Каждый вызов `animation.add_event` добавляет событие в список. Если события уже записаны в `AnimationConfig.events`, используйте только обработчик. Для примера нужны клип `Walk`, кость `RightHand`, объект `Lantern` и файл `sfx/step.wav` в проекте.

```lua
function start()
    animation.add_event(world.self, "Walk", 0.25, "footstep", "left")
    animation.add_event(world.self, "Walk", 0.75, "footstep", "right")
    animation.socket(world.self, "grip", "RightHand", 0, 0.05, 0, 0, 90, 0)
    local lamp = world.find("Lantern")
    if lamp then animation.attach_socket(lamp, world.self, "grip") end
    animation.play(world.self, "Walk", true, 0.15)
end

function on_animation_event(name, clip, time, payload)
    if name == "footstep" then
        audio.play("sfx/step.wav", 0.5)
    end
end

function late_update(dt)
    local x, y, z, rx, ry, rz = animation.bone_transform(world.self, "RightHand")
    if x == nil then return end
    -- Мировая позиция и углы Эйлера в градусах после физики и IK.
    -- Для точки хвата с учётом смещения используйте
    -- animation.socket_transform(world.self, "grip").
end
```

---

## 5. Редактор

В инспекторе объекта с анимированной моделью доступны следующие секции.

- **Root Motion** — режим, корневая кость (с автоопределением), оси X/Y/Z/Поворот, вес.
- **Humanoid Bone Mapping** — автосопоставление (`Автосопоставление костей`) и ручной выбор любой кости скелета.
- **Inverse Kinematics (IK)** — добавление/удаление `Two-Bone`, `Hand`, `FABRIK`, `Look-At`, настройка целей, ограничений и кнопка «Двигать цель Gizmo» для перемещения цели во вьюпорте.
- **Foot Placement IK** — лучи, смещение стоп, опускание таза, foot locking.
- **Сокеты (Sockets)** и **События анимаций**.

В меню вьюпорта «Сетка» доступны переключатели визуализации.

- Скелет, Имена костей, IK цели и pole, Лучи ног (Foot IK), Траектория Root Motion.

В `.frproj` сохраняются настройки клипа и `AnimationConfig`, включая привязки костей, IK, сокеты, события и LOD. Предпросмотр не меняет сохранённый `Transform`. Текущая поза, время предпросмотра, ручные веса из Lua и активный ragdoll относятся к сеансу. Для воспроизводимого старта задайте нужные значения в модели или в скрипте проекта.

## 6. Несколько персонажей, несколько Skin и автопривязка

- **Несколько Character Controller.** каждая сущность с `Body::Character` получает независимый `JPH::CharacterVirtual` в едином мире Jolt с взаимными столкновениями (`CharacterVsCharacterCollisionSimple`). Пользовательский ввод и камера привязаны только к активному игроку. NPC управляются через Lua и Root Motion. Переключить игрока можно через `world.set_player(npcId)` (текущий ID возвращает `world.player()`).
- **Несколько Skin одной модели.** тело, одежда и волосы с разными наборами костей и `inverseBind` получают независимые палитры матриц (ключ — точный указатель `Skin*`), при этом общая поза `Rig` рассчитывается один раз на сущность.
- **Автоматическая привязка скелетов.** сигналы EnTT (`AssetRef`) автоматически регистрируют и освобождают скелеты при создании, `world.spawn`/клонировании, замене модели, загрузке/переключении сцен и удалении сущности без сброса состояния уже играющих персонажей.

## 7. Импорт glTF / GLB и morph targets

| Данные модели | Поддержка и условия импорта |
|---|---|
| Геометрия | Треугольники. Поддерживаются разреженные аксессоры (`sparse`). Для импорта подготовьте файл без обязательных расширений (`extensionsRequired`). |
| UV | `TEXCOORD_0` и `TEXCOORD_1`. Для текстур base color, metallic/roughness, normal, occlusion и emissive можно выбрать `texCoord` отдельно. При `texCoord: 1` у примитива нужен второй набор UV. Тени с альфа-маской используют UV base color. |
| Скиннинг | `JOINTS_0` + `WEIGHTS_0` и дополнительная пара `JOINTS_1` + `WEIGHTS_1`. До восьми влияний **на вершину**. Веса обоих наборов нормализуются вместе. |
| Morph targets | Дельты `POSITION`, `NORMAL`, `TANGENT`. Приоритет у `node.weights`, затем у `mesh.weights`. При отсутствии обоих используются нули. |
| Анимация весов | Каналы `weights` с интерполяцией `STEP`, `LINEAR` или `CUBICSPLINE`. Учитываются время клипа, зацикливание, скорость и плавный переход между клипами. |

### Временное выражение лица

Проверьте порядок целей в исходном меше. В примере первая цель отвечает за улыбку. Пока игрок держит E, вес равен 0,7. При отпускании клавиши управление возвращается клипу.

```lua
function update(dt)
    local held = input.key_down("e")
    if held ~= state.smiling then
        animation.morph(world.self, 1, held and 0.7 or nil)
        state.smiling = held
    end
end
```

- Lua использует номер с 1. Заданное число заменяет вес цели для всех примитивов этой сущности с таким номером. Если у одежды тоже есть цель № 1, она тоже изменится. Выбора по имени и запроса списка целей в Lua нет.
- `0` фиксирует вес на нуле. `nil` снимает переопределение и возвращает текущее значение канала или исходный вес. Движок не ограничивает вес диапазоном 0…1. Lua принимает индексы 1…65536. Если у меша нет цели с допустимым номером, видимого эффекта не будет.
- Модель с morph targets может работать без скелета. В этом случае списки `animation.bones` и `animation.clips` в Play могут быть пустыми. Возьмите имя клипа из glTF и вызовите `animation.play`. Для проверки конкретной позы используйте `animation.pause(id, true)` и `animation.time(id, seconds)`.

Для диагностики рендера см. `src/morph.cpp`, `src/visibility.cpp` и `shaders/deform.glsl`. CPU смешивает активные дельты по экземплярам. Вершинный шейдер применяет их до скиннинга в основном и теневом проходах. На каждую вершину активного экземпляра приходится 64 байта смешанных дельт. Буфер в 128 МиБ общий с палитрами костей.

## 8. Ragdoll и возврат к анимации

После привязки `Skin` включайте физику по событию. У сущности должен быть положительный одинаковый масштаб по X, Y, Z. Подходят активные сущности без тела, с `Dynamic` или `Character`. Статические объекты и транспорт исключены.

```lua
function update(dt)
    if not input.key_pressed("r") then return end
    local enable = not state.fallen
    if world.ragdoll(world.self, enable) then
        state.fallen = enable
    else
        entity.log("Проверьте скелет, масштаб и тип тела для ragdoll")
    end
end
```

1. **Включение.** `Game::setRagdoll` заменяет контроллер или одиночное тело связанными капсулами и сферами Jolt. Части получают начальную линейную скорость персонажа. Приостановите обычное управление и следование маршруту на время падения.
2. **Симуляция.** Продвижение клипа, Root Motion и события приостановлены. Физические тела определяют позу основного рига и сокеты вместо обычного решения IK. В Play проверьте `physics.stats` через MCP. Для персонажа число `characters` уменьшится, а `dynamicBodies` вырастет.
3. **Возврат.** `world.ragdoll(id, false)` восстанавливает исходное тело и возобновляет расчёт анимации. Автоматического плавного вставания и выравнивания по полу нет. При необходимости запустите подходящий клип вставания и пересчитайте маршрут из новой позиции.

Если включение вернуло `false`, проверьте `animation.bones(id)` и Humanoid Bone Mapping. Движок дополняет разметку автоматически. Если выбрано меньше трёх костей, он берёт суставы основного `Skin`. Нужна единая иерархия из 2–128 выбранных узлов. Суставы ближе 1,5 см к родительской физической части пропускаются. После этого должны остаться хотя бы две части. Реализация находится в `game/ragdoll.cpp` и `game/physics.cpp`.
