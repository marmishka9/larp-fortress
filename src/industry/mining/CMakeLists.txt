# Цель industry_mining (M6-MINING-01): автоматическая добыча.
#
# Зона файла: src/industry/mining/** (AGENTS.md §2). Подключается автоматически
# из src/industry/CMakeLists.txt через neon_add_module_subdirs(industry) и
# линкуется в модуль industry, поэтому отдельная цель собирает зону, не трогая
# src/industry/industry.cpp.
#
# Модель: буровые/комбайны/нефтекачки/насосы читают ресурс из Tile, истощают
# жилу (material=0) или пласт (liquid_level), выдают ItemStack/литры, уважают
# power_draw_w и тикают 20 Гц (жидкости 10 Гц). Контракты не меняются.
#
# Собирать: cmake --build build/tasks/M6-MINING-01 --target industry_mining
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
#
# `world` нужен для символов World::at/mark_dirty (Tile — часть контракта
# world.hpp). `industry` в target_link_libraries НЕ линкуем: industry агрегирует
# industry_mining, обратная ссылка дала бы цикл (см. M6-BELT-01). Символы
# контракта industry.hpp этой зоне не нужны — она работает с Tile/ItemStack.

add_library(industry_mining STATIC mining.cpp)

target_include_directories(
    industry_mining
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(industry_mining PUBLIC world core data)

neon_set_warnings(industry_mining)

set_target_properties(industry_mining PROPERTIES FOLDER "modules/industry")
