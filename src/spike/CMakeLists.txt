# src/spike — запускаемый тонкий срез M1.5 (SPK-CORE-01).
#
# Зона: src/spike/** (AGENTS.md §2). Корневой CMakeLists.txt подключает этот
# файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Цели:
#   * spike_core — состояние мира, копание, тик, ASCII-кадр, save/load
#     (его линкуют unit-тесты tests/spike/core/**);
#   * spike — CLI-бинарник, кладётся в <build>/bin/spike.
#
# Линкуются только core-модули (core, core_ecs, core_time, core_rng).
# registry/godot сюда не тянутся: спайк должен работать headless.
#
# Собирать: cmake --build build/tasks/SPK-CORE-01 --target spike

add_library(spike_core STATIC spike_core.cpp)

target_include_directories(
    spike_core
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
           "${PROJECT_SOURCE_DIR}/src/core"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(spike_core PUBLIC core core_ecs core_time core_rng)

neon_set_warnings(spike_core)

set_target_properties(spike_core PROPERTIES FOLDER "spike")

add_executable(spike spike.cpp)

target_link_libraries(spike PRIVATE spike_core core core_ecs core_time core_rng)

neon_set_warnings(spike)

set_target_properties(
    spike
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "spike")
