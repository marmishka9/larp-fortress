#include "mod_loader.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <simdjson.h>

#include "def_loader.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

namespace nd::modding {

namespace {

namespace fs = std::filesystem;

std::string relative_name(const fs::path& path, const fs::path& root) {
  const fs::path relative = path.lexically_relative(root);
  return relative.empty() ? path.generic_string() : relative.generic_string();
}

// Читает необязательную/обязательную строку. false — только если ошибка
// записана (отсутствие необязательного поля — true).
bool read_string(const simdjson::dom::object& object, std::string_view name, std::string& out,
                 bool required, std::string_view file, std::string_view mod,
                 std::vector<ModIssue>& errors) {
  simdjson::dom::element element;
  if (object[name].get(element) != simdjson::SUCCESS) {
    out.clear();
    if (required) {
      errors.push_back(ModIssue{std::string(mod), std::string(file), std::string(name),
                                "missing required string"});
    }
    return !required;
  }
  std::string_view text;
  if (element.get_string().get(text) != simdjson::SUCCESS) {
    out.clear();
    errors.push_back(
        ModIssue{std::string(mod), std::string(file), std::string(name), "expected string"});
    return false;
  }
  out.assign(text);
  return true;
}

// `dependencies` необязателен: отсутствие — пустой список, но неверный тип или
// элемент-не-строка — ошибка.
void read_dependencies(const simdjson::dom::object& object, std::string_view file,
                       std::string_view mod, std::vector<std::string>& out,
                       std::vector<ModIssue>& errors) {
  simdjson::dom::element element;
  if (object["dependencies"].get(element) != simdjson::SUCCESS) {
    return;
  }
  simdjson::dom::array array;
  if (element.get_array().get(array) != simdjson::SUCCESS) {
    errors.push_back(
        ModIssue{std::string(mod), std::string(file), "dependencies", "expected array of strings"});
    return;
  }
  std::size_t index = 0;
  for (const simdjson::dom::element item : array) {
    const std::string field = "dependencies[" + std::to_string(index) + "]";
    std::string_view text;
    if (item.get_string().get(text) != simdjson::SUCCESS) {
      errors.push_back(ModIssue{std::string(mod), std::string(file), field, "expected string"});
    } else if (text.empty()) {
      errors.push_back(ModIssue{std::string(mod), std::string(file), field, "empty dependency id"});
    } else {
      out.emplace_back(text);
    }
    ++index;
  }
}

// Каталог мода с data/, попавший в staging. Индекс в векторе совпадает с
// префиксом файлов "m<index>__<name>.json" во временном корне.
struct StagedSource {
  const ModManifest* manifest = nullptr;
};

ModIssue remap_issue(const data::LoadIssue& issue, const std::vector<StagedSource>& sources) {
  ModIssue mapped;
  mapped.field = issue.field;
  mapped.message = issue.message;

  // Формат staging-файла: "<каталог>/m<index>__<исходное имя>.json".
  const std::string& file = issue.file;
  const std::size_t slash = file.find('/');
  if (slash != std::string::npos) {
    const std::string_view name = std::string_view(file).substr(slash + 1);
    if (name.size() > 2 && name.front() == 'm') {
      const std::size_t separator = name.find("__", 1);
      if (separator != std::string_view::npos) {
        const std::string_view digits = name.substr(1, separator - 1);
        bool numeric = !digits.empty();
        std::size_t index = 0;
        for (const char digit : digits) {
          if (digit < '0' || digit > '9') {
            numeric = false;
            break;
          }
          index = (index * 10) + static_cast<std::size_t>(digit - '0');
        }
        if (numeric && index < sources.size()) {
          const std::string& mod = sources[index].manifest->id;
          mapped.mod = mod;
          mapped.file =
              mod + "/data/" + file.substr(0, slash + 1) + std::string(name.substr(separator + 2));
          return mapped;
        }
      }
    }
  }

  mapped.file = file;
  return mapped;
}

fs::path make_staging_root() {
  static std::atomic<std::uint64_t> counter{0};
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto unique = counter.fetch_add(1, std::memory_order_relaxed);
  return fs::temp_directory_path() /
         ("neon-mods-" + std::to_string(stamp) + "-" + std::to_string(unique));
}

// Временный корень живёт до конца load_into; удаление — best effort.
class StagingRoot {
public:
  explicit StagingRoot(fs::path path) : path_(std::move(path)) {}
  ~StagingRoot() {
    std::error_code error;
    fs::remove_all(path_, error);
  }

  StagingRoot(const StagingRoot&) = delete;
  StagingRoot& operator=(const StagingRoot&) = delete;

  [[nodiscard]] const fs::path& path() const noexcept {
    return path_;
  }

private:
  fs::path path_;
};

} // namespace

std::string ModIssue::format() const {
  std::string text;
  if (!mod.empty()) {
    text += mod;
  }
  if (!file.empty()) {
    if (!text.empty()) {
      text += ':';
    }
    text += file;
  }
  if (!field.empty()) {
    if (!text.empty()) {
      text += ':';
    }
    text += field;
  }
  if (!text.empty()) {
    text += ": ";
  }
  text += message;
  return text;
}

std::string ModLoadResult::format_errors(std::size_t max) const {
  std::string text;
  const std::size_t limit = std::min(max, errors.size());
  for (std::size_t index = 0; index < limit; ++index) {
    if (index != 0) {
      text.push_back('\n');
    }
    text += errors[index].format();
  }
  if (errors.size() > limit) {
    text += "\n... и ещё ";
    text += std::to_string(errors.size() - limit);
  }
  return text;
}

ModDiscoverResult ModLoader::discover(const fs::path& mods_root) {
  ModDiscoverResult result;

  std::error_code error;
  if (!fs::exists(mods_root, error)) {
    return result; // модов нет — это не ошибка
  }
  if (!fs::is_directory(mods_root, error)) {
    result.errors.push_back(
        ModIssue{"", mods_root.generic_string(), "", "mods root is not a directory"});
    return result;
  }

  std::vector<fs::path> mod_dirs;
  for (const fs::directory_entry& entry : fs::directory_iterator(mods_root, error)) {
    if (entry.is_directory(error)) {
      mod_dirs.push_back(entry.path());
    }
  }
  if (error) {
    result.errors.push_back(
        ModIssue{"", mods_root.generic_string(), "", "cannot list mods root: " + error.message()});
    return result;
  }
  std::sort(mod_dirs.begin(), mod_dirs.end());

  std::map<std::string, std::string, std::less<>> seen_ids;

  for (const fs::path& mod_dir : mod_dirs) {
    const fs::path manifest_path = mod_dir / "mod.json";
    if (!fs::is_regular_file(manifest_path, error)) {
      continue; // каталог без манифеста — не мод
    }

    const std::string file = relative_name(manifest_path, mods_root);
    const std::string dir_id = mod_dir.filename().generic_string();

    simdjson::dom::parser parser;
    simdjson::dom::element document;
    const auto parse_error = parser.load(manifest_path.string()).get(document);
    if (parse_error != simdjson::SUCCESS) {
      result.errors.push_back(ModIssue{
          dir_id, file, "", "invalid JSON: " + std::string(simdjson::error_message(parse_error))});
      continue;
    }
    simdjson::dom::object object;
    if (document.get_object().get(object) != simdjson::SUCCESS) {
      result.errors.push_back(ModIssue{dir_id, file, "", "expected a JSON object"});
      continue;
    }

    ModManifest manifest;
    manifest.data_dir = mod_dir / "data";

    const std::size_t errors_before = result.errors.size();
    read_string(object, "id", manifest.id, true, file, dir_id, result.errors);
    read_string(object, "name", manifest.name, true, file, dir_id, result.errors);
    read_string(object, "version", manifest.version, true, file, dir_id, result.errors);
    read_dependencies(object, file, dir_id, manifest.dependencies, result.errors);

    if (result.errors.size() != errors_before) {
      continue;
    }
    if (manifest.id.empty()) {
      result.errors.push_back(ModIssue{dir_id, file, "id", "id must not be empty"});
      continue;
    }
    if (manifest.name.empty()) {
      result.errors.push_back(ModIssue{manifest.id, file, "name", "name must not be empty"});
      continue;
    }
    if (manifest.version.empty()) {
      result.errors.push_back(ModIssue{manifest.id, file, "version", "version must not be empty"});
      continue;
    }

    const auto [iterator, inserted] = seen_ids.emplace(manifest.id, file);
    if (!inserted) {
      result.errors.push_back(ModIssue{manifest.id, file, "id",
                                       "duplicate mod id '" + manifest.id +
                                           "' (already defined in " + iterator->second + ")"});
      continue;
    }

    result.mods.push_back(std::move(manifest));
  }

  return result;
}

ModOrderResult ModLoader::resolve_order(const std::vector<ModManifest>& mods) {
  ModOrderResult result;

  std::map<std::string, std::size_t, std::less<>> indices;
  for (std::size_t index = 0; index < mods.size(); ++index) {
    const auto [iterator, inserted] = indices.emplace(mods[index].id, index);
    if (!inserted) {
      result.errors.push_back(ModIssue{mods[index].id, "", "id", "duplicate mod id"});
    }
  }
  if (!result.errors.empty()) {
    return result;
  }

  for (const ModManifest& mod : mods) {
    for (const std::string& dependency : mod.dependencies) {
      if (indices.find(dependency) == indices.end()) {
        result.errors.push_back(
            ModIssue{mod.id, "", "dependencies", "unknown dependency '" + dependency + "'"});
      }
    }
  }
  if (!result.errors.empty()) {
    return result;
  }

  std::vector<bool> placed(mods.size(), false);
  result.ordered.reserve(mods.size());
  result.order.reserve(mods.size());

  while (result.ordered.size() < mods.size()) {
    bool progressed = false;
    for (std::size_t index = 0; index < mods.size(); ++index) {
      if (placed[index]) {
        continue;
      }
      bool ready = true;
      for (const std::string& dependency : mods[index].dependencies) {
        const auto iterator = indices.find(dependency);
        if (iterator == indices.end() || !placed[iterator->second]) {
          ready = false;
          break;
        }
      }
      if (!ready) {
        continue;
      }
      placed[index] = true;
      result.ordered.push_back(mods[index]);
      result.order.push_back(mods[index].id);
      progressed = true;
      break; // детерминированно: первый по порядку discover
    }

    if (!progressed) {
      std::string cycle;
      for (std::size_t index = 0; index < mods.size(); ++index) {
        if (placed[index]) {
          continue;
        }
        if (!cycle.empty()) {
          cycle += ", ";
        }
        cycle += mods[index].id;
      }
      result.errors.push_back(ModIssue{"", "", "dependencies", "dependency cycle among: " + cycle});
      result.ordered.clear();
      result.order.clear();
      return result;
    }
  }

  return result;
}

ModLoadResult ModLoader::load_into(const std::vector<ModManifest>& ordered, RegistryStore& store,
                                   data::TagTable& tags) {
  ModLoadResult result;
  result.order.reserve(ordered.size());
  for (const ModManifest& mod : ordered) {
    result.order.push_back(mod.id);
  }
  result.mods_loaded = ordered.size();

  // DefLoader заменяет набор целиком: непустой target означал бы молчаливую
  // потерю уже загруженных дефов. Проверяем только финализированный набор:
  // size() до finalize считает индексы и всегда 0, поэтому незафинализированный
  // store с дефами здесь неотличим от пустого.
  if ((store.finalized() && store.size() != 0) || tags.size() != 0) {
    result.errors.push_back(
        ModIssue{"", "", "", "target registry is not empty: DefLoader replaces the def set"});
    return result;
  }

  std::vector<StagedSource> sources;
  for (const ModManifest& mod : ordered) {
    std::error_code error;
    if (mod.data_dir.empty() || !fs::is_directory(mod.data_dir, error)) {
      continue; // data/ необязателен
    }
    sources.push_back(StagedSource{&mod});
  }
  if (sources.empty()) {
    return result; // нечего грузить; store/tags остаются пустыми
  }

  StagingRoot staging(make_staging_root());
  {
    std::error_code error;
    fs::create_directories(staging.path(), error);
    if (error) {
      result.errors.push_back(ModIssue{"", staging.path().generic_string(), "",
                                       "cannot create staging directory: " + error.message()});
      return result;
    }
  }

  bool staged = true;
  for (std::size_t source_index = 0; source_index < sources.size(); ++source_index) {
    const ModManifest& manifest = *sources[source_index].manifest;

    std::error_code error;
    std::vector<fs::path> subdirectories;
    for (const fs::directory_entry& entry : fs::directory_iterator(manifest.data_dir, error)) {
      if (entry.is_directory(error)) {
        subdirectories.push_back(entry.path());
      }
    }
    if (error) {
      result.errors.push_back(ModIssue{manifest.id, manifest.data_dir.generic_string(), "",
                                       "cannot list data directory: " + error.message()});
      staged = false;
      continue;
    }
    std::sort(subdirectories.begin(), subdirectories.end());

    for (const fs::path& subdirectory : subdirectories) {
      std::vector<fs::path> files;
      for (const fs::directory_entry& entry : fs::directory_iterator(subdirectory, error)) {
        if (!entry.is_regular_file(error)) {
          continue;
        }
        if (entry.path().extension() != ".json") {
          continue;
        }
        files.push_back(entry.path());
      }
      if (error) {
        result.errors.push_back(ModIssue{manifest.id, subdirectory.generic_string(), "",
                                         "cannot list data directory: " + error.message()});
        staged = false;
        continue;
      }
      if (files.empty()) {
        continue;
      }
      std::sort(files.begin(), files.end());

      const fs::path destination_dir = staging.path() / subdirectory.filename();
      fs::create_directories(destination_dir, error);
      if (error) {
        result.errors.push_back(ModIssue{manifest.id, subdirectory.generic_string(), "",
                                         "cannot stage directory: " + error.message()});
        staged = false;
        continue;
      }

      const std::string prefix = "m" + std::to_string(source_index) + "__";
      for (const fs::path& file : files) {
        const fs::path destination = destination_dir / (prefix + file.filename().generic_string());
        fs::copy_file(file, destination, fs::copy_options::overwrite_existing, error);
        if (error) {
          result.errors.push_back(ModIssue{manifest.id, file.generic_string(), "",
                                           "cannot stage data file: " + error.message()});
          staged = false;
        }
      }
    }
  }

  if (!staged) {
    return result; // store/tags не тронуты
  }

  const data::DefLoader loader;
  const data::LoadResult loaded = loader.load(staging.path(), store, tags);
  for (const data::LoadIssue& issue : loaded.errors) {
    result.errors.push_back(remap_issue(issue, sources));
  }
  for (const data::LoadIssue& issue : loaded.warnings) {
    result.warnings.push_back(remap_issue(issue, sources));
  }

  if (loaded.ok()) {
    result.data_dirs_loaded = sources.size();
    result.defs_loaded = loaded.defs_loaded;
  }
  return result;
}

ModLoadResult ModLoader::load_all(const fs::path& mods_root, RegistryStore& store,
                                  data::TagTable& tags) {
  const ModDiscoverResult discovered = discover(mods_root);
  if (!discovered.ok()) {
    ModLoadResult result;
    result.errors = discovered.errors;
    return result;
  }

  const ModOrderResult order = resolve_order(discovered.mods);
  if (!order.ok()) {
    ModLoadResult result;
    result.errors = order.errors;
    return result;
  }

  return load_into(order.ordered, store, tags);
}

} // namespace nd::modding
