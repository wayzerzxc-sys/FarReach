# Игровой UI · FarReach 0.6

Универсальная система игрового интерфейса с полным управлением через Lua, независимая от оформления редактора. Рендерится пакетированно (batched `ImDrawList` без стилей и виджетов ImGui) одинаково в Play Mode и в собранном `Game.exe`.

Краткий список всех функций — в [Lua.md](Lua.md).

---

## 1. Архитектура и приоритет оформления

Модули системы:
- `game/ui_types.hpp` — типы виджетов, состояний, стилей, анимаций, настроек и событий (без зависимостей от Vulkan/ImGui).
- `game/ui_style.cpp` — парсинг цветов, easing-функций и каскад стилей.
- `game/ui_context.cpp` — реестр виджетов, владельцы (`entt::entity` + epoch для безопасного hot reload), анимации, фокус, события.
- `game/ui_layout.cpp` — масштабирование от `reference_resolution`, anchors/pivot в стиле Unity, layout (`none`, `horizontal`, `vertical`, `grid`), авто-размер, `clip`.
- `game/ui_input.cpp` — hit-test (обратный Z-order), модальные окна, hover/press/click/drag-and-drop, UTF-8 ввод, навигация клавиатурой и геймпадом.
- `game/ui_lua_internal.hpp`, `ui_lua_helpers.cpp`, `ui_lua_style.cpp`, `ui_lua_widgets.cpp`, `ui_lua_settings.cpp`, `ui_lua_game.cpp` — привязки `ui.*`, `game.*`, `settings.*` и расширения `input.*`.
- `game/ui_render.cpp` — кэш текстур (PNG/JPG/BMP/TGA) и пользовательских шрифтов (отдельный `ImFontAtlas` с кириллицей и UTF-8), отложенное освобождение через VMA, отрисовка всех 19 виджетов.

**Приоритет оформления (от низкого к высокому):**
1. Базовый стиль типа виджета.
2. Тема проекта (`global` → секция типа виджета, например `button`).
3. Именованный стиль (`style = "danger"` или `style = {"card", "danger"}`).
4. Индивидуальные параметры виджета.
5. Переопределение текущего состояния (`normal`, `hover`, `pressed`/`active`, `focused`, `disabled`, `selected`).

---

## 2. Поддерживаемые виджеты

| Виджет | Назначение | Ключевые поля |
|---|---|---|
| `ui.button` | Кнопка | `text`, `icon`, `icon_size`, `icon_position`, `on_click` |
| `ui.image_button` | Кнопка-изображение | `image`, `tint`, `on_click` |
| `ui.text` | Текст (поддерживает и legacy `(id, x, y, text, ...)`) | `text`, `font`, `font_size`, `wrap`, `text_align`, `valign`, `shadow` |
| `ui.rich_text` | Форматированный текст | `[color=#HEX]...[/color]`, `[b]...[/b]`, `[size=24]...[/size]` |
| `ui.image` | Изображение | `image`, `image_fit` (`stretch`/`cover`/`contain`), `tint`, `nine_slice`, `slice_scale` |
| `ui.panel` | Контейнер / панель | `layout`, `columns`, `cell_width`, `cell_height`, `spacing`, `clip`, `children` |
| `ui.slider` | Ползунок | `value`, `min`, `max`, `step`, `show_value`, `format`, `bar_height`, `thumb_size`, `on_change` |
| `ui.checkbox` | Галочка | `checked`, `text`, `on_change(checked)` |
| `ui.toggle` | Переключатель-тумблер | `checked`, `text`, `on_change(checked)` |
| `ui.dropdown` | Выпадающий список | `items`, `selected_index`, `placeholder`, `on_change(idx, label)` |
| `ui.radio` | Радиокнопка (выбор одного) | `group`, `checked`, `text`, `on_change(checked)` |
| `ui.input` | Текстовое поле UTF-8 | `text`/`value`, `placeholder`, `password`, `read_only`, `max_length`, `on_change(text)`, `on_submit(text)` |
| `ui.progress` | Индикатор прогресса | `value`, `min`, `max`, `text`, `show_value`, `gradient` |
| `ui.scroll` | Прокручиваемая область | `layout`, `spacing`, `children` (колесо мыши + скроллбар + `clip`) |
| `ui.list` | Список элементов | `items`, `selected_index`, `on_change(idx, label)`, `on_click(idx, label)` |
| `ui.tabs` | Вкладки | `items`/`tabs`, `active_tab`, `on_change(idx, label)` (поддержка LB/RB на геймпаде) |
| `ui.tooltip` | Всплывающая подсказка | `target`/`for_id`, `text` (или поле `tooltip` на любом виджете) |
| `ui.modal` | Модальное окно | `title`, `open`, `close_on_esc`, `close_on_backdrop`, `show_close_button`, `backdrop_color`, `on_close` |
| `ui.separator` | Разделитель | `horizontal` / `vertical`, `background`, `height`/`width` |

Legacy-функции `ui.crosshair`, `ui.subtitle`, `ui.prompt`, `ui.bar`, `ui.choice`, `ui.clear` и позиционный `ui.text(id, x, y, ...)` полностью сохранены.

---

## 3. Общие свойства оформления и вёрстки

- **Цвета:** `"#RGB"`, `"#RGBA"`, `"#RRGGBB"`, `"#RRGGBBAA"`, `{r, g, b[, a]}` (0..1 или 0..255), `{r=, g=, b=, a=}`, именованные (`"white"`, `"black"`, `"transparent"`, `"red"`, ...).
- **Размеры:** число (пиксели относительно `reference_resolution`), строка `"50%"`, `"auto"`, или `width_pct` / `height_pct`, `fit_content = true`, `min_width`, `min_height`, `max_width`, `max_height`.
- **Позиционирование:** `anchor` (`"top_left"`, `"top_center"`, `"top_right"`, `"middle_left"`, `"center"`, `"middle_right"`, `"bottom_left"`, `"bottom_center"`, `"bottom_right"`, `"stretch"`, `"stretch_x"`, `"stretch_y"`, или `{min_x, min_y, max_x, max_y}`), `pivot` (`{x, y}`), `x`, `y`.
- **Отступы и скругления:** `padding`, `margin`, `nine_slice` (число, `{x, y}` или `{l, t, r, b}` / таблица), `radius` (число или `{tl, tr, br, bl}`), `padding_x`, `padding_y`, `spacing`/`gap`.
- **Эффекты:**
  - `gradient = { from = "#...", to = "#...", direction = "vertical" | "horizontal" | "diagonal" | angle = 45 }` или `background_end` + `gradient_angle`.
  - `shadow = { offset_x = 0, offset_y = 6, blur = 16, spread = 0, color = "#00000080" }`.
  - `glow = { size = 10, intensity = 1.0, color = "#FF753880" }`.
  - `background_image`, `nine_slice`, `slice_scale`, `image_fit`, `tint`.
  - `opacity`, `border_width`, `border_color`, `z_index`, `transition`, `transition_easing`.
- **Шрифты:** `font = "Fonts/Inter.ttf"` (относительно корня проекта, автоматически попадают в Build), `font_size`, `line_height`, `bold`. Поддерживаются TTF/OTF, UTF-8 и кириллица.
- **Масштабирование:** в `ui.theme({ reference_resolution = {1920, 1080}, scale_mode = "fit" | "width" | "height" | "expand" | "none" })`.
- **Drag and drop:** `draggable = true`, `droppable = true`, `drag_payload = "item_sword"`, `on_drag_start(payload)`, `on_drag(payload)`, `on_drop(draggedId, payload, targetId)`.
- **Анимации:** `ui.animate(id, props, duration, easing, delay, onComplete)`, `ui.fade_in`, `ui.fade_out`, `ui.slide`, `ui.scale`, `ui.stop_anim`. Easing: `linear`, `in_quad`, `out_quad`, `in_out_quad`, `in_cubic`, `out_cubic`, `in_out_cubic`, `in_sine`, `out_sine`, `in_out_sine`, `in_expo`, `out_expo`, `in_back`, `out_back`, `in_out_back`, `out_elastic`, `out_bounce`. Анимации работают даже при `game.is_paused() == true`.
- **Управление вводом и курсором:** `ui.blocks_input()`, `input.cursor_visible(bool)`, `input.cursor_locked(bool)`, `blocks_input = true/false`, `show_cursor = true/false`.
- **Безопасность при нескольких скриптах:** `ui.clear("mine")` очищает только виджеты текущего скрипта. При удалении объекта (`world.destroy`), смене сцены, Stop и hot reload устаревшие callbacks безопасно очищаются.

---

## 4. Примеры на Lua

### 4.1 Главное меню

```lua
function start()
    input.cursor_visible(true)
    input.cursor_locked(false)

    ui.theme({
        reference_resolution = {1920, 1080},
        scale_mode = "fit",
        font = "Fonts/Inter.ttf",
        font_size = 20,
        accent = "#FF7538",
        transition = 0.14,
        button = {
            background = "#181C24EE",
            color = "#F4F6FA",
            border_color = "#FFFFFF24",
            border_width = 1,
            radius = 10,
            padding = {24, 14},
            hover = {
                background = "#262D3B",
                border_color = "#FF7538",
                glow = { size = 10, color = "#FF753855" }
            },
            pressed = {
                background = "#FF7538",
                color = "#101216",
                scale = 0.97
            }
        }
    })

    ui.style("danger", {
        background = "#8E2228",
        border_color = "#FF6B6B55",
        hover = { background = "#B92D36" }
    })

    ui.panel({
        id = "menu_root",
        anchor = "center",
        pivot = {0.5, 0.5},
        layout = "vertical",
        align = "center",
        spacing = 14,
        padding = 36,
        width = 420,
        background = "#0D1017D8",
        radius = 16,
        shadow = { offset_y = 14, blur = 32, color = "#00000099" },
        children = {
            { type = "text", id = "title", text = "FARREACH", font_size = 42, bold = true, color = "#FFFFFF" },
            { type = "separator", width = "100%", height = 1, background = "#FFFFFF22" },
            { type = "button", id = "btn_play", text = "Играть", width = "100%", on_click = function()
                ui.fade_out("menu_root", 0.25, "in_cubic", 0, function()
                    game.load_scene_async("scenes/level1.frproj")
                end)
            end },
            { type = "button", id = "btn_settings", text = "Настройки", width = "100%", on_click = function()
                ui.show("settings_modal")
            end },
            { type = "button", id = "btn_exit", text = "Выход", style = "danger", width = "100%", on_click = function()
                game.quit()
            end },
        }
    })

    ui.fade_in("menu_root", 0.35, "out_cubic")
    ui.slide("menu_root", 0, 0, 0.35, "out_cubic")
end
```

### 4.2 Меню паузы

```lua
local function set_pause(paused)
    if paused then
        game.pause()
        input.cursor_visible(true)
        input.cursor_locked(false)
        ui.show("pause_modal")
        ui.fade_in("pause_modal", 0.18, "out_cubic")
    else
        ui.hide("pause_modal")
        game.resume()
        input.cursor_visible(false)
        input.cursor_locked(true)
    end
end

function start()
    ui.modal({
        id = "pause_modal",
        title = "Пауза",
        open = false,
        width = 360,
        close_on_esc = true,
        on_close = function() set_pause(false) end,
        children = {
            { type = "button", id = "p_resume", text = "Продолжить", width = "100%", on_click = function() set_pause(false) end },
            { type = "button", id = "p_restart", text = "Перезапустить", width = "100%", on_click = function()
                game.resume()
                game.restart_scene()
            end },
            { type = "button", id = "p_quit", text = "Выход", width = "100%", on_click = function() game.quit() end },
        }
    })
end

function update(dt)
    if input.key_pressed("esc") then
        set_pause(not game.is_paused())
    end
end
```

### 4.3 Настройки графики

```lua
function build_graphics_settings()
    settings.load()
    local modes = settings.resolutions()
    local res_labels = {}
    local cur_res = 1
    for i, m in ipairs(modes) do
        res_labels[i] = m.width .. "x" .. m.height
        if m.width == settings.get("width") and m.height == settings.get("height") then
            cur_res = i
        end
    end

    ui.modal({
        id = "settings_modal",
        title = "Настройки графики",
        open = false,
        width = 480,
        spacing = 12,
        children = {
            { type = "dropdown", id = "res_dd", items = res_labels, selected_index = cur_res, width = "100%",
              on_change = function(idx)
                  local m = modes[idx]
                  settings.set("width", m.width)
                  settings.set("height", m.height)
              end },
            { type = "dropdown", id = "mode_dd", items = {"Окно", "Без рамки", "Полный экран"}, selected_index = 1, width = "100%",
              on_change = function(idx)
                  local map = {"windowed", "borderless", "fullscreen"}
                  settings.set("window_mode", map[idx])
              end },
            { type = "toggle", id = "vsync_tg", text = "Вертикальная синхронизация", checked = settings.get("vsync", true),
              on_change = function(v) settings.set("vsync", v) end },
            { type = "toggle", id = "shadow_tg", text = "Тени", checked = settings.get("shadows", false),
              on_change = function(v) settings.set("shadows", v) end },
            { type = "toggle", id = "bloom_tg", text = "Bloom", checked = settings.get("bloom", true),
              on_change = function(v) settings.set("bloom", v) end },
            { type = "toggle", id = "fxaa_tg", text = "FXAA сглаживание", checked = settings.get("fxaa", false),
              on_change = function(v) settings.set("fxaa", v) end },
            { type = "slider", id = "fov_sl", min = 50, max = 110, step = 1, value = settings.get("fov", 65),
              show_value = true, format = "%.0f°", width = "100%",
              on_change = function(v) settings.set("fov", v) end },
            { type = "button", id = "apply_gfx", text = "Применить и сохранить", width = "100%",
              on_click = function()
                  settings.apply()
                  settings.save()
              end },
        }
    })
end
```

### 4.4 Настройки звука и управления

```lua
function build_audio_and_controls()
    ui.panel({
        id = "audio_panel",
        anchor = "center",
        pivot = {0.5, 0.5},
        layout = "vertical",
        spacing = 12,
        width = 400,
        children = {
            { type = "text", text = "Громкость", font_size = 18 },
            { type = "slider", id = "vol_master", min = 0, max = 1, step = 0.01,
              value = settings.get("volume", 1.0), show_value = true, format = "%.2f", width = "100%",
              on_change = function(v)
                  settings.set("volume", v)
                  audio.volume(v)
              end },
            { type = "text", text = "Чувствительность мыши", font_size = 18 },
            { type = "slider", id = "mouse_sens", min = 0.2, max = 3.0, step = 0.05,
              value = settings.get("sensitivity", 1.0), show_value = true, format = "%.2f", width = "100%",
              on_change = function(v)
                  settings.set("sensitivity", v)
                  input.sensitivity(v)
              end },
            { type = "button", id = "rebind_jump", text = "Прыжок: " .. (input.get_bind("jump") or "space"),
              width = "100%",
              on_click = function()
                  ui.set("rebind_jump", { text = "Нажмите любую клавишу..." })
                  input.listen_key(function(key)
                      input.bind("jump", key)
                      ui.set("rebind_jump", { text = "Прыжок: " .. key })
                      settings.save()
                  end)
              end },
            { type = "button", text = "Сохранить", width = "100%", on_click = function() settings.save() end },
        }
    })
end
```

### 4.5 Кастомный HUD

```lua
local hp, stamina = 82, 65

function start()
    ui.panel({
        id = "hud_vitals",
        anchor = "bottom_left",
        pivot = {0, 1},
        x = 28, y = -28,
        layout = "vertical",
        spacing = 8,
        width = 280,
        background = "#0A0D12AA",
        border_color = "#FFFFFF1F",
        border_width = 1,
        radius = 12,
        padding = 14,
        blocks_input = false,
        children = {
            { type = "rich_text", id = "hp_lbl", text = "[b]Здоровье[/b]  [color=#FF6B6B]82/100[/color]" },
            { type = "progress", id = "hp_bar", value = hp, min = 0, max = 100, height = 14, width = "100%",
              radius = 7, gradient = { from = "#D93848", to = "#FF7557", direction = "horizontal" } },
            { type = "progress", id = "st_bar", value = stamina, min = 0, max = 100, height = 8, width = "100%",
              radius = 4, accent = "#52E2BF" },
        }
    })
end

function update(dt)
    ui.set("hp_bar", { value = hp })
    ui.set("st_bar", { value = stamina })
end
```

### 4.6 Загрузочный экран

```lua
function start_loading(scene_path)
    ui.panel({
        id = "loading_screen",
        anchor = "stretch",
        layout = "vertical",
        align = "center",
        valign = "center",
        spacing = 18,
        background = "#080A0F",
        z_index = 900,
        children = {
            { type = "text", id = "load_title", text = "Загрузка...", font_size = 28, bold = true },
            { type = "progress", id = "load_bar", value = 0, min = 0, max = 1, width = 460, height = 18,
              radius = 9, show_value = true, accent = "#52E2BF" },
            { type = "text", id = "load_status", text = "Подготовка...", font_size = 16, color = "#94A3B8" },
        }
    })
    game.load_scene_async(scene_path)
end

function update(dt)
    if game.is_loading() then
        ui.set("load_bar", { value = game.load_progress() })
        ui.set("load_status", { text = game.load_status() })
    end
end
```

### 4.7 Две визуально разные темы на одинаковых виджетах

```lua
function start()
    ui.register_theme("sci_fi", {
        font_size = 18,
        accent = "#00E5FF",
        panel = {
            background = "#071422E6",
            border_color = "#00E5FF66",
            border_width = 1.5,
            radius = 2,
            shadow = { offset_y = 0, blur = 18, color = "#00E5FF22" }
        },
        button = {
            background = "#0C2238",
            border_color = "#00E5FF88",
            border_width = 1.5,
            radius = 2,
            color = "#D8FAFF",
            hover = {
                background = "#123454",
                glow = { size = 12, color = "#00E5FF66" }
            },
            pressed = { background = "#00E5FF", color = "#03101B" }
        }
    })

    ui.register_theme("fantasy", {
        font_size = 20,
        accent = "#D9A441",
        panel = {
            background = "#261B14F2",
            border_color = "#C89B54AA",
            border_width = 2,
            radius = 12,
            shadow = { offset_y = 8, blur = 22, color = "#000000AA" }
        },
        button = {
            gradient = { from = "#4F3623", to = "#2E1E13", direction = "vertical" },
            border_color = "#D9A441AA",
            border_width = 2,
            radius = 10,
            color = "#F7E7C4",
            hover = {
                gradient = { from = "#6B492F", to = "#3C2719", direction = "vertical" },
                border_color = "#FFD87A"
            },
            pressed = { background = "#D9A441", color = "#24160D" }
        }
    })

    ui.theme("sci_fi")

    ui.panel({
        id = "demo_card",
        anchor = "center",
        pivot = {0.5, 0.5},
        layout = "vertical",
        spacing = 12,
        padding = 24,
        width = 340,
        children = {
            { type = "text", id = "card_title", text = "Выбор темы", font_size = 24, bold = true },
            { type = "button", id = "b_scifi", text = "Sci-Fi", width = "100%", on_click = function() ui.theme("sci_fi") end },
            { type = "button", id = "b_fantasy", text = "Fantasy", width = "100%", on_click = function() ui.theme("fantasy") end },
        }
    })
end
```
