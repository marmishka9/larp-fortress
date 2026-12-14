-- mods/example_events/scripts/init.lua — второй пример Lua-мода «Глубины»:
-- событие + предмет.
--
-- Sandbox тот же, что у example_crops: доступны только base, string, table,
-- math, utf8, coroutine и read-only `defs`. io/os/package/debug/dofile/
-- loadfile/require не выдаются, поэтому мод не может открыть файл или пойти
-- в сеть.
--
-- Манифест объявляет этот файл как scripts.init (mod.json). Тело чанка
-- задаёт хуки, а on_load() вызывается здесь же, чтобы инициализация не
-- зависела от порядка регистрации хуков. on_tick и on_event вызывает
-- симуляция через LuaModHost::call_hook.

local state = {
  ticks = 0,
  events = 0,
}

-- Инициализация состояния. Вызывается при загрузке init.lua и повторно после
-- каждой успешной перезагрузки (hot reload исполняет чанк заново).
function on_load()
  state.ticks = 0
  state.events = 0
  -- `defs` — read-only view реестра: проверяем, что data/ мода загрузилась.
  if defs.available() and defs.exists("item", "mod_signal_flare") then
    state.events = 0
  end
end

-- Тик симуляции. dt — секунды; аргумент необязателен для ручных вызовов.
function on_tick(dt)
  if dt ~= nil and type(dt) ~= "number" then
    error("example_events: on_tick expects a numeric dt")
  end

  state.ticks = state.ticks + 1
  if not defs.available() then
    return
  end
  if not defs.exists("event", "mod_signal_flare") then
    return
  end
end

-- Событие истории/хроники. name — полный id события ("event:mod_signal_flare").
function on_event(name)
  if type(name) ~= "string" then
    error("example_events: on_event expects a string event id")
  end

  state.events = state.events + 1
end

on_load()
