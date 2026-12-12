# Цель `data_loc` — локализация ru/en (задача M2-LOC-01).
#
# Зона: src/data/loc/** (AGENTS.md §2). Подключается автоматически из
# src/data/CMakeLists.txt (neon_add_module_subdirs) и линкуется в `data`.
#
# Собирать: cmake --build build/tasks/M2-LOC-01 --target data_loc
# Заголовок locale_table.hpp отдаётся наружу, чтобы тесты и UI-граница
# включали его напрямую.

add_library(data_loc STATIC locale_table.cpp)

target_include_directories(
    data_loc
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

# simdjson приходит через neon_deps (ADR-0014); сторонних зависимостей нет.
target_link_libraries(data_loc PUBLIC neon_deps)

neon_set_warnings(data_loc)

set_target_properties(data_loc PROPERTIES FOLDER "modules/data")
