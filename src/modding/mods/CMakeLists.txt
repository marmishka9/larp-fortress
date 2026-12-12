# Цель modding_mods (M10-MODS-01): JSON-манифесты модов, порядок загрузки и
# загрузка их data/ в RegistryStore/TagTable через DefLoader.
#
# Зона файла: src/modding/mods/** (AGENTS.md §2). Подключается автоматически
# из src/modding/CMakeLists.txt через neon_add_module_subdirs(modding) и
# линкуется в модульную библиотеку `modding`.
#
# Собирать: cmake --build build/tasks/M10-MODS-01 --target modding_mods
# Тест:     ctest --test-dir build/tasks/M10-MODS-01 -R modding_mods
#
# src/data/** подключается по заданию M10-MODS-01 (DefLoader). Заголовки data
# модульные, не контрактные: их include-каталоги добавлены приватно.

add_library(modding_mods STATIC mod_loader.cpp)

target_include_directories(
    modding_mods
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts"
            "${PROJECT_SOURCE_DIR}/src/data/loader"
            "${PROJECT_SOURCE_DIR}/src/data/registry"
            "${PROJECT_SOURCE_DIR}/src/data/tags")

target_link_libraries(modding_mods PUBLIC data_loader data_registry data_tags core)

neon_set_warnings(modding_mods)

set_target_properties(modding_mods PROPERTIES FOLDER "modules/modding")
