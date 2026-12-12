# Цель модуля «render» (T0.9): собирается отдельно от остальных зон.
#
# Зона файла: src/render/** (AGENTS.md §2). Корневой CMakeLists.txt
# подключает этот файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Собирать: cmake --build build/debug --target render
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены (AGENTS.md §2).

add_library(render STATIC render.cpp)

target_include_directories(
    render
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(render PUBLIC neon_deps)

neon_set_warnings(render)

set_target_properties(render PROPERTIES FOLDER "modules")

include("${PROJECT_SOURCE_DIR}/cmake/NeonDepthsModule.cmake")
neon_add_module_subdirs(render)
