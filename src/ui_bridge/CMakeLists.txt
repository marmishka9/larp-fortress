# Цель модуля «ui_bridge» (T0.9): собирается отдельно от остальных зон.
#
# Зона файла: src/ui_bridge/** (AGENTS.md §2). Корневой CMakeLists.txt
# подключает этот файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Собирать: cmake --build build/debug --target ui_bridge
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены (AGENTS.md §2).

add_library(ui_bridge STATIC ui_bridge.cpp concrete_sim_api.cpp)

target_include_directories(
    ui_bridge
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(ui_bridge PUBLIC neon_deps)

neon_set_warnings(ui_bridge)

set_target_properties(ui_bridge PROPERTIES FOLDER "modules")

include("${PROJECT_SOURCE_DIR}/cmake/NeonDepthsModule.cmake")
neon_add_module_subdirs(ui_bridge)
