# Цель data_validate (M2-VAL-01): ссылочная целостность и reachability дефов.
#
# Зона файла: src/data/validate/** (AGENTS.md §2). Подключается автоматически
# из src/data/CMakeLists.txt через neon_add_module_subdirs(data) и линкуется в
# модульную библиотеку `data`.
#
# Собирать: cmake --build build/tasks/M2-VAL-01 --target data_validate
# Видимые заголовки: include/contracts/**. def_loader.hpp, registry_store.hpp и
# tag_table.hpp — модульные заголовки data; их include-каталоги добавляются
# приватно, в контракт они не попадают.

add_library(data_validate STATIC data_validator.cpp validate_data.cpp)

target_include_directories(
    data_validate
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts"
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${PROJECT_SOURCE_DIR}/src/data/loader"
            "${PROJECT_SOURCE_DIR}/src/data/registry"
            "${PROJECT_SOURCE_DIR}/src/data/tags")

target_link_libraries(data_validate PUBLIC data_loader data_registry data_tags neon_deps)

neon_set_warnings(data_validate)

set_target_properties(data_validate PROPERTIES FOLDER "modules/data")
