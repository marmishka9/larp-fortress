# Цель industry_fluids (M6-FLUIDS-01): трубы, давление, потоки.
#
# Зона: src/industry/fluids/** (AGENTS.md §2). Подключается автоматически из
# src/industry/CMakeLists.txt через neon_add_module_subdirs(industry) и
# линкуется в модуль industry.
#
# Модель: граф труб/насосов/клапанов/баков, давление = объём/ёмкость, поток
# 10 Гц с ограничением пропускной способности, без смешивания разных FluidId.
# Реализует контрактный `nd::PipeNetwork` (include/contracts/industry.hpp).
#
# Собирать: cmake --build build/tasks/M6-FLUIDS-01 --target industry_fluids
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).

add_library(industry_fluids STATIC pipe_network.cpp fluid_system.cpp)

target_include_directories(
    industry_fluids
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

# industry/core/data — по задаче M6-FLUIDS-01 (core/data дают DefId/Vec3i и
# EnTT через neon_deps). Цикл industry <-> industry_fluids для STATIC-цели
# CMake разрешает повтором архивов при линковке.
target_link_libraries(industry_fluids PUBLIC core data)

neon_set_warnings(industry_fluids)

set_target_properties(industry_fluids PROPERTIES FOLDER "modules/industry")
