# «Глубина» — корневая сборка GDExtension.
#
# Правила:
#   * C++20, CMake 3.28+, Ninja (см. CMakePresets.json).
#   * ccache подхватывается автоматически, если установлен.
#   * Модульные цели подключаются из src/<module>/CMakeLists.txt,
#     tests/CMakeLists.txt и tools/<tool>/CMakeLists.txt; отсутствие
#     каталога не считается ошибкой (зоны развиваются параллельно).
#   * Заморозка внешних зависимостей — cmake/NeonDepthsDependencies.cmake.
#
# Зона файла: integrator (AGENTS.md §2).

cmake_minimum_required(VERSION 3.28)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

# --- ccache ---------------------------------------------------------------
# Launcher выставляется ДО project(), иначе не подхватится ни одной целью.
# Отсутствие ccache — не ошибка: собираем без кеша.
find_program(NEON_CCACHE_PROGRAM ccache)
if(NEON_CCACHE_PROGRAM)
    set(CMAKE_CXX_COMPILER_LAUNCHER
        "${NEON_CCACHE_PROGRAM}"
        CACHE STRING "C++ compiler launcher (ccache)")
    message(STATUS "neon: ccache = ${NEON_CCACHE_PROGRAM}")
else()
    message(STATUS "neon: ccache не найден — сборка без кеша")
endif()

project(neon_depths VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

enable_testing()

# --- опции ----------------------------------------------------------------
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE
        Debug
        CACHE STRING "Тип сборки" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

option(NEON_WERROR "Трактовать предупреждения нового кода как ошибки" ON)

# Куда кладётся библиотека GDExtension. Должно совпадать с res://bin в
# godot/neon_depths.gdextension. ASan-пресет переопределяет каталог, чтобы
# инструментированная библиотека не затирала рабочую (её нельзя грузить в
# неинструментированный Godot).
set(NEON_GODOT_BIN_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/godot/bin"
    CACHE PATH "Каталог выходной библиотеки GDExtension (res://bin)")

# --- godot-cpp ------------------------------------------------------------
# Цель godot-cpp: Debug → template_debug, остальное → template_release.
# Для мульти-конфигурационных генераторов (Xcode/VS) режим задаётся первым
# типом в CMAKE_CONFIGURATION_TYPES; проект собирается Ninja (см. пресеты).
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_neon_godot_target "template_debug")
    set(_neon_godot_suffix ".template_debug")
else()
    set(_neon_godot_target "template_release")
    set(_neon_godot_suffix ".template_release")
endif()
set(GODOTCPP_TARGET
    "${_neon_godot_target}"
    CACHE STRING "Цель godot-cpp (template_debug|template_release|editor)"
    FORCE)

# Зафиксировано под Godot 4.7.x. Ready-made extension_api-4-7.json лежит в
# запиненном коммите godot-cpp (см. cmake/NeonDepthsDependencies.cmake).
# Для другой ветки Godot: -DGODOTCPP_API_VERSION=4.8 (4.3..4.8 доступны).
set(GODOTCPP_API_VERSION "4.7" CACHE STRING "Версия Godot API для godot-cpp")
set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "Не транслировать предупреждения godot-cpp")
set(GODOTCPP_ENABLE_TESTING OFF CACHE BOOL "Интеграционные тесты godot-cpp" FORCE)

include(NeonDepthsWarnings)
include(NeonDepthsDependencies)
include(NeonDepthsContracts)
include(NeonDepthsGodotProject)

# --- контракты ------------------------------------------------------------
neon_add_contracts_target()

# --- hello-world GDExtension ---------------------------------------------
add_library(neon_depths SHARED src/main.cpp)
target_link_libraries(neon_depths PRIVATE godot::cpp)
target_include_directories(neon_depths PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
neon_set_warnings(neon_depths)

# Стабильное имя файла (без arch в имени), чтобы путь в .gdextension не
# зависел от архитектуры: libneon_depths.template_{debug,release}.{dylib,so}
# или neon_depths.template_{debug,release}.dll на Windows.
if(WIN32)
    set(_neon_lib_prefix "")
    set(_neon_lib_suffix ".dll")
elseif(APPLE)
    set(_neon_lib_prefix "lib")
    set(_neon_lib_suffix ".dylib")
else()
    set(_neon_lib_prefix "lib")
    set(_neon_lib_suffix ".so")
endif()

set_target_properties(
    neon_depths
    PROPERTIES
        PREFIX "${_neon_lib_prefix}"
        SUFFIX "${_neon_godot_suffix}${_neon_lib_suffix}"
        OUTPUT_NAME "neon_depths"
        LIBRARY_OUTPUT_DIRECTORY "${NEON_GODOT_BIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY "${NEON_GODOT_BIN_DIR}"
        CXX_VISIBILITY_PRESET default
        POSITION_INDEPENDENT_CODE ON
        FOLDER "gdextension")

# Регистрируем расширение в godot/.godot/extension_list.cfg, иначе запуск
# проекта без редактора не увидит .gdextension (см.
# cmake/NeonDepthsGodotProject.cmake).
neon_register_godot_extension(neon_depths "${CMAKE_CURRENT_SOURCE_DIR}/godot"
                              "res://neon_depths.gdextension")

# --- модули, тесты, инструменты по зонам ---------------------------------
# Каждый модуль владеет своим CMakeLists.txt внутри src/<module>/; корневой
# только подключает. CONFIGURE_DEPENDS перегенерирует проект при появлении
# новых модулей/инструментов.
file(GLOB _neon_module_cmake CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*/CMakeLists.txt")
list(SORT _neon_module_cmake)
foreach(_neon_cmake IN LISTS _neon_module_cmake)
    get_filename_component(_neon_dir "${_neon_cmake}" DIRECTORY)
    message(STATUS "neon: module ${_neon_dir}")
    add_subdirectory("${_neon_dir}")
endforeach()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    message(STATUS "neon: tests")
    add_subdirectory(tests)
endif()

file(GLOB _neon_tool_cmake CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/*/CMakeLists.txt")
list(SORT _neon_tool_cmake)
foreach(_neon_cmake IN LISTS _neon_tool_cmake)
    get_filename_component(_neon_dir "${_neon_cmake}" DIRECTORY)
    message(STATUS "neon: tool ${_neon_dir}")
    add_subdirectory("${_neon_dir}")
endforeach()

# --- сводка ---------------------------------------------------------------
message(STATUS "neon: build type   = ${CMAKE_BUILD_TYPE}")
message(STATUS "neon: godot-cpp    = API ${GODOTCPP_API_VERSION}, ${GODOTCPP_TARGET}")
message(STATUS "neon: extension    = ${NEON_GODOT_BIN_DIR}/${_neon_lib_prefix}neon_depths${_neon_godot_suffix}${_neon_lib_suffix}")
