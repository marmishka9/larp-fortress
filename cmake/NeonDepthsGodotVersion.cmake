# Сверка версии Godot на configure: cmake/godot.lock ↔ .gdextension ↔
# project.godot.
#
# Зачем: несовпадение версии API не ломает сборку, но ломает загрузку
# GDExtension в рантайме («Cannot get class ...», отказ по
# compatibility_minimum). Лучше упасть на configure с внятным текстом, чем
# ловить это на `godot --headless`.
#
# Проверки:
#   1. godot.lock содержит GODOT_VERSION (x.y.z) и GODOT_API (x.y).
#   2. GODOT_VERSION начинается с «<GODOT_API>.».
#   3. godot/neon_depths.gdextension: compatibility_minimum == GODOT_API.
#   4. godot/project.godot: config/features содержит строку GODOT_API.
#
# Заголовки/версии принадлежат общим файлам (integrator, AGENTS.md §2):
# расхождение — ошибка конфигурации, а не повод менять один файл.

function(neon_check_godot_version project_dir gdextension_res_path)
    set(_lock "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/godot.lock")
    if(NOT EXISTS "${_lock}")
        message(FATAL_ERROR
            "neon_check_godot_version: нет ${_lock}.\n"
            "Создайте его с GODOT_VERSION и GODOT_API (см. комментарии в файле).")
    endif()

    file(STRINGS "${_lock}" _lock_lines)
    set(_version "")
    set(_api "")
    foreach(_line IN LISTS _lock_lines)
        if(_line MATCHES "^GODOT_VERSION=([0-9]+\\.[0-9]+\\.[0-9]+)$")
            set(_version "${CMAKE_MATCH_1}")
        elseif(_line MATCHES "^GODOT_API=([0-9]+\\.[0-9]+)$")
            set(_api "${CMAKE_MATCH_1}")
        endif()
    endforeach()

    if(NOT _version OR NOT _api)
        message(FATAL_ERROR
            "neon_check_godot_version: ${_lock} должен содержать\n"
            "  GODOT_VERSION=<major.minor.patch>\n  GODOT_API=<major.minor>\n"
            "Найдено: GODOT_VERSION='${_version}', GODOT_API='${_api}'.")
    endif()

    string(FIND "${_version}" "${_api}." _api_prefix)
    if(NOT _api_prefix EQUAL 0)
        message(FATAL_ERROR
            "neon_check_godot_version: в ${_lock} GODOT_VERSION=${_version} "
            "не соответствует GODOT_API=${_api}.\n"
            "GODOT_API — это major.minor из GODOT_VERSION; исправьте lock-файл.")
    endif()

    # godot-cpp собирается под API из кеша; он обязан совпадать с lock.
    if(DEFINED GODOTCPP_API_VERSION AND NOT GODOTCPP_API_VERSION STREQUAL _api)
        message(FATAL_ERROR
            "neon_check_godot_version: GODOTCPP_API_VERSION=${GODOTCPP_API_VERSION} "
            "не совпадает с GODOT_API=${_api} из ${_lock}.\n"
            "Обновите lock-файл, .gdextension и project.godot вместе, а не только "
            "-DGODOTCPP_API_VERSION.")
    endif()

    # --- .gdextension: compatibility_minimum ---------------------------------
    string(REPLACE "res://" "" _gdext_rel "${gdextension_res_path}")
    set(_gdext "${project_dir}/${_gdext_rel}")
    if(NOT EXISTS "${_gdext}")
        message(FATAL_ERROR
            "neon_check_godot_version: нет ${_gdext} (путь из "
            "NEON_GODOT_BIN_DIR/registration).")
    endif()

    file(STRINGS "${_gdext}" _gdext_lines)
    set(_compat "")
    foreach(_line IN LISTS _gdext_lines)
        if(_line MATCHES "^[ \t]*compatibility_minimum[ \t]*=[ \t]*\"([^\"]+)\"")
            set(_compat "${CMAKE_MATCH_1}")
        endif()
    endforeach()

    if(NOT _compat)
        message(FATAL_ERROR
            "neon_check_godot_version: в ${_gdext} нет compatibility_minimum.\n"
            "Добавьте compatibility_minimum = \"${_api}\" в секцию [configuration].")
    endif()
    if(NOT _compat STREQUAL _api)
        message(FATAL_ERROR
            "neon_check_godot_version: версия Godot рассинхронизирована.\n"
            "  cmake/godot.lock: GODOT_API=${_api}\n"
            "  ${_gdext_rel}: compatibility_minimum=\"${_compat}\"\n"
            "Приведите их к одной версии (и проверьте project.godot config/features).")
    endif()

    # --- project.godot: config/features --------------------------------------
    set(_project "${project_dir}/project.godot")
    if(NOT EXISTS "${_project}")
        message(FATAL_ERROR "neon_check_godot_version: нет ${_project}.")
    endif()

    file(READ "${_project}" _project_text)
    if(NOT _project_text MATCHES "config/features=PackedStringArray\\(([^)]*)\\)")
        message(FATAL_ERROR
            "neon_check_godot_version: в ${_project} нет "
            "config/features=PackedStringArray(...).")
    endif()
    set(_features "${CMAKE_MATCH_1}")
    if(NOT _features MATCHES "\"${_api}\"")
        message(FATAL_ERROR
            "neon_check_godot_version: версия Godot рассинхронизирована.\n"
            "  cmake/godot.lock: GODOT_API=${_api}\n"
            "  godot/project.godot: config/features=(${_features})\n"
            "Добавьте \"${_api}\" первым элементом features (как в Godot 4.x).")
    endif()

    message(STATUS
        "neon: godot version = ${_version} (API ${_api}; lock, .gdextension, project.godot согласованы)")
endfunction()
