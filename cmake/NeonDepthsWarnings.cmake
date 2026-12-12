# Единые флаги предупреждений для целей «Глубины».
#
# AGENTS.md §7: -Wall -Wextra -Werror для нового кода. Функция не трогает
# сторонние цели (godot-cpp и EnTT имеют свои настройки).

function(neon_set_warnings target)
    if(NOT TARGET ${target})
        message(FATAL_ERROR "neon_set_warnings: нет цели '${target}'")
    endif()

    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(NEON_WERROR)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
        if(NEON_WERROR)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()
