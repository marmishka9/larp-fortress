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
// ---------------------------------------------------------------------------

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "contracts/modding.hpp"

namespace nd {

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
  // Повторная загрузка того же файла — no-op (хуки не дублируются).
  bool load_mod(std::string_view path) override;

  // Вызывает глобальную функцию `name` каждого загруженного мода. Значения
  // LuaValue конвертируются в Lua; возврат хуков игнорируется. Ошибка мода
  // логируется в stderr и не роняет процесс.
  void call_hook(std::string_view name, const LuaArgs& args) override;

  // Максимум инструкций VM на один вызов хука (и на исполнение init.lua).
  // 0 — без лимита. Лимит действует на вызов, а не накопленно: счётчик
  // взводится заново перед каждым хуком.
  void set_instruction_budget(std::uint64_t budget) override;

  // Текст последней ошибки загрузки/хука; пусто, если ошибки не было.
  // В контракт не входит: нужен для диагностики и тестов.
  const std::string& last_error() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace nd
