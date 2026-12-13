#include "data_validator.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <simdjson.h>

#include "def_loader.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

namespace nd::data {

namespace {

namespace fs = std::filesystem;

struct DirectoryMapping {
  const char* directory;
  DefKind kind;
};

// Должно совпадать с загрузчиком (src/data/loader/def_loader.cpp): карта
// нужна только для key -> файл в диагностике.
constexpr DirectoryMapping kDirectories[] = {
    {"materials", DefKind::Material}, {"items", DefKind::Item},
    {"recipes", DefKind::Recipe},     {"machines", DefKind::Machine},
    {"creatures", DefKind::Creature}, {"bodies", DefKind::BodyPlan},
    {"factions", DefKind::Faction},   {"conditions", DefKind::Condition},
    {"thoughts", DefKind::Thought},   {"skills", DefKind::Skill},
    {"fluids", DefKind::Fluid},       {"gases", DefKind::Gas},
    {"tools", DefKind::Tool},         {"events", DefKind::Event},
    {"syndromes", DefKind::Syndrome}, {"interactions", DefKind::Interaction},
    {"plants", DefKind::Plant},
};

std::string relative_name(const fs::path& path, const fs::path& root) {
  const fs::path relative = path.lexically_relative(root);
  return relative.empty() ? path.generic_string() : relative.generic_string();
}

ValidationSources scan_sources(const fs::path& data_root) {
  ValidationSources sources;
  // Один парсер на проход: simdjson переиспользует буфер между файлами.
  simdjson::dom::parser parser;
  for (const DirectoryMapping& mapping : kDirectories) {
    const fs::path directory = data_root / mapping.directory;
    std::error_code error;
    if (!fs::is_directory(directory, error)) {
      continue;
    }
    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory, error)) {
      std::error_code entry_error;
      if (!entry.is_regular_file(entry_error) || entry_error) {
        continue;
      }
      if (entry.path().extension() != ".json") {
        continue;
      }
      files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
      simdjson::dom::element document;
      if (parser.load(file.string()).get(document) != simdjson::SUCCESS) {
        continue;
      }
      simdjson::dom::object object;
      if (document.get_object().get(object) != simdjson::SUCCESS) {
        continue;
      }
      simdjson::dom::element id_element;
      if (object["id"].get(id_element) != simdjson::SUCCESS) {
        continue;
      }
      std::string_view id;
      if (id_element.get_string().get(id) != simdjson::SUCCESS) {
        continue;
      }
      sources.emplace(std::string(id), relative_name(file, data_root));
    }
  }
  return sources;
}

// Сообщения загрузчика о неразрешённых ссылках. Они приходят с файлом и
// полем, поэтому в validate_data() становятся ошибками, а не warnings:
// контракт M2-VAL-01 требует 0 unresolved.
bool is_unresolved_reference_warning(std::string_view message) {
  return message.starts_with("unknown reference '") || message.starts_with("reference '");
}

void append_load_issues(std::vector<ValidationIssue>& out, const std::vector<LoadIssue>& issues,
                        ValidationCode code) {
  for (const LoadIssue& issue : issues) {
    ValidationIssue converted;
    converted.code = code;
    converted.file = issue.file;
    converted.field = issue.field;
    converted.message = issue.message;
    out.push_back(std::move(converted));
  }
}

ValidationIssue convert_load_issue(const LoadIssue& issue, ValidationCode code) {
  ValidationIssue converted;
  converted.code = code;
  converted.file = issue.file;
  converted.field = issue.field;
  converted.message = issue.message;
  return converted;
}

double elapsed_ms_since(std::chrono::steady_clock::time_point started) {
  const auto elapsed = std::chrono::steady_clock::now() - started;
  return std::chrono::duration<double, std::milli>(elapsed).count();
}

} // namespace

ValidationReport validate_data(const fs::path& data_root) {
  const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
  ValidationReport report;

  DefLoader loader;
  RegistryStore store;
  TagTable tags;
  const LoadResult loaded = loader.load(data_root, store, tags);
  report.defs_checked = loaded.defs_loaded;

  append_load_issues(report.errors, loaded.errors, ValidationCode::LoadError);
  for (const LoadIssue& issue : loaded.warnings) {
    if (is_unresolved_reference_warning(issue.message)) {
      report.errors.push_back(convert_load_issue(issue, ValidationCode::UnresolvedReference));
    } else {
      report.warnings.push_back(convert_load_issue(issue, ValidationCode::LoadWarning));
    }
  }
  if (!loaded.ok()) {
    report.elapsed_ms = elapsed_ms_since(started);
    return report;
  }

  // Пустой набор: RegistryStore публикует версию только при первом add_*(),
  // поэтому finalize() на пустом store — no-op и finalized() остаётся false.
  // Проверять нечего: пустой набор валиден и даёт пустой отчёт без ошибок.
  if (loaded.defs_loaded == 0) {
    report.elapsed_ms = elapsed_ms_since(started);
    return report;
  }

  const ValidationSources sources = scan_sources(data_root);
  const DataValidator validator;
  ValidationReport checked = validator.validate(store, tags, sources);

  report.defs_checked = checked.defs_checked;
  report.errors.insert(report.errors.end(), std::make_move_iterator(checked.errors.begin()),
                       std::make_move_iterator(checked.errors.end()));
  report.warnings.insert(report.warnings.end(), std::make_move_iterator(checked.warnings.begin()),
                         std::make_move_iterator(checked.warnings.end()));
  report.orphans = std::move(checked.orphans);
  report.elapsed_ms = elapsed_ms_since(started);
  return report;
}

} // namespace nd::data
