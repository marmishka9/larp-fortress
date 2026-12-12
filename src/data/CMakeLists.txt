# Цель модуля «data» (T0.9): собирается отдельно от остальных зон.
#
# Зона файла: src/data/** (AGENTS.md §2). Корневой CMakeLists.txt
# подключает этот файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Собирать: cmake --build build/debug --target data
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены (AGENTS.md §2).

add_library(data STATIC data.cpp)

target_include_directories(
    data
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(data PUBLIC neon_deps)

neon_set_warnings(data)

set_target_properties(data PROPERTIES FOLDER "modules")

include("${PROJECT_SOURCE_DIR}/cmake/NeonDepthsModule.cmake")
neon_add_module_subdirs(data)
