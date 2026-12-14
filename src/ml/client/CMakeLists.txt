# Цель ml_client (M10-ML-01): необязательный OpenAI-совместимый клиент.
#
# Зона файла: src/ml/client/** (AGENTS.md §2). src/ml/CMakeLists.txt подключает
# этот файл автоматически (neon_add_module_subdirs) и линкует ml_client в модуль
# ml, поэтому отдельная цель собирает зону, не трогая src/ml/ml.cpp.
#
# Собирать: cmake --build build/tasks/M10-ML-01 --target ml_client
# Видимые заголовки: include/contracts/** и EnTT/simdjson (neon_deps).
#
# Почему нет `ml` в target_link_libraries: по правилу
# cmake/NeonDepthsModule.cmake подцель модуля НЕ линкует родительский модуль
# (получился бы цикл ml -> ml_client -> ml). Контракт ml.hpp — header-only,
# поэтому клиенту достаточно `core` (Tick/EntityId) и зависимостей.
#
# cpp-httplib линкуется только здесь (ADR-0015): остальные модули сеть не тянут.

add_library(ml_client STATIC http_ml_client.cpp)

target_include_directories(
    ml_client
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}"
            "${PROJECT_SOURCE_DIR}/src/ml")

target_link_libraries(ml_client PUBLIC core neon_deps)

# cpp-httplib v0.70.0 — header-only (HTTPLIB_COMPILE=OFF), поэтому библиотека
# компилируется в TU ml_client. Явный simdjson — по задаче M10-ML-01.
if(TARGET httplib::httplib)
    target_link_libraries(ml_client PUBLIC httplib::httplib)
elseif(TARGET httplib)
    target_link_libraries(ml_client PUBLIC httplib)
else()
    message(FATAL_ERROR "ml_client: цель cpp-httplib не найдена (ожидалась httplib::httplib)")
endif()

if(TARGET simdjson::simdjson)
    target_link_libraries(ml_client PUBLIC simdjson::simdjson)
elseif(TARGET simdjson)
    target_link_libraries(ml_client PUBLIC simdjson)
endif()

neon_set_warnings(ml_client)

set_target_properties(ml_client PROPERTIES FOLDER "modules/ml")
