# Цель modding_lua (M10-LUA-01): Lua 5.4 sandbox-хост модов.
#
# Зона файла: src/modding/lua/** (AGENTS.md §2). src/modding/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# modding_lua в модуль modding, поэтому отдельная цель собирает зону, не трогая
# src/modding/modding.cpp.
#
# Собирать: cmake --build build/tasks/M10-LUA-01 --target modding_lua
# Тест:     ctest --test-dir build/tasks/M10-LUA-01 -R modding_lua
#
# Почему нет `modding` в target_link_libraries: по правилу
# cmake/NeonDepthsModule.cmake подцель модуля НЕ линкует родительский модуль
# (получился бы цикл modding -> modding_lua -> modding). Контракт modding.hpp —
# header-only и включает только core.hpp, поэтому достаточно `core`.
#
# neon_lua — зафиксированная зависимость (ADR-0016,
# cmake/NeonDepthsDependencies.cmake). Заголовки Lua наружу не выходят (pimpl),
# поэтому связь PRIVATE: потребители видят только contracts/modding.hpp.
#
# data_registry — read-only API дефов из Lua (M10-MOD-03): хосту нужен Registry
# view (contracts/data.hpp). Связь PRIVATE: наружу виден только контракт
# modding.hpp, а заголовки data не протекают.

add_library(modding_lua STATIC lua_mod_host.cpp)

target_include_directories(
    modding_lua
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(modding_lua PUBLIC core PRIVATE neon_lua data_registry)

neon_set_warnings(modding_lua)

set_target_properties(modding_lua PROPERTIES FOLDER "modules/modding")
