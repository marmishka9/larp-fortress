# Цель модуля «ml» (T0.9): собирается отдельно от остальных зон.
#
# Зона файла: src/ml/** (AGENTS.md §2). Корневой CMakeLists.txt
# подключает этот файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Собирать: cmake --build build/debug --target ml
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены (AGENTS.md §2).

add_library(ml STATIC ml.cpp)

target_include_directories(
    ml
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(ml PUBLIC neon_deps)

neon_set_warnings(ml)

set_target_properties(ml PROPERTIES FOLDER "modules")

include("${PROJECT_SOURCE_DIR}/cmake/NeonDepthsModule.cmake")
neon_add_module_subdirs(ml)
