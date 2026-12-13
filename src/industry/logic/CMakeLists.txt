# Цель industry_logic (M6-LOGIC-01/02): логические схемы, сенсоры, таймеры,
# счётчики и фронты.
#
# Зона: src/industry/logic/** (AGENTS.md §2). Подключается автоматически из
# src/industry/CMakeLists.txt через neon_add_module_subdirs(industry) и
# линкуется в модуль industry.
#
# Реализует контрактный `nd::SignalNetwork`
# (include/contracts/industry.hpp): интернирование имён, int32-сигналы,
# комбинаторы, датчики, исполнители и оценка 4 Гц в топологическом порядке.
#
# Собирать: cmake --build build/tasks/M6-LOGIC-02 --target industry_logic
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# Почему нет `industry` в target_link_libraries: по правилу
# cmake/NeonDepthsModule.cmake подцель модуля НЕ линкует родительский модуль
# (получился бы цикл industry -> industry_logic -> industry). Задача
# M6-LOGIC-01 просит `industry core data`; `industry` заменён на `core data` —
# именно они дают SignalId/Vec3i/EnTT, а модуль industry агрегирует эту цель.
# Такое же решение принято в M6-BELT-01 и M6-FLUIDS-01.

add_library(industry_logic STATIC logic.cpp logic_system.cpp)

target_include_directories(
    industry_logic
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(industry_logic PUBLIC core data neon_deps)

neon_set_warnings(industry_logic)

set_target_properties(industry_logic PROPERTIES FOLDER "modules/industry")
