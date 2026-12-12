#include "mod_loader.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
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

// Каталоги def'ов, которые понимает DefLoader (17 видов). Список должен
// совпадать с kDirectories в src/data/loader/def_loader.cpp; staging копирует
// только их, чтобы не тащить schema/notes/мусор.
constexpr std::string_view kKnownDirectories[] = {
    "materials", "items",      "recipes",   "machines",     "creatures", "bodies",
    "factions",  "conditions", "thoughts",  "skills",       "fluids",    "gases",
    "tools",     "events",     "syndromes", "interactions", "plants"};
static_assert(std::size(kKnownDirectories) == 17, "DefKind list drift");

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

// Один источник staging: база или data/ одного мода.
struct StagedSource {
  std::string mod;       // ModIssue.mod: id мода, "base" или "mod:<id>"
  std::string file_root; // префикс исходного пути в ошибках ("", "data/", "<id>/data/")
  std::string prefix;    // префикс имени staged-файла ("b__", "m0__")
  fs::path root;         // корень с каталогами def'ов
  std::string id;        // id мода; пустой для базы
};

// Переписывает ошибку DefLoader на исходный источник и путь. Staging-файл
// имеет вид "<каталог>/<prefix><имя>.json".
ModIssue remap_issue(const data::LoadIssue& issue, const std::vector<StagedSource>& sources) {
  ModIssue mapped;
  mapped.field = issue.field;
  mapped.message = issue.message;

  const std::string& file = issue.file;
  const std::size_t slash = file.find('/');
  if (slash != std::string::npos) {
    const std::string_view name = std::string_view(file).substr(slash + 1);
    for (const StagedSource& source : sources) {
      if (!name.starts_with(source.prefix) || name.size() == source.prefix.size()) {
        continue;
      }
      mapped.mod = source.mod;
      mapped.file = source.file_root + file.substr(0, slash + 1) +
                    std::string(name.substr(source.prefix.size()));
      return mapped;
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

// Временный корень живёт до конца загрузки; удаление — best effort.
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

// Копирует *.json из известных каталогов всех источников в один staging-корень.
// Имена файлов префиксуются, чтобы база и моды не перекрывались.
bool stage_sources(const std::vector<StagedSource>& sources, const fs::path& staging,
                   ModLoadResult& result) {
  bool ok = true;

  for (const StagedSource& source : sources) {
    for (const std::string_view name : kKnownDirectories) {
      const fs::path source_dir = source.root / std::string(name);
      std::error_code error;
      if (!fs::is_directory(source_dir, error)) {
        continue;
      }

      std::vector<fs::path> files;
      for (const fs::directory_entry& entry : fs::directory_iterator(source_dir, error)) {
        if (!entry.is_regular_file(error)) {
          continue;
        }
        if (entry.path().extension() != ".json") {
          continue;
        }
        files.push_back(entry.path());
      }
      if (error) {
        result.errors.push_back(ModIssue{source.mod, source.file_root + std::string(name), "",
                                         "cannot list data directory: " + error.message()});
        ok = false;
        continue;
      }
      if (files.empty()) {
        continue;
      }
      std::sort(files.begin(), files.end());

      const fs::path destination_dir = staging / std::string(name);
      fs::create_directories(destination_dir, error);
      if (error) {
        result.errors.push_back(ModIssue{source.mod, source.file_root + std::string(name), "",
                                         "cannot stage directory: " + error.message()});
        ok = false;
        continue;
      }

      for (const fs::path& file : files) {
        const fs::path destination = destination_dir / (source.prefix + file.filename().string());
        fs::copy_file(file, destination, fs::copy_options::overwrite_existing, error);
        if (error) {
          result.errors.push_back(ModIssue{
              source.mod, source.file_root + std::string(name) + "/" + file.filename().string(), "",
              "cannot stage data file: " + error.message()});
          ok = false;
        }
      }
    }
  }

  return ok;
}

// Общий хвост load_into/load_with_base: staging -> один DefLoader::load ->
// remap ошибок. `mod_order` задаёт публичный порядок модов (включая моды без
// data/).
ModLoadResult load_sources(const std::vector<StagedSource>& sources,
                           const std::vector<std::string>& mod_order, RegistryStore& store,
                           data::TagTable& tags, const ModLoadOptions& options) {
  ModLoadResult result;
  result.order = mod_order;
  result.mods_loaded = mod_order.size();

  // DefLoader заменяет набор целиком: непустой target означал бы молчаливую
  // потерю уже загруженных дефов. Проверяем только финализированный набор:
  // size() до finalize считает индексы и всегда 0.
  if ((store.finalized() && store.size() != 0) || tags.size() != 0) {
    result.errors.push_back(
        ModIssue{"", "", "", "target registry is not empty: DefLoader replaces the def set"});
    return result;
  }

  if (sources.empty()) {
    return result; // грузить нечего; store/tags остаются пустыми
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

  if (!stage_sources(sources, staging.path(), result)) {
    return result; // store/tags не тронуты
  }

  data::DefLoadOptions def_options;
  def_options.fail_on_unresolved_reference = options.fail_on_unresolved_reference;

  const data::DefLoader loader;
  const data::LoadResult loaded = loader.load(staging.path(), store, tags, def_options);
  for (const data::LoadIssue& issue : loaded.errors) {
    result.errors.push_back(remap_issue(issue, sources));
  }
  for (const data::LoadIssue& issue : loaded.warnings) {
    result.warnings.push_back(remap_issue(issue, sources));
  }

  if (loaded.ok()) {
    result.defs_loaded = loaded.defs_loaded;
    for (const StagedSource& source : sources) {
      if (!source.id.empty()) {
        ++result.data_dirs_loaded;
      }
    }
  }
  return result;
}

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
  std::vector<std::string> order;
  order.reserve(ordered.size());
  std::vector<StagedSource> sources;

  for (std::size_t index = 0; index < ordered.size(); ++index) {
    const ModManifest& mod = ordered[index];
    order.push_back(mod.id);

    std::error_code error;
    if (mod.data_dir.empty() || !fs::is_directory(mod.data_dir, error)) {
      continue; // data/ необязателен
    }
    sources.push_back(StagedSource{mod.id, mod.id + "/data/", "m" + std::to_string(index) + "__",
                                   mod.data_dir, mod.id});
  }

  return load_sources(sources, order, store, tags, ModLoadOptions{});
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

ModLoadResult ModLoader::load_with_base(const fs::path& base_data_root, const fs::path& mods_root,
                                        RegistryStore& store, data::TagTable& tags,
                                        const Options& options) {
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

  std::vector<StagedSource> sources;

  if (!base_data_root.empty()) {
    std::error_code error;
    if (!fs::is_directory(base_data_root, error)) {
      ModLoadResult result;
      result.errors.push_back(ModIssue{"base", base_data_root.generic_string(), "",
                                       "base data root is not a directory"});
      return result;
    }
    sources.push_back(StagedSource{"base", "", "b__", base_data_root, ""});
  }

  std::vector<std::string> mod_order;
  mod_order.reserve(order.ordered.size());
  for (std::size_t index = 0; index < order.ordered.size(); ++index) {
    const ModManifest& mod = order.ordered[index];
    mod_order.push_back(mod.id);

    std::error_code error;
    if (mod.data_dir.empty() || !fs::is_directory(mod.data_dir, error)) {
      continue; // data/ необязателен
    }
    sources.push_back(StagedSource{"mod:" + mod.id, "data/", "m" + std::to_string(index) + "__",
                                   mod.data_dir, mod.id});
  }

  return load_sources(sources, mod_order, store, tags, options);
}

} // namespace nd::modding
