# Цель `contracts`: один TU, включающий все include/contracts/*.hpp.
#
# Зачем: контракты — единственная точка, где все модули видят общие типы.
# Компиляция всех заголовков в одном TU ловит конфликты имён, порядок
# включений, забытые include и нарушения ODR ещё до появления реализаций.
#
# Заголовки принадлежат architect (include/contracts/**), здесь только
# генерируется TU. Пока заголовков нет (Этап 0 идёт параллельно) — цель
# компилируется пустой и не ломает сборку.
#
# CONFIGURE_DEPENDS в file(GLOB) заставляет CMake перегенерировать TU при
# добавлении/удалении заголовка.

function(neon_add_contracts_target)
    set(_contracts_dir "${PROJECT_SOURCE_DIR}/include/contracts")

    file(GLOB _contract_headers CONFIGURE_DEPENDS "${_contracts_dir}/*.hpp")
    list(SORT _contract_headers)

    set(_tu "${CMAKE_BINARY_DIR}/generated/contracts_tu.cpp")
    string(CONCAT _content
        "// Сгенерировано CMake (cmake/NeonDepthsContracts.cmake). Не редактировать.\n"
        "// Один TU со всеми include/contracts/*.hpp.\n\n")

    if(_contract_headers)
        foreach(_header IN LISTS _contract_headers)
            file(RELATIVE_PATH _rel "${PROJECT_SOURCE_DIR}/include" "${_header}")
            string(APPEND _content "#include <${_rel}>\n")
        endforeach()
    else()
        string(APPEND _content "// Заголовков в include/contracts/ ещё нет.\n")
    endif()

    file(CONFIGURE OUTPUT "${_tu}" CONTENT "${_content}")

    add_library(contracts STATIC "${_tu}")
    target_include_directories(contracts PUBLIC "${PROJECT_SOURCE_DIR}/include")

    # EnTT нужен core.hpp (entt::entity); godot-cpp контрактам не нужен —
    # ui_bridge.hpp сознательно godot-agnostic (см. docs/CONTRACTS.md §11).
    target_link_libraries(contracts PRIVATE neon_deps)
    neon_set_warnings(contracts)

    set_target_properties(contracts PROPERTIES FOLDER "contracts")

    list(LENGTH _contract_headers _count)
    message(STATUS "neon: contracts    ${_count} заголовк(ов) → ${_tu}")
endfunction()
