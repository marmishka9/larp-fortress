# Цель industry_belts (M6-BELT-01): конвейеры, вставки и сеть лент.
#
# Зона файла: src/industry/belts/** (AGENTS.md §2). src/industry/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# industry_belts в модуль industry, поэтому отдельная цель собирает зону, не
# трогая src/industry/industry.cpp.
#
# Собирать: cmake --build build/tasks/M6-BELT-01 --target industry_belts
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# Почему нет `industry` в target_link_libraries: по правилу
# cmake/NeonDepthsModule.cmake подцель модуля НЕ линкует родительский модуль
# (получился бы цикл industry -> industry_belts -> industry). Задача
# M6-BELT-01 просит `industry core data`; `industry` заменён на `core data` —
# именно они дают Vec3i/EntityId и DefId/ItemStack, а реализация контракта
# industry.hpp (BeltSegment::update и т.п.) остаётся в самом модуле.

add_library(industry_belts STATIC belts.cpp)

target_include_directories(
    industry_belts
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(industry_belts PUBLIC core data neon_deps)

neon_set_warnings(industry_belts)

set_target_properties(industry_belts PROPERTIES FOLDER "modules/industry")
