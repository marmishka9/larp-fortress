-- tests/modding/hot_reload/fixtures/example_hot_reload/init.lua — пример мода,
-- который переживает hot reload (M10-MOD-03).
--
-- Правку файла подхватывает LuaModHost::reload_changed() без рестарта: хуки
-- перерегистрируются, старые ссылки снимаются, дублей не остаётся.
--
-- `defs` — read-only view реестра дефов (LuaModHost::set_def_registry):
--   defs.available()                   -> bool
--   defs.find(kind, name | full_key)   -> id | nil
--   defs.key(kind, id)                 -> "kind:name" | nil
--   defs.get(kind, id | name)          -> {id, key, name_key, kind} | nil
--   defs.exists(kind, name | full_key) -> bool
--
-- Мутаторов нет: реестр из мода изменить нельзя, get() отдаёт копию полей.

local ticks = 0

function on_event(kind, _payload)
  if kind == "reload_example" then
    ticks = 0
  end
end

function on_tick()
  ticks = ticks + 1
  if not defs.available() then
    return
  end

  local steel = defs.find("material", "steel")
  if steel == nil then
    return
  end
  local def = defs.get("material", steel)
  if def == nil or def.key ~= "material:steel" then
    error("example_hot_reload: defs API returned a wrong material")
  end
end
