# Внешние зависимости «Глубины» (FetchContent).
#
# Политика версий — ADR-0009: зависимости фиксируются по SHA/tag, без
# плавающих веток. Минимум для T0.6: godot-cpp + EnTT.
#
# godot-cpp:
#   Проверено `git ls-remote` на 2026-12-12: отдельных веток/тегов 4.6/4.7/4.8
#   нет, master синхронизирован с Godot 4.8-stable и содержит готовые
#   gdextension/extension_api-4-{3..8}.json. Берём запиненный коммит master и
#   собираем против API 4.7 (см. GODOTCPP_API_VERSION в корневом CMakeLists).
#   Проверка веток: `git ls-remote --heads --tags https://github.com/godotengine/godot-cpp`.
#
# EnTT:
#   v3.16.0 (требование ARCHITECTURE.md — 3.14+), header-only, цель EnTT::EnTT.

include(FetchContent)

set(FETCHCONTENT_QUIET OFF)

# --- godot-cpp ------------------------------------------------------------
# Подключается только при NEON_BUILD_GODOT=ON. Кодеру для сборки модулей
# (build/tasks/<id>, scripts/configure-task.sh) godot-cpp не нужен — там
# задача конфигурируется с -DNEON_BUILD_GODOT=OFF.
if(NEON_BUILD_GODOT)
    # master @ 2026-12-10, sync с Godot 4.8-stable; API 4.7 в комплекте.
    set(NEON_GODOT_CPP_COMMIT "7d69bf214ce5f4bd2a75ce9047f606bdd536e679")
    set(NEON_GODOT_CPP_URL
        "https://github.com/godotengine/godot-cpp/archive/${NEON_GODOT_CPP_COMMIT}.tar.gz"
    )
    set(NEON_GODOT_CPP_SHA256 "a342b531be78c49af85cbec33103c908821fb12bfff940e80bb4ea1cd57579a0")

    FetchContent_Declare(godot-cpp
        URL "${NEON_GODOT_CPP_URL}"
        URL_HASH "SHA256=${NEON_GODOT_CPP_SHA256}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
endif()

# --- EnTT -----------------------------------------------------------------
set(NEON_ENTT_VERSION "3.16.0")
set(NEON_ENTT_URL
    "https://github.com/skypjack/entt/archive/refs/tags/v${NEON_ENTT_VERSION}.tar.gz"
)
set(NEON_ENTT_SHA256 "7d7b4037b737992342049ffab14f22fa10243e01664f8c3a0657aa247ac52f71")

FetchContent_Declare(entt
    URL "${NEON_ENTT_URL}"
    URL_HASH "SHA256=${NEON_ENTT_SHA256}"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

# --- simdjson -------------------------------------------------------------
# ADR-0014: быстрый JSON для загрузки дефов (M2). v5.4.1, без инструментов.
set(NEON_SIMDJSON_VERSION "5.4.1")
set(NEON_SIMDJSON_URL
    "https://github.com/simdjson/simdjson/archive/refs/tags/v${NEON_SIMDJSON_VERSION}.tar.gz"
)
set(NEON_SIMDJSON_SHA256 "69441a278d01f834d3af21b6298ed7943afebfd04053b3830d584b2c4149f646")
set(SIMDJSON_DEVELOPER_MODE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(simdjson
    URL "${NEON_SIMDJSON_URL}"
    URL_HASH "SHA256=${NEON_SIMDJSON_SHA256}"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

# --- cpp-httplib (optional ML client, ADR-0015) ---------------------------
set(NEON_HTTPLIB_VERSION "0.70.0")
set(NEON_HTTPLIB_URL
    "https://github.com/yhirose/cpp-httplib/archive/refs/tags/v${NEON_HTTPLIB_VERSION}.tar.gz"
)
set(NEON_HTTPLIB_SHA256 "8692d235059c79e96967688f172e9db0ae3a3aebceeeadbe8606f28418775a48")
FetchContent_Declare(httplib
    URL "${NEON_HTTPLIB_URL}"
    URL_HASH "SHA256=${NEON_HTTPLIB_SHA256}"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

if(NEON_BUILD_GODOT)
    FetchContent_MakeAvailable(godot-cpp entt simdjson httplib)
else()
    FetchContent_MakeAvailable(entt simdjson httplib)
endif()

# Общий интерфейс зависимостей, который получают модульные цели.
# godot-cpp здесь сознательно не линкуется: контракты godot-agnostic.
add_library(neon_deps INTERFACE)
target_link_libraries(neon_deps INTERFACE EnTT::EnTT simdjson::simdjson)
target_compile_features(neon_deps INTERFACE cxx_std_20)

if(NEON_BUILD_GODOT)
    message(STATUS "neon: godot-cpp    @ ${NEON_GODOT_CPP_COMMIT}")
else()
    message(STATUS "neon: godot-cpp    отключён (NEON_BUILD_GODOT=OFF)")
endif()
message(STATUS "neon: EnTT         v${NEON_ENTT_VERSION}")

# --- Lua 5.4 (modding, ADR-0005) -------------------------------------------
set(NEON_LUA_VERSION "5.4.7")
set(NEON_LUA_URL "https://www.lua.org/ftp/lua-${NEON_LUA_VERSION}.tar.gz")
set(NEON_LUA_SHA256 "9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30")
set(NEON_LUA_ARCHIVE "${CMAKE_BINARY_DIR}/_deps/lua-${NEON_LUA_VERSION}.tar.gz")
set(NEON_LUA_EXTRACT "${CMAKE_BINARY_DIR}/_deps/lua-extract")
set(NEON_LUA_SRC "${NEON_LUA_EXTRACT}/lua-${NEON_LUA_VERSION}")
if(NOT EXISTS "${NEON_LUA_SRC}/src/lua.h")
    if(NOT EXISTS "${NEON_LUA_ARCHIVE}")
        file(DOWNLOAD "${NEON_LUA_URL}" "${NEON_LUA_ARCHIVE}"
             EXPECTED_HASH "SHA256=${NEON_LUA_SHA256}" TLS_VERIFY ON)
    endif()
    file(ARCHIVE_EXTRACT INPUT "${NEON_LUA_ARCHIVE}" DESTINATION "${NEON_LUA_EXTRACT}")
endif()
file(GLOB NEON_LUA_SOURCES "${NEON_LUA_SRC}/src/*.c")
list(FILTER NEON_LUA_SOURCES EXCLUDE REGEX "/lua\.c$|/luac\.c$|/onelua\.c$")
add_library(neon_lua STATIC ${NEON_LUA_SOURCES})
target_include_directories(neon_lua PUBLIC "${NEON_LUA_SRC}/src")
if(APPLE)
    target_compile_definitions(neon_lua PRIVATE LUA_USE_MACOSX)
elseif(UNIX)
    target_compile_definitions(neon_lua PRIVATE LUA_USE_POSIX)
endif()
set_target_properties(neon_lua PROPERTIES FOLDER "deps")

message(STATUS "neon: Lua           v${NEON_LUA_VERSION}")
message(STATUS "neon: simdjson     v${NEON_SIMDJSON_VERSION}")
message(STATUS "neon: cpp-httplib  v${NEON_HTTPLIB_VERSION}")
