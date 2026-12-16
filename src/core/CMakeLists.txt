# Цель модуля «core» (T0.9): собирается отдельно от остальных зон.
#
# Зона файла: src/core/** (AGENTS.md §2). Корневой CMakeLists.txt
# подключает этот файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Собирать: cmake --build build/debug --target core
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены (AGENTS.md §2).

add_library(core STATIC core.cpp)

# Archive::bytes is a hot bulk-copy path (saves); at -O0 libc++ vector
# resize becomes a per-element loop. Keep core optimized even in Debug.
# MSVC в Debug передаёт /RTC1, несовместимый с /O2 (D8016): оптимизацию
# включаем только для gcc/clang.
if(NOT MSVC)
    target_compile_options(core PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()

target_include_directories(
    core
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(core PUBLIC neon_deps)

neon_set_warnings(core)

set_target_properties(core PROPERTIES FOLDER "modules")

include("${PROJECT_SOURCE_DIR}/cmake/NeonDepthsModule.cmake")
neon_add_module_subdirs(core)
