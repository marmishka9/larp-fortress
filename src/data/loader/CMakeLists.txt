# Цель data_loader (M2-LOAD-01, M2-DATA-03): загрузчик JSON-дефов (simdjson) в
# RegistryStore и TagTable + hot reload по mtime/hash.
#
# Зона файла: src/data/loader/** (AGENTS.md §2). Подключается автоматически из
# src/data/CMakeLists.txt через neon_add_module_subdirs(data) и линкуется в
# модульную библиотеку `data`.
#
# Собирать: cmake --build build/tasks/M2-LOAD-01 --target data_loader
# Видимые заголовки: include/contracts/**. registry_store.hpp и tag_table.hpp —
# модульные заголовки data; их include-каталоги добавляются приватно, в контракт
# они не попадают.

add_library(
    data_loader STATIC
    def_loader.cpp
    hot_reloader.cpp
    json_fields.cpp
    loader_util.cpp
    parse_world.cpp
    parse_simple.cpp
    parse_actors.cpp
    parse_df.cpp)

target_include_directories(
    data_loader
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts"
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${PROJECT_SOURCE_DIR}/src/data/registry"
            "${PROJECT_SOURCE_DIR}/src/data/tags")

target_link_libraries(data_loader PUBLIC data_registry data_tags neon_deps)

neon_set_warnings(data_loader)

set_target_properties(data_loader PROPERTIES FOLDER "modules/data")
