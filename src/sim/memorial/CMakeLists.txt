# Цель sim_memorial (M5-MEMORIAL-01): могилы, похороны и скорбь.
#
# Зона файла: src/sim/memorial/** (AGENTS.md §2). src/sim/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# sim_memorial в модуль sim; отдельная цель позволяет собрать зону, не трогая
# src/sim/sim.cpp.
#
# Собирать: cmake --build build/tasks/M5-MEMORIAL-01 --target sim_memorial
# Видимые заголовки: include/contracts/** (core/sim/worldgen) и EnTT
# (neon_deps). Ссылка на `sim` здесь была бы циклом. Межмодульных включений из
# src/<module>/** нет: модуль работает только с контрактными типами.

add_library(sim_memorial STATIC memorial.cpp)

target_include_directories(
    sim_memorial
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_memorial PUBLIC core neon_deps)

neon_set_warnings(sim_memorial)

set_target_properties(sim_memorial PROPERTIES FOLDER "modules/sim")
