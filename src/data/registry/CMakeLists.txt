# Цель data_registry (M2-REG-01): владелец дефов и Registry view.
#
# Зона файла: src/data/registry/** (AGENTS.md §2). Корневой
# src/data/CMakeLists.txt подключает этот файл автоматически
# (neon_add_module_subdirs) и линкует data_registry в модуль data.
#
# Собирать: cmake --build build/tasks/M2-REG-01 --target data_registry
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).

add_library(data_registry STATIC registry.cpp)

target_include_directories(
    data_registry
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(data_registry PUBLIC neon_deps)

neon_set_warnings(data_registry)

set_target_properties(data_registry PROPERTIES FOLDER "modules/data")
