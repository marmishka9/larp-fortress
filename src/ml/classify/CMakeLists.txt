# Цель ml_classify (M10-ML-02/M10-ML-03): детерминированный классификатор
# намерений поверх контрактного nd::MlClient (с LRU-кэшем и локальным
# fallback) и роутер свободного текста в CommandSpec (имя + i32/f32/text).
#
# Зона файла: src/ml/classify/** (AGENTS.md §2). src/ml/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# ml_classify в модуль ml, поэтому цель собирается отдельно от остальных зон.
#
# Собирать: cmake --build build/tasks/M10-ML-03 --target ml_classify
# Тест:     ctest --test-dir build/tasks/M10-ML-03 -R ml_classify --output-on-failure
#
# Сеть не используется: зависит только от контрактов (header-only) и core,
# cpp-httplib/simdjson не подключаются (это зона src/ml/client/**).

add_library(ml_classify STATIC intent_classifier.cpp command_router.cpp)

target_include_directories(
    ml_classify
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

# core даёт include-путь EnTT, который тянет contracts/core.hpp; собственный
# код классификатора от core-символов не зависит.
target_link_libraries(ml_classify PUBLIC core)

neon_set_warnings(ml_classify)

set_target_properties(ml_classify PROPERTIES FOLDER "modules/ml")
