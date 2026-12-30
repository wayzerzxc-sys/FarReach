# Lua API · FarReach 0.6

Справочник собирается из кода привязок при сборке редактора.

В Lua идентификаторы начинаются с 1. В MCP и иерархии редактора нумерация с 0. Для поиска из скрипта используйте world.find или world.tagged.

## События и данные

- start() вызывается при загрузке, on_reload() после горячей замены. В state сохраняются простые значения со строковыми ключами.
- update(dt) вызывается за кадр, fixed_update(dt) перед физикой. Время в секундах. Смена тела применяется в начале шага.
- on_message(from, topic, text) получает сообщения. on_collision_enter(other), on_collision_stay(other), on_collision_exit(other) и аналогичные on_trigger_enter, on_trigger_stay, on_trigger_exit получают ID второго объекта после шага Jolt.
- world.self содержит ID владельца. params содержит числовые параметры инспектора. input содержит x, y, look_x, look_y, jump, sprint и fire.
- Изменяемые поля world.set — name, tag, enabled, position, rotation, spin, scale, light, color, power, velocity, trigger, size, offset, mass и body. Типы body — none, static, dynamic. Поле guid доступно для чтения. Форма активного персонажа фиксируется до Stop.
- Таймеры и корутины живут в текущей Lua VM и сбрасываются при перезагрузке скрипта. Сохранения world.slot хранятся в Saves/<GUID> рядом с проектом или сборкой.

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
| `world.raycast` | (x, y, z, dx, dy, dz) → ID, расстояние, X, Y, Z попадания в коллайдер или nil. Второй вектор задаёт смещение до конца луча. Собственное тело исключается |
| `world.run` | (fn) → корутина. Выполняется из update |
| `world.send` | (id, topic, text) ставит сообщение в очередь получателя. До 256 сообщений |
| `world.set` | (id, field, value, ...) меняет поле. Например world.set(id, 'position', 1, 2, 3) |
| `world.slot` | (key, string) → успех записи. world.slot(key) возвращает строку или nil. Ключ до 64 латинских букв, цифр, дефисов и подчёркиваний |
| `world.spawn` | (name [, sourceId, copyScript]) → ID нового объекта. При передаче sourceId копирует объект, по умолчанию без скрипта |
| `world.tagged` | (tag) → массив ID с указанным тегом |
| `world.wait` | (seconds) приостанавливает текущую корутину world.run |

## Пример

```lua
function start()
    state.elapsed = 0
    world.after(1, function()
        entity.log("ready")
    end)
end

function fixed_update(dt)
    state.elapsed = state.elapsed + dt
    local x, y, z = entity.position()
    local id, distance = world.raycast(x, y, z, 0, -4, 0)
    if id and distance < (params.threshold or 1) then
        world.set(world.self, "light", true)
    end
end
```
