# Lua API · FarReach 0.6

Справочник собирается из кода привязок при сборке редактора.

В Lua идентификаторы начинаются с 1. В MCP и иерархии редактора нумерация с 0. Для поиска из скрипта используйте world.find или world.tagged.

## События, модули и данные

- `require("path")` подключает общий `.lua` модуль относительно каталога скрипта или корня проекта (выход за пределы проекта через `..` запрещён). Поддерживаются пути вида `"lib/math"`, `"lib/math.lua"`, `"lib.math"` и `"lib/init.lua"`, кэширование в текущей сессии и горячая перезагрузка при изменении модуля на диске. Экспорт игры копирует статически указанные модули, сцены и аудио в `Data/`.
- `start()` вызывается при загрузке, `on_reload()` после горячей замены. В `state` сохраняются простые значения со строковыми ключами.
- `update(dt)` вызывается за кадр, `fixed_update(dt)` перед физикой. Время в секундах. Смена тела применяется в начале шага.
- `on_message(from, topic, text)` получает сообщения. `on_choice(index, label)` вызывается после выбора пункта в `ui.choice` (индекс с 1).
- `on_collision_enter(other)`, `on_collision_stay(other)`, `on_collision_exit(other)` и аналогичные `on_trigger_enter`, `on_trigger_stay`, `on_trigger_exit` получают ID второго объекта после шага Jolt.
- `world.self` содержит ID владельца. `params` содержит числовые параметры инспектора.
- `input` содержит `x`, `y`, `look_x`, `look_y`, `jump`, `sprint`, `fire`, а также функции `input.key(name)`, `input.key_down(name)` (удержание) и `input.key_pressed(name)` (нажатие в этом кадре). Поддерживаются `"a".."z"`, `"0".."9"`, `"e"`, `"r"`, `"f"`, `"q"`, `"tab"`, `"ctrl"`, `"alt"`, `"shift"`, `"space"`, `"enter"`, `"esc"`, `"up"`, `"down"`, `"left"`, `"right"`, `"backspace"`, `"f1".."f12"`.
- Изменяемые поля `world.set` — `name`, `tag`, `enabled`, `position`, `rotation`, `spin`, `scale`, `light`, `color`, `power`, `velocity`, `trigger`, `size`, `offset`, `mass` и `body`. Типы `body` — `none`, `static`, `dynamic`. Поле `guid` доступно для чтения. Форма активного персонажа фиксируется до Stop.
- Таймеры и корутины живут в текущей Lua VM и сбрасываются при перезагрузке скрипта. Сохранения `world.slot` и `story.save()` хранятся в `Saves/<GUID>` рядом с проектом или сборкой.

## entity

| Вызов | Аргументы и результат |
|---|---|
| `entity.grounded` | () → есть ли опора под персонажем |
| `entity.impulse` | (x, y, z) добавляет импульс Rigidbody |
| `entity.log` | (text) пишет сообщение в консоль |
| `entity.look_delta` | (dx, dy) меняет обзор в градусах за кадр |
| `entity.move_character` | (right, jump, forward) задаёт скорость на физический шаг |
| `entity.position` | () → x, y, z в метрах |
| `entity.rotation` | () → углы XYZ в градусах |
| `entity.set_position` | (x, y, z) перемещает объект |
| `entity.set_rotation` | (x, y, z) задаёт поворот |
| `entity.set_velocity` | (x, y, z) задаёт скорость Rigidbody |
| `entity.velocity` | () → скорость XYZ |

## world

| Вызов | Аргументы и результат |
|---|---|
| `world.after` | (seconds, fn) → отложенная задача |
| `world.cancel` | (task) отменяет задачу |
| `world.destroy` | (id) выключает объект и убирает его тело на следующем шаге. ID не переиспользуется |
| `world.find` | (name) → первый ID или nil |
| `world.find_all` | (name) → массив ID с этим именем |
| `world.get` | (id, field) → значение поля либо три числа для вектора |
| `world.load_scene` | (path) отложенно загружает сцену .frproj относительно корня проекта/сборки после текущего кадра, сохраняя story.* флаги |
| `world.raycast` | (x, y, z, dx, dy, dz) → ID, расстояние, X, Y, Z попадания в коллайдер или nil. Второй вектор задаёт смещение до конца луча. Собственное тело исключается |
| `world.run` | (fn) → корутина. Выполняется из update |
| `world.send` | (id, topic, text) ставит сообщение в очередь получателя. До 256 сообщений |
| `world.set` | (id, field, value, ...) меняет поле. Например world.set(id, 'position', 1, 2, 3) |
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
| `camera.offset` | (x, y, z) задаёт локальное смещение камеры (присед, head-bob, отдача) |
| `camera.position` | () → x, y, z текущей позиции камеры |
| `camera.release` | () возвращает камеру под управление игрока |
| `camera.roll` | (deg) задаёт крен камеры в градусах (-89..89) |
| `camera.rotation` | () → pitch, yaw, roll в градусах |
| `camera.set` | (x, y, z [, yaw, pitch, roll]) включает прямой режим камеры (катсцена/дрон) |
| `camera.shake` | (intensity [, duration]) запускает плавно затухающую тряску камеры |

## ui

| Вызов | Аргументы и результат |
|---|---|
| `ui.bar` | (id, x, y, w, h, value [, r, g, b, a]) рисует полоску (здоровье/выносливость), value 0..1 |
| `ui.choice` | (title, optionsTable) открывает меню выбора (до 9 пунктов; клик или 1..9 / Up / Down / Enter). Вызывает on_choice(index, label) |
| `ui.clear` | () очищает все элементы HUD |
| `ui.crosshair` | (enabled [, size, gap, r, g, b, a]) включает/настраивает прицел по центру |
| `ui.prompt` | (text) показывает подсказку взаимодействия над нижней частью экрана (пусто/nil очищает) |
| `ui.subtitle` | (text [, speaker, duration]) показывает субтитр с именем говорящего и затуханием (пусто/nil очищает) |
| `ui.text` | (id, x, y, text [, size, r, g, b, a]) рисует текст в нормализованных координатах 0..1 |

## audio

| Вызов | Аргументы и результат |
|---|---|
| `audio.play` | (path [, volume, loop]) → handle (0 при ошибке). Воспроизводит WAV относительно проекта/скрипта |
| `audio.play_3d` | (path, x, y, z [, volume, maxDist, loop]) → handle. 3D-звук с затуханием и стереопанорамой |
| `audio.stop` | (handle) останавливает звук по handle |
| `audio.stop_all` | () останавливает все активные звуки |
| `audio.volume` | ([value]) задаёт/возвращает общую громкость (0..1) |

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
