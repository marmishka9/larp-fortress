# Цель ml_dialogue (M10-ML-04): ML-диалоги жителей поверх контрактного
# nd::MlClient — промпт из имени/роли/настроения/события, LRU-кэш и
# детерминированный fallback-банк реплик (RU/EN).
#
# Зона файла: src/ml/dialogue/** (AGENTS.md §2). src/ml/CMakeLists.txt
# подключает этот файл автоматически (neon_add_module_subdirs) и линкует
# ml_dialogue в модуль ml, поэтому цель собирается отдельно от остальных зон.
#
# Собирать: cmake --build build/tasks/M10-ML-04 --target ml_dialogue
# Тест:     ctest --test-dir build/tasks/M10-ML-04 -R ml_dialogue --output-on-failure
#
# Сеть не используется: зависит только от контрактов (header-only) и core,
# cpp-httplib/simdjson не подключаются (это зона src/ml/client/**).

add_library(ml_dialogue STATIC dialogue_service.cpp)

target_include_directories(
    ml_dialogue
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}"
            "${PROJECT_SOURCE_DIR}/src/ml")

# core даёт include-путь EnTT, который тянет contracts/core.hpp (а через него —
# contracts/sim.hpp с Mood); собственный код диалогов от core-символов не
# зависит.
target_link_libraries(ml_dialogue PUBLIC core)

neon_set_warnings(ml_dialogue)

set_target_properties(ml_dialogue PROPERTIES FOLDER "modules/ml")
