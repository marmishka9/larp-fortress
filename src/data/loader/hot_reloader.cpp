#include "hot_reloader.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <utility>
#include <vector>

#include "registry_store.hpp"
#include "tag_table.hpp"

namespace nd::data {

namespace {

namespace fs = std::filesystem;

struct DirectoryMapping {
  const char* directory;
  DefKind kind;
};

// Каталог -> DefKind. Должен совпадать с kDirectories в def_loader.cpp:
// hot reload обязан видеть ровно те файлы, которые грузит DefLoader.
constexpr std::array<DirectoryMapping, 17> kDirectories{{
    {"materials", DefKind::Material},
    {"items", DefKind::Item},
    {"recipes", DefKind::Recipe},
    {"machines", DefKind::Machine},
    {"creatures", DefKind::Creature},
    {"bodies", DefKind::BodyPlan},
    {"factions", DefKind::Faction},
    {"conditions", DefKind::Condition},
    {"thoughts", DefKind::Thought},
    {"skills", DefKind::Skill},
    {"fluids", DefKind::Fluid},
    {"gases", DefKind::Gas},
    {"tools", DefKind::Tool},
    {"events", DefKind::Event},
    {"syndromes", DefKind::Syndrome},
    {"interactions", DefKind::Interaction},
    {"plants", DefKind::Plant},
}};

std::string relative_name(const fs::path& path, const fs::path& root) {
  const fs::path relative = path.lexically_relative(root);
  return relative.empty() ? path.generic_string() : relative.generic_string();
}

// FNV-1a 64: быстрый потоковый хэш содержимого файла.
constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
constexpr std::uint64_t kFnvPrime = 1099511628211ull;

bool hash_file(const fs::path& path, std::uint64_t& out) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return false;
  }
  std::uint64_t hash = kFnvOffset;
  std::array<char, 4096> buffer{};
  while (stream) {
    stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const std::streamsize count = stream.gcount();
    for (std::streamsize index = 0; index < count; ++index) {
      hash ^= static_cast<unsigned char>(buffer[static_cast<std::size_t>(index)]);
      hash *= kFnvPrime;
    }
  }
  out = hash;
  return true;
}

} // namespace

HotReloader::HotReloader(fs::path data_root, DefLoadOptions options)
    : data_root_(std::move(data_root)), options_(options) {}

HotReloader::Scan HotReloader::scan() const {
  Scan scan;
  for (const DirectoryMapping& mapping : kDirectories) {
    const fs::path directory = data_root_ / mapping.directory;
    std::error_code error;
    if (!fs::is_directory(directory, error)) {
      continue; // каталога нет: контент-пак пишется параллельно
    }

    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory, error)) {
      std::error_code entry_error;
      if (!entry.is_regular_file(entry_error)) {
        continue;
      }
      if (entry.path().extension() != ".json") {
        continue;
      }
      files.push_back(entry.path());
    }
    if (error) {
      scan.ok = false;
      scan.error = "cannot list " + relative_name(directory, data_root_) + ": " + error.message();
      continue;
    }

    for (const fs::path& file : files) {
      const std::string relative = relative_name(file, data_root_);

      FileStamp stamp;
      std::error_code size_error;
      stamp.size = fs::file_size(file, size_error);
      std::error_code time_error;
      stamp.mtime = fs::last_write_time(file, time_error);

      bool reused = false;
      if (!size_error && !time_error) {
        const auto previous = snapshot_.find(relative);
        if (previous != snapshot_.end() && previous->second.size == stamp.size &&
            previous->second.mtime == stamp.mtime) {
          stamp.hash = previous->second.hash;
          reused = true;
        }
      }

      if (!reused && !hash_file(file, stamp.hash)) {
        // Файл исчез/недоступен между листингом и чтением: снимку не верим,
        // poll() попробует перезагрузиться и покажет ошибку DefLoader.
        if (scan.ok) {
          scan.ok = false;
          scan.error = "cannot read " + relative;
        }
        stamp.hash = 0;
      }

      scan.stamps.emplace(relative, stamp);
    }
  }
  return scan;
}

bool HotReloader::differs(const StampMap& stamps) const {
  if (!loaded_) {
    return true;
  }
  if (stamps.size() != snapshot_.size()) {
    return true;
  }
  for (const auto& [path, stamp] : stamps) {
    const auto previous = snapshot_.find(path);
    if (previous == snapshot_.end() || previous->second.hash != stamp.hash) {
      return true;
    }
  }
  return false;
}

LoadResult HotReloader::load(RegistryStore& store, TagTable& tags) {
  LoadResult result = loader_.load(data_root_, store, tags, options_);
  if (!result.ok()) {
    return result;
  }

  // Набор принят: снимок строится заново, чтобы не унаследовать mtime/hash
  // файлов от предыдущего набора.
  snapshot_.clear();
  loaded_ = false;
  Scan current = scan();
  if (current.ok) {
    snapshot_ = std::move(current.stamps);
    loaded_ = true;
  }
  return result;
}

HotReloadResult HotReloader::poll(RegistryStore& store, TagTable& tags) {
  HotReloadResult result;
  Scan current = scan();

  if (current.ok && !differs(current.stamps)) {
    // Содержимое не изменилось (возможен только touch): обновляем mtime,
    // чтобы следующие poll() снова шли по быстрому пути без чтения файлов.
    snapshot_ = std::move(current.stamps);
    return result;
  }

  result.changed = true;

  // Staging: live store/tags не трогаются, пока весь набор не загружен.
  RegistryStore staging_store;
  TagTable staging_tags;
  result.load = loader_.load(data_root_, staging_store, staging_tags, options_);
  if (!result.load.ok()) {
    return result; // откат: live store/tags и снимок остались прежними
  }

  store = std::move(staging_store);
  tags = std::move(staging_tags);
  loaded_ = true;
  result.reloaded = true;

  if (current.ok) {
    snapshot_ = std::move(current.stamps);
  } else {
    // Перезагрузка удалась, но листинг был неполным: перечитываем снимок,
    // чтобы не застрять на ошибочном состоянии.
    snapshot_.clear();
    Scan refreshed = scan();
    if (refreshed.ok) {
      snapshot_ = std::move(refreshed.stamps);
    } else {
      loaded_ = false;
    }
  }
  return result;
}

void HotReloader::invalidate() noexcept {
  snapshot_.clear();
  loaded_ = false;
}

} // namespace nd::data
