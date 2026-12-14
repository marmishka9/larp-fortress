-- mods/example_crops/scripts/init.lua — пример Lua-мода «Глубины».
--
-- Sandbox: доступны только base, string, table, math, utf8, coroutine и
-- read-only `defs`. io/os/package/debug/dofile/loadfile/require не выдаются,
-- поэтому мод не может открыть файл или пойти в сеть.
--
-- Соглашение: Lua-вход мода — `scripts/init.lua` в каталоге мода; путь не
-- дублируется в mod.json. Хост исполняет его при загрузке: тело чанка задаёт
-- функции хуков, а on_load() вызывается здесь же, чтобы инициализация не
-- зависела от порядка регистрации хуков.
-- on_tick вызывает симуляция (LuaModHost::call_hook("on_tick", ...)).

local state = {
  ticks = 0,
  breads = 0,
}

-- Инициализация состояния. Вызывается один раз при загрузке init.lua и
-- повторно после каждой успешной перезагрузки (hot reload исполняет чанк).
function on_load()
  state.ticks = 0
  state.breads = 0
  -- `defs` — read-only view реестра: проверяем, что data/ мода загрузилась.
  if defs.available() and defs.exists("item", "mod_wheat_bread") then
    state.breads = 0
  end
end

-- Тик симуляции. dt — секунды; аргумент необязателен для ручных вызовов.
function on_tick(dt)
  if dt ~= nil and type(dt) ~= "number" then
    error("example_crops: on_tick expects a numeric dt")
  end

  state.ticks = state.ticks + 1
  if not defs.available() then
    return
  end
  if not defs.exists("item", "mod_wheat_bread") then
    return
  end
  state.breads = state.breads + 1
end

on_load()
