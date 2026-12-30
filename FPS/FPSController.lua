-- Метры, секунды, градусы. Настройки меняются прямо во время Play.
local walk, run, jump = 5, 9, 5
local sensitivity = 1.0

function start()
    state.x, state.z = 0, 0
    state.grace, state.buffer = 0, 0
end

function update(dt)
    entity.look_delta(input.look_x * sensitivity, input.look_y * sensitivity)
end

function fixed_update(dt)
    local grounded = entity.grounded()
    local speed = input.sprint and run or walk
    local dx = input.x * speed - state.x
    local dz = input.y * speed - state.z
    local acceleration = grounded and 55 or 20
    local blend = math.min(1, acceleration * dt / math.max(0.0001, math.sqrt(dx*dx + dz*dz)))
    state.x = state.x + dx * blend
    state.z = state.z + dz * blend

    state.buffer = input.jump and 0.115 or math.max(0, state.buffer - dt)
    state.grace = grounded and 0.085 or math.max(0, state.grace - dt)
    local lift = 0
    if state.buffer > 0 and state.grace > 0 then
        lift = jump
        state.buffer, state.grace = 0, 0
    end
    entity.move_character(state.x, lift, state.z)
end
