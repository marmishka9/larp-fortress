add_library(core_rng STATIC rng.cpp rng_streams.cpp)

target_include_directories(
    core_rng
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

# rng_streams.cpp использует Archive из core (src/core/core.cpp), а core
# транзитивно линкует core_rng как подмодуль. Цикл статических библиотек:
# CMake повторяет libcore.a в строке линковки, иначе GNU ld падает с
# undefined reference к Archive::bytes.
target_link_libraries(core_rng PUBLIC neon_deps PRIVATE "$<LINK_ONLY:core>")

neon_set_warnings(core_rng)

# Rng — горячий путь: приёмка M1-RNG-01 требует >500M чисел/с и 10M < 100 мс.
# Задача конфигурируется Debug (scripts/configure-task.sh), поэтому включаем
# оптимизацию только для этой библиотеки в Debug; Release уже собирается с -O2+.
# Флаг идёт после конфигурационных, поэтому перекрывает неявный -O0.
if(NOT MSVC)
    target_compile_options(core_rng PRIVATE "$<$<CONFIG:Debug>:-O2>")
endif()

set_target_properties(core_rng PROPERTIES FOLDER "modules/core")
