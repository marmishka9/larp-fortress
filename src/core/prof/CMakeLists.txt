# Цель core_prof (M1-PROF-01): профилирование и бюджеты систем.
#
# Зона: src/core/prof/** (AGENTS.md §2). Подключается автоматически из
# src/core/CMakeLists.txt через neon_add_module_subdirs(core).
#
# Собирать: cmake --build build/tasks/M1-PROF-01 --target core_prof

add_library(core_prof STATIC prof.cpp)

target_include_directories(
    core_prof
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(core_prof PUBLIC neon_deps)

neon_set_warnings(core_prof)

set_target_properties(core_prof PROPERTIES FOLDER "modules/core")
