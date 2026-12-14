-- mods/example_events/scripts/init.lua — второй пример Lua-мода «Глубины»:
-- событие + предмет.
--
-- Соглашение: Lua-вход мода — `scripts/init.lua` в каталоге мода. Путь не
-- дублируется в mod.json: хост загружает файл явно через
-- LuaModHost::load_mod("<каталог мода>/scripts/init.lua").
--
-- Sandbox тот же, что у example_crops: доступны только base, string, table,
-- math, utf8, coroutine и read-only `defs`. io/os/package/debug/dofile/
-- loadfile/require не выдаются, поэтому мод не может открыть файл или пойти
-- в сеть.
--
-- Тело чанка задаёт хуки и вызывает on_load() здесь же, чтобы инициализация
-- не зависела от порядка регистрации хуков. on_tick и on_event вызывает
-- симуляция через LuaModHost::call_hook.

local state = {
  ticks = 0,
  events = 0,
}

-- Строгая инициализация: без read-only view дефов или без data/ мода мод
-- падает громко, а не работает молча впустую. Хост обязан вызвать
-- set_def_registry() до load_mod().
function on_load()
  state.ticks = 0
  state.events = 0

  if not defs.available() then
    error("example_events: defs registry is not available (call set_def_registry first)")
  end
  if not defs.exists("item", "mod_signal_flare") then
    error("example_events: data/items/mod_signal_flare.json is not loaded")
  end
  if not defs.exists("event", "mod_signal_flare") then
    error("example_events: data/events/mod_signal_flare.json is not loaded")
  end
end

-- Тик симуляции. dt — секунды; без аргумента тик ничего не накапливает.
-- Проверка defs сделана в on_load и здесь не дублируется.
function on_tick(dt)
  if dt == nil then
    return
  end
  if type(dt) ~= "number" then
    error("example_events: on_tick expects a numeric dt")
  end

  state.ticks = state.ticks + 1
end

-- Событие истории/хроники. name — полный id события
-- ("event:mod_signal_flare"); печатаем его, чтобы пример был виден в логе.
function on_event(name)
  if type(name) ~= "string" then
    error("example_events: on_event expects a string event id")
  end

  state.events = state.events + 1
  print("example_events: event " .. name)
end

on_load()
