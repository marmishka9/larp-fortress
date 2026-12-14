# Цель entities_medical (M7-MED-01, M30-MED-02): медицина поверх
# Body/Health/Wound и очередь лечения.
#
# Зона файла: src/entities/medical/** (AGENTS.md §2). Подключается
# автоматически из src/entities/CMakeLists.txt через neon_add_module_subdirs
# и линкуется в модуль entities, поэтому отдельная цель собирает зону, не
# трогая общие файлы и соседние подзоны.
#
# Собирать:
#   bash scripts/configure-task.sh M7-MED-01
#   cmake --build build/tasks/M7-MED-01 --target entities_medical
#
# Зависимости: только include/contracts/** и EnTT (neon_deps, его тянет
# contracts/core.hpp). Ни core.cpp, ни data.cpp, ни entities_body не нужны:
# контрактные структуры header-only, а адресация частей продублирована в
# medical_detail.hpp. Межмодульные включения src/<module>/** запрещены
# (AGENTS.md §2), поэтому src/entities/body/** не подключается.

add_library(entities_medical STATIC medical_system.cpp medical_healing.cpp
                                      treatment_queue.cpp)

target_include_directories(
    entities_medical
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(entities_medical PUBLIC neon_deps)

neon_set_warnings(entities_medical)

set_target_properties(entities_medical PROPERTIES FOLDER "modules/entities")
