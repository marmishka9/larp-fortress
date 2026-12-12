# Цель industry_machines (M6-MACHINES-01): станки, рецепты, очередь заказов.
#
# Зона файла: src/industry/machines/** (AGENTS.md §2). src/industry/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# industry_machines в модуль industry, поэтому цель собирается отдельно, не
# трогая src/industry/industry.cpp.
#
# Собирать: cmake --build build/tasks/M6-MACHINES-01 --target industry_machines
# Тест:     ctest --test-dir build/tasks/M6-MACHINES-01 -R industry_machines
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# Почему нет `industry` в target_link_libraries: по правилу
# cmake/NeonDepthsModule.cmake подцель модуля не линкует родительский модуль
# (получился бы цикл industry -> industry_machines -> industry). Задача
# M6-MACHINES-01 просит `industry core data`; `industry` заменён на `core data`
# — именно они дают EntityId/Vec3i и DefId/ItemStack/RecipeDef, а модуль
# industry агрегирует эту цель. Такое же решение принято в M6-BELT-01,
# M6-FLUIDS-01 и M6-LOGIC-01.

add_library(industry_machines STATIC machines.cpp)

target_include_directories(
    industry_machines
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(industry_machines PUBLIC core data neon_deps)

neon_set_warnings(industry_machines)

set_target_properties(industry_machines PROPERTIES FOLDER "modules/industry")
