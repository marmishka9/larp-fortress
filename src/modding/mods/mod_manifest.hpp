#pragma once

// ---------------------------------------------------------------------------
// src/modding/mods/mod_manifest.hpp — манифест JSON-мода (M10-MODS-01).
//
// Зона: src/modding/mods/** (AGENTS.md §2). Манифест читается из
// `mods/<id>/mod.json`; `id`, `name`, `version` обязательны, `dependencies`
// необязателен (по умолчанию пуст). `data_dir` — `<каталог мода>/data`;
// наличие каталога проверяет загрузчик, сам манифест путь не навязывает.
//
// Владение: строки и пути принадлежат манифесту; никаких внешних указателей.
// ---------------------------------------------------------------------------

#include <filesystem>
#include <string>
#include <vector>

namespace nd::modding {

struct ModManifest {
  std::string id;
  std::string name;
  std::string version;
  std::vector<std::string> dependencies; // id модов, которые грузятся раньше
  std::filesystem::path data_dir;        // <каталог мода>/data
};

} // namespace nd::modding
