# Цель «registry» (T0.9): умбрелла-регистрация модулей.
#
# Зона файла: src/registry/** (integrator, AGENTS.md §2). Цель собирается
# отдельно и линкует все модульные статические библиотеки, поэтому
# src/registry/register_all.cpp проверяется компилятором и линкером, а
# отсутствие register_<module>() обнаруживается сразу.
#
# Собирать: cmake --build build/debug --target registry

add_library(registry STATIC register_all.cpp)

target_include_directories(
    registry
    PRIVATE "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")

target_link_libraries(
    registry
    PUBLIC core data world worldgen sim entities industry combat economy render
           ui_bridge ml modding save)

neon_set_warnings(registry)

set_target_properties(registry PROPERTIES FOLDER "registry")
