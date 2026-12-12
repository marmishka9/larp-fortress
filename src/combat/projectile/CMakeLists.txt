# Цель combat_projectile (M7-BALLISTICS-01): баллистика и попадания.
#
# Зона файла: src/combat/projectile/** (AGENTS.md §2). src/combat/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# combat_projectile в модуль combat, поэтому отдельная цель собирает зону, не
# трогая src/combat/combat.cpp.
#
# Собирать: cmake --build build/tasks/M7-BALLISTICS-01 --target combat_projectile
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# Задача просит линковать `combat entities world core`. Символы, которые
# реально нужны: World::at/in_bounds (world), Rng (core), Body/BodyPart/Projectile
# — типы контрактов (компилируются в цель, символов не требуют). Ссылку на
# родительский модуль не добавляем: подцель по правилу
# cmake/NeonDepthsModule.cmake сама агрегируется в combat, и combat <-> подцель
# — цикл (для STATIC он допустим, см. комментарий в
# src/entities/body/CMakeLists.txt, но здесь он не нужен: combat.hpp не
# объявляет функций, которые реализует эта цель). Такой же выбор уже сделан в
# src/industry/belts/CMakeLists.txt.
add_library(combat_projectile STATIC ballistics.cpp)

target_include_directories(
    combat_projectile
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(combat_projectile PUBLIC core entities world neon_deps)

neon_set_warnings(combat_projectile)

set_target_properties(combat_projectile PROPERTIES FOLDER "modules/combat")
