# Цель entities_body (M5-BODY-01): тело из BodyPlanDef + раны/кровь/смерть.
#
# Зона файла: src/entities/body/** (AGENTS.md §2). Подключается автоматически
# из src/entities/CMakeLists.txt через neon_add_module_subdirs(entities).
#
# Собирать: cmake --build build/tasks/M5-BODY-01 --target entities_body
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены; nd::DamageEvent
# приходит только заголовком include/contracts/combat.hpp, поэтому цель combat
# не нужна.

add_library(entities_body STATIC body_factory.cpp health_system.cpp)

target_include_directories(
    entities_body
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

# entities/core/data нужны для символов контрактов (Archive/Rng/Registry).
# Цикл entities <-> entities_body допустим для STATIC-библиотек: модульная
# библиотека агрегирует свои субмодули (cmake/NeonDepthsModule.cmake).
target_link_libraries(entities_body PUBLIC neon_deps PRIVATE core data)

neon_set_warnings(entities_body)

set_target_properties(entities_body PROPERTIES FOLDER "modules/entities")
