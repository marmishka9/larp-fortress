# Цель data_tags (M2-TAGS-01/02): интернирование строк тегов в стабильные TagId
# и индекс для запросов по маске/категории.
#
# Зона файла: src/data/tags/** (AGENTS.md §2). Подключается автоматически из
# src/data/CMakeLists.txt через neon_add_module_subdirs(data) и линкуется в
# модульную библиотеку `data`.
#
# Собирать: cmake --build build/tasks/M2-TAGS-02 --target data_tags
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).

add_library(data_tags STATIC tag_table.cpp tag_index.cpp)

target_include_directories(
    data_tags
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(data_tags PUBLIC neon_deps)

neon_set_warnings(data_tags)

set_target_properties(data_tags PROPERTIES FOLDER "modules/data")
