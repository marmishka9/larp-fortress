#include "def_loader.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <simdjson.h>

#include "loader_internal.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

namespace nd::data {

namespace {

namespace fs = std::filesystem;
using loader_detail::IdIndex;
using loader_detail::JsonFields;
using loader_detail::kKindCount;
using loader_detail::LoadContext;
using loader_detail::ParseSink;

struct DirectoryMapping {
  const char* directory;
  DefKind kind;
};

// Каталог -> DefKind. Порядок не важен: id назначаются внутри DefKind.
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

struct PendingFile {
  DefKind kind = DefKind::Material;
  fs::path path;
  std::string relative;
  std::string key;
};

std::string relative_name(const fs::path& path, const fs::path& root) {
  const fs::path relative = path.lexically_relative(root);
  return relative.empty() ? path.generic_string() : relative.generic_string();
}

bool load_document(const fs::path& path, simdjson::dom::parser& parser,
                   simdjson::dom::element& document, std::string& error_message) {
  const auto error = parser.load(path.string()).get(document);
  if (error != simdjson::SUCCESS) {
    error_message = simdjson::error_message(error);
    return false;
  }
  return true;
}

} // namespace

std::string LoadIssue::format() const {
  std::string result = file;
  if (!field.empty()) {
    result.push_back(':');
    result.append(field);
  }
  result.append(": ");
  result.append(message);
  return result;
}

std::string LoadResult::format_errors(std::size_t max) const {
  std::string result;
  const std::size_t limit = std::min(max, errors.size());
  for (std::size_t index = 0; index < limit; ++index) {
    if (index != 0) {
      result.push_back('\n');
    }
    result.append(errors[index].format());
  }
  if (errors.size() > limit) {
    result.append("\n... и ещё ");
    result.append(std::to_string(errors.size() - limit));
  }
  return result;
}

LoadResult DefLoader::load(const fs::path& data_root, RegistryStore& store, TagTable& tags,
                           const Options& options) const {
  const auto started = std::chrono::steady_clock::now();
  LoadResult result;
  const auto finish = [&result, started]() {
    const auto elapsed = std::chrono::steady_clock::now() - started;
    result.elapsed_ms = std::chrono::duration<double, std::milli>(elapsed).count();
    return std::move(result);
  };

  std::error_code root_error;
  if (!fs::is_directory(data_root, root_error)) {
    result.errors.push_back(
        LoadIssue{data_root.generic_string(), "", "data root is not a directory"});
    return finish();
  }

  // --- список файлов --------------------------------------------------------
  std::vector<PendingFile> candidates;
  for (const DirectoryMapping& mapping : kDirectories) {
    const fs::path directory = data_root / mapping.directory;
    std::error_code error;
    if (!fs::is_directory(directory, error)) {
      continue; // каталога ещё нет: контент-пак пишется параллельно
    }
    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory, error)) {
      if (!entry.is_regular_file(error)) {
        continue;
      }
      if (entry.path().extension() != ".json") {
        continue;
      }
      files.push_back(entry.path());
    }
    if (error) {
      result.errors.push_back(LoadIssue{relative_name(directory, data_root), "",
                                        "cannot list directory: " + error.message()});
      continue;
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
      candidates.push_back(PendingFile{mapping.kind, file, relative_name(file, data_root), {}});
    }
  }
  result.files_seen = candidates.size();

  // --- проход 1: schema_version, id, дубликаты -----------------------------
  std::vector<PendingFile> pending;
  std::map<std::string, std::string, std::less<>> seen_keys;
  for (PendingFile& candidate : candidates) {
    simdjson::dom::parser parser;
    simdjson::dom::element document;
    std::string parse_error;
    if (!load_document(candidate.path, parser, document, parse_error)) {
      result.errors.push_back(LoadIssue{candidate.relative, "", "invalid JSON: " + parse_error});
      continue;
    }
    simdjson::dom::object object;
    if (document.get_object().get(object) != simdjson::SUCCESS) {
      result.errors.push_back(LoadIssue{candidate.relative, "", "expected a JSON object"});
      continue;
    }

    JsonFields fields(candidate.relative, object, result.errors, result.warnings);
    bool ok = true;
    std::int64_t schema_version = 0;
    if (!fields.integer("schema_version", schema_version, true)) {
      ok = false;
    } else if (schema_version != 1) {
      fields.error("schema_version", "unsupported schema_version " +
                                         std::to_string(schema_version) + " (expected 1)");
      ok = false;
    }

    std::string id;
    if (!fields.string("id", id, true)) {
      ok = false;
    }
    if (!ok) {
      continue;
    }

    const std::string expected_prefix = def_kind_prefix(candidate.kind);
    const auto colon = id.find(':');
    if (colon == std::string::npos || std::string_view(id).substr(0, colon) != expected_prefix) {
      fields.error("id", "expected id '" + expected_prefix + ":name'");
      continue;
    }

    const auto [iterator, inserted] = seen_keys.emplace(id, candidate.relative);
    if (!inserted) {
      fields.error("id", "duplicate id '" + id + "' (already defined in " + iterator->second + ")");
      continue;
    }

    candidate.key = std::move(id);
    pending.push_back(std::move(candidate));
  }

  if (!result.errors.empty()) {
    return finish();
  }

  // --- индекс id: тот же, что назначит RegistryStore::finalize() ------------
  IdIndex index;
  for (const PendingFile& file : pending) {
    index.keys[static_cast<std::size_t>(file.kind)].push_back(file.key);
  }
  for (std::size_t kind = 0; kind < kKindCount; ++kind) {
    std::vector<std::string>& keys = index.keys[kind];
    std::sort(keys.begin(), keys.end());
    if (keys.size() > 0xFFFFu) {
      result.errors.push_back(
          LoadIssue{def_kind_prefix(static_cast<DefKind>(kind)), "",
                    "too many defs (" + std::to_string(keys.size()) + "), DefId is uint16"});
      continue;
    }
    for (std::size_t position = 0; position < keys.size(); ++position) {
      index.ids.emplace(keys[position], static_cast<DefId>(position + 1));
    }
  }
  if (!result.errors.empty()) {
    return finish();
  }

  // --- проход 2: сборка def'ов в staging ------------------------------------
  RegistryStore staging;
  TagTable staging_tags;
  LoadContext context{index, staging_tags};
  context.fail_on_unresolved_reference = options.fail_on_unresolved_reference;

  for (const PendingFile& file : pending) {
    simdjson::dom::parser parser;
    simdjson::dom::element document;
    std::string parse_error;
    if (!load_document(file.path, parser, document, parse_error)) {
      result.errors.push_back(LoadIssue{file.relative, "", "invalid JSON: " + parse_error});
      continue;
    }
    simdjson::dom::object object;
    if (document.get_object().get(object) != simdjson::SUCCESS) {
      result.errors.push_back(LoadIssue{file.relative, "", "expected a JSON object"});
      continue;
    }

    ParseSink sink{staging, context, file.relative, result};
    bool parsed = false;
    switch (file.kind) {
    case DefKind::Material:
      parsed = loader_detail::parse_material(sink, object);
      break;
    case DefKind::Item:
      parsed = loader_detail::parse_item(sink, object);
      break;
    case DefKind::Creature:
      parsed = loader_detail::parse_creature(sink, object);
      break;
    case DefKind::Recipe:
      parsed = loader_detail::parse_recipe(sink, object);
      break;
    case DefKind::Machine:
      parsed = loader_detail::parse_machine(sink, object);
      break;
    case DefKind::Faction:
      parsed = loader_detail::parse_faction(sink, object);
      break;
    case DefKind::BodyPlan:
      parsed = loader_detail::parse_body_plan(sink, object);
      break;
    case DefKind::Condition:
      parsed = loader_detail::parse_condition(sink, object);
      break;
    case DefKind::Thought:
      parsed = loader_detail::parse_thought(sink, object);
      break;
    case DefKind::Skill:
      parsed = loader_detail::parse_skill(sink, object);
      break;
    case DefKind::Fluid:
      parsed = loader_detail::parse_fluid(sink, object);
      break;
    case DefKind::Gas:
      parsed = loader_detail::parse_gas(sink, object);
      break;
    case DefKind::Tool:
      parsed = loader_detail::parse_tool(sink, object);
      break;
    case DefKind::Event:
      parsed = loader_detail::parse_event(sink, object);
      break;
    case DefKind::Syndrome:
      parsed = loader_detail::parse_syndrome(sink, object);
      break;
    case DefKind::Interaction:
      parsed = loader_detail::parse_interaction(sink, object);
      break;
    case DefKind::Plant:
      parsed = loader_detail::parse_plant(sink, object);
      break;
    case DefKind::Count:
      break;
    }
    if (parsed) {
      ++result.files_loaded;
      ++result.defs_loaded;
      ++result.by_kind[static_cast<std::size_t>(file.kind)];
    }
  }

  if (!result.errors.empty()) {
    return finish(); // существующий store/tags не тронуты
  }

  staging.finalize();

  // Контроль: DefId, заложенные в ссылки, обязаны совпасть с назначенными.
  const Registry view = staging.view();
  for (const PendingFile& file : pending) {
    const DefId expected = index.find(file.key);
    const DefId actual = view.find(file.key);
    if (actual != expected) {
      result.errors.push_back(LoadIssue{file.relative, "id",
                                        "registry assigned DefId " + std::to_string(actual) +
                                            " instead of predicted " + std::to_string(expected)});
    }
  }
  if (!result.errors.empty()) {
    return finish();
  }

  store = std::move(staging);
  tags = std::move(staging_tags);
  return finish();
}

} // namespace nd::data
