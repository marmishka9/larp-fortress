#pragma once

// ---------------------------------------------------------------------------
// src/modding/lua/lua_mod_host.hpp — Lua 5.4 sandbox-хост модов.
//
// Реализация nd::LuaHost (include/contracts/modding.hpp, ADR-0016,
// docs/ARCHITECTURE.md §15): один lua_State на хост, отдельная таблица _ENV на
// каждый мод, без io/os/package/debug/dofile/loadfile/require, с лимитом
// инструкций на вызов хука.
//
// Зона: src/modding/lua/** (AGENTS.md §2). Публичный API — только контракт
// include/contracts/modding.hpp; этот заголовок — приватный интерфейс зоны для
// тестов и интеграции. Lua-заголовки наружу не выходят (pimpl).
//
// Hot reload (M10-MOD-03): reload_changed() опрашивает mtime исходников и
// перезагружает изменённые моды; reload_mod() делает то же принудительно.
// Хуки после перезагрузки регистрируются заново, старые ссылки снимаются —
// дублей нет. Ошибка компиляции/исполнения нового init.lua оставляет прежнюю
// версию мода рабочей: сначала исполняется новый чанк, и только после успеха
// старые ссылки заменяются.
//
// API данных (read-only): set_def_registry() даёт Lua таблицу `defs` с
// defs.available()/find()/key()/get()/exists(). Реестр только читается, в Lua
// попадают копии скалярных полей; мутаторов нет.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "contracts/modding.hpp"

namespace nd {

class Registry;

// Хост Lua-модов.
//
// Владение: конструктор создаёт VM, деструктор закрывает её (lua_close).
// Все методы вызываются из потока симуляции; внутри VM ничего не блокирует.
class LuaModHost final : public LuaHost {
public:
  LuaModHost();
  ~LuaModHost() override;

  LuaModHost(const LuaModHost&) = delete;
  LuaModHost& operator=(const LuaModHost&) = delete;
  LuaModHost(LuaModHost&&) = delete;
  LuaModHost& operator=(LuaModHost&&) = delete;

  // path — каталог с init.lua или сам .lua-файл. Мод исполняется в sandbox во
  // время загрузки; ошибка загрузки/исполнения -> false и last_error().
  // Повторная загрузка того же файла — no-op (хуки не дублируются). Изменение
  // файла подхватывает reload_changed()/reload_mod().
  bool load_mod(std::string_view path) override;

  // Вызывает глобальную функцию `name` каждого загруженного мода. Значения
  // LuaValue конвертируются в Lua; возврат хуков игнорируется. Ошибка мода
  // логируется в stderr и не роняет процесс.
  void call_hook(std::string_view name, const LuaArgs& args) override;

  // Максимум инструкций VM на один вызов хука (и на исполнение init.lua).
  // 0 — без лимита. Лимит действует на вызов, а не накопленно: счётчик
  // взводится заново перед каждым хуком. Значение сохраняется при reload.
  void set_instruction_budget(std::uint64_t budget) override;

  // Read-only view дефов для Lua (`defs.find/key/get/exists`). `registry` —
  // borrowed: должен жить дольше хоста или до следующего вызова. Lua получает
  // копии скалярных полей; изменить реестр из мода нельзя. Без вызова этой
  // функции defs.available() == false.
  void set_def_registry(const Registry& registry);

  // Опрашивает mtime исходников всех загруженных модов и перезагружает
  // изменившиеся. Возвращает число успешно перезагруженных модов. Ошибка
  // загрузки одного мода не мешает остальным и не ломает прежнюю версию.
  std::size_t reload_changed();

  // Принудительно перезагружает мод по тому же пути, что и load_mod().
  // false — путь не загружен, файл пропал или новый чанк не исполнился
  // (прежняя версия мода при этом остаётся рабочей).
  bool reload_mod(std::string_view path);

  // Текст последней ошибки загрузки/хука; пусто, если ошибки не было.
  // В контракт не входит: нужен для диагностики и тестов.
  const std::string& last_error() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace nd
