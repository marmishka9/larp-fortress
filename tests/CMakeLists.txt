# tests/ — общий тестовый каркас «Глубины» (T0.11).
#
# Зона: tests/** (tester, AGENTS.md §2). Корневой CMakeLists.txt подключает
# этот файл автоматически, если он существует.
#
# Что здесь есть:
#   * `neon_tests` — контрактные smoke-тесты (Catch2 v3.5+ из системы или
#     FetchContent; если Catch2 недоступен офлайн — встроенный mini-раннер,
#     см. support/mini_test.hpp);
#   * `neon_golden_smoke` — скелет golden-сценария с флагами
#     `--workers=1 --fixed-rng`; реальная сцена появится в M1;
#   * цель `tests`, чтобы `cmake --build <build> --target tests` собирал весь
#     набор (имена целей модулей остаются за их владельцами);
#   * авто-подключение `tests/*/CMakeLists.txt` и `tests/*/*/CMakeLists.txt`,
#     чтобы модульные зоны (например tests/dryrun/a, tests/perf) добавляли
#     свои тесты, не трогая этот файл (AGENTS.md §2);
#   * CTest-регистрация через `add_test` (без Catch2 discovery): так набор
#     одинаково работает и с Catch2, и с fallback-раннером.
#
# Требования: собирается при `-DNEON_BUILD_GODOT=OFF -DNEON_BUILD_TOOLS=OFF`
# и не зависит от tools/**.

include(FetchContent)

# --- выбор тестового фреймворка -------------------------------------------
# Порядок: системный Catch2 -> скачанный архив Catch2 -> mini-раннер.
# Скачивание проверяет статус через file(DOWNLOAD), поэтому отсутствие сети
# даёт предупреждение и рабочий fallback, а не FATAL_ERROR на configure.

option(NEON_FETCH_CATCH2 "Скачивать Catch2 для тестов, если его нет в системе" ON)

set(NEON_TESTS_USE_CATCH2 OFF)

find_package(Catch2 3.5 QUIET CONFIG)
if(Catch2_FOUND)
    set(NEON_TESTS_USE_CATCH2 ON)
    message(STATUS "neon tests: Catch2 ${Catch2_VERSION} (системный)")
else()
    set(_neon_catch2_tag "v3.5.2")
    set(_neon_catch2_url
        "https://github.com/catchorg/Catch2/archive/refs/tags/${_neon_catch2_tag}.tar.gz")
    set(_neon_catch2_sha256
        "269543a49eb76f40b3f93ff231d4c24c27a7e16c90e47d2e45bcc564de470c6e")
    set(_neon_catch2_archive
        "${CMAKE_BINARY_DIR}/_deps/catch2-${_neon_catch2_tag}.tar.gz")
    set(_neon_catch2_ready FALSE)

    if(NEON_FETCH_CATCH2)
        if(EXISTS "${_neon_catch2_archive}")
            set(_neon_catch2_ready TRUE)
        else()
            message(STATUS "neon tests: скачивание Catch2 ${_neon_catch2_tag}")
            file(
                DOWNLOAD "${_neon_catch2_url}" "${_neon_catch2_archive}"
                STATUS _neon_catch2_download_status
                TLS_VERIFY ON)
            list(GET _neon_catch2_download_status 0 _neon_catch2_code)
            if(_neon_catch2_code EQUAL 0)
                set(_neon_catch2_ready TRUE)
            else()
                list(GET _neon_catch2_download_status 1 _neon_catch2_reason)
                message(STATUS "neon tests: Catch2 не скачан (${_neon_catch2_reason})")
            endif()
        endif()
    endif()

    if(_neon_catch2_ready)
        FetchContent_Declare(
            catch2
            URL "${_neon_catch2_archive}"
            URL_HASH "SHA256=${_neon_catch2_sha256}"
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(catch2)
        set(NEON_TESTS_USE_CATCH2 ON)
        message(STATUS "neon tests: Catch2 ${_neon_catch2_tag} (FetchContent)")
    else()
        message(
            WARNING
                "neon tests: Catch2 недоступен — используется встроенный "
                "mini-раннер (support/mini_test.hpp). Это ограничивает вывод "
                "диагностики, но не покрытие тестов.")
    endif()
endif()

# --- контрактные smoke-тесты ----------------------------------------------
# Файл лежит в tests/integration/: это зона tester в этой сессии; контрактные
# smoke-тесты по смыслу интеграционные (несколько модулей и контрактов сразу).
set(_neon_contract_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/test_contracts.cpp")

add_executable(neon_tests ${_neon_contract_sources})

target_include_directories(neon_tests PRIVATE "${PROJECT_SOURCE_DIR}/include")

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(neon_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(neon_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(neon_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/test_main.cpp")
    target_include_directories(neon_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/integration")
    target_compile_definitions(neon_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

# Модульные библиотеки подключаются опционально: тестовый каркас должен
# конфигурироваться и до появления конкретного модуля (параллельные зоны).
set(_neon_test_module_libs "")
foreach(_neon_lib IN ITEMS core data industry)
    if(TARGET ${_neon_lib})
        list(APPEND _neon_test_module_libs ${_neon_lib})
    endif()
endforeach()
if(_neon_test_module_libs)
    target_link_libraries(neon_tests PRIVATE ${_neon_test_module_libs})
endif()

neon_set_warnings(neon_tests)

set_target_properties(
    neon_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

# --- golden-скелет ---------------------------------------------------------
add_executable(neon_golden_smoke golden/test_golden_smoke.cpp)

target_include_directories(neon_golden_smoke PRIVATE "${PROJECT_SOURCE_DIR}/include")

if(TARGET core)
    target_link_libraries(neon_golden_smoke PRIVATE core)
endif()

neon_set_warnings(neon_golden_smoke)

set_target_properties(
    neon_golden_smoke
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

# --- цель `tests` ----------------------------------------------------------
# Один вход для CI и задач: собирает всё тестовое, что есть в дереве.
add_custom_target(tests DEPENDS neon_tests neon_golden_smoke)
set_target_properties(tests PROPERTIES FOLDER "tests")

# --- CTest -----------------------------------------------------------------
add_test(NAME contracts COMMAND neon_tests)
add_test(NAME golden_smoke
         COMMAND neon_golden_smoke --workers=1 --fixed-rng --seed=1234 --ticks=240)

set_tests_properties(contracts PROPERTIES TIMEOUT 120 LABELS "unit;contracts")
set_tests_properties(golden_smoke PROPERTIES TIMEOUT 120 LABELS "golden")

# --- модульные тестовые зоны ----------------------------------------------
# tests/<module>/CMakeLists.txt и tests/<module>/<sub>/CMakeLists.txt
# принадлежат владельцам зон; каркас только подключает их.
file(
    GLOB _neon_test_sub_cmakes
    CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*/CMakeLists.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/*/*/CMakeLists.txt")
list(SORT _neon_test_sub_cmakes)
foreach(_neon_test_cmake IN LISTS _neon_test_sub_cmakes)
    get_filename_component(_neon_test_dir "${_neon_test_cmake}" DIRECTORY)
    message(STATUS "neon tests: ${_neon_test_dir}")
    add_subdirectory("${_neon_test_dir}")
endforeach()
