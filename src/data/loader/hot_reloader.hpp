#pragma once

// ---------------------------------------------------------------------------
// src/data/loader/hot_reloader.hpp — hot reload JSON-дефов (M2-DATA-03).
//
// Зона: src/data/loader/** (AGENTS.md §2). DefLoader грузит набор целиком;
// HotReloader добавляет поверх него слежение за файлами:
//
//   * `poll(store, tags)` сравнивает набор файлов и их содержимое со снимком:
//       - mtime + size — дешёвый фильтр: неизменённые файлы не читаются;
//       - hash (FNV-1a 64) — точная проверка: touch без изменения содержимого
//         НЕ вызывает перезагрузку;
//       - добавление/удаление файла всегда считается изменением;
//   * при изменении набор грузится в staging (новые RegistryStore/TagTable) и
//     только при успехе атомарно перемещается в live store/tags;
//   * ошибка парсинга/схемы откатывает перезагрузку: live store/tags и
//     прежний снимок остаются нетронутыми, `poll` возвращает `LoadResult` с
//     ошибками; следующий `poll` повторит попытку;
//   * `load(store, tags)` — первичная загрузка без сравнения (снимает снимок).
//
// Владение: store/tags принадлежат вызывающему. Registry, выданный до
// успешной перезагрузки, становится невалидным в момент подмены набора (как и
// описано в контракте data.hpp); при ОШИБКЕ старый Registry остаётся валидным.
// Потокобезопасность: нет; poll вызывается из одного потока (main/UI), never
// во время тика — подмена Registry не должна наблюдаться потребителями.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "def_loader.hpp"

namespace nd::data {

// Снимок одного *.json: mtime/size — быстрый фильтр, hash — содержимое.
struct FileStamp {
  std::filesystem::file_time_type mtime{};
  std::uintmax_t size = 0;
  std::uint64_t hash = 0; // FNV-1a 64 от байтов файла
};

struct HotReloadResult {
  bool changed = false;  // снимок отличается от предыдущего (или снимка нет)
  bool reloaded = false; // новый набор принят в store/tags
  LoadResult load;       // результат попытки загрузки (пустой, если changed=false)

  // true, если перезагрузка не требовалась или прошла успешно.
  [[nodiscard]] bool ok() const noexcept {
    return !changed || reloaded;
  }
};

class HotReloader {
public:
  // Путь -> снимок файла (относительно data_root, через прямой слэш).
  using StampMap = std::map<std::string, FileStamp, std::less<>>;

  explicit HotReloader(std::filesystem::path data_root, DefLoadOptions options = DefLoadOptions{});

  HotReloader(const HotReloader&) = delete;
  HotReloader& operator=(const HotReloader&) = delete;
  HotReloader(HotReloader&&) noexcept = default;
  HotReloader& operator=(HotReloader&&) noexcept = default;

  // Первичная загрузка набора и снятие снимка. При ошибке store/tags не
  // меняются (DefLoader стейджит сам), снимок остаётся прежним.
  LoadResult load(RegistryStore& store, TagTable& tags);

  // Проверка изменений и, если они есть, атомарная перезагрузка.
  // Первый вызов без предварительного load() загружает набор целиком.
  HotReloadResult poll(RegistryStore& store, TagTable& tags);

  // Забыть снимок: следующий poll() перезагрузит набор даже без изменений.
  void invalidate() noexcept;

  [[nodiscard]] bool has_snapshot() const noexcept {
    return loaded_;
  }

  [[nodiscard]] const std::filesystem::path& data_root() const noexcept {
    return data_root_;
  }

  // Сколько *.json попало в последний снимок.
  [[nodiscard]] std::size_t tracked_files() const noexcept {
    return snapshot_.size();
  }

  [[nodiscard]] const StampMap& snapshot() const noexcept {
    return snapshot_;
  }

private:
  struct Scan {
    StampMap stamps;
    bool ok = true; // false: каталог/файл не читается, снимку нельзя верить
    std::string error;
  };

  [[nodiscard]] Scan scan() const;
  [[nodiscard]] bool differs(const StampMap& stamps) const;

  std::filesystem::path data_root_;
  DefLoadOptions options_;
  DefLoader loader_;
  StampMap snapshot_;
  bool loaded_ = false; // снимок соответствует загруженному набору
};

} // namespace nd::data
