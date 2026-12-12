# Цель core_time (M1-TIME-01): тик, календарь, скорости.
#
# Зона: src/core/time/** (AGENTS.md §2). Цель подключается автоматически через
# src/core/CMakeLists.txt -> neon_add_module_subdirs(core).
#
# Собирать: cmake --build build/tasks/M1-TIME-01 --target core_time

add_library(core_time STATIC time.cpp)

target_include_directories(
    core_time
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(core_time PUBLIC neon_deps)

neon_set_warnings(core_time)

set_target_properties(core_time PROPERTIES FOLDER "modules/core")
