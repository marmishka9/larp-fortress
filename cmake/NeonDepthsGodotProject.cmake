# Подготовка Godot-проекта к запуску без редактора.
#
# ВАЖНО: при запуске проекта (`godot --path <project>`) Godot НЕ сканирует
# *.gdextension. Он грузит ровно то, что перечислено в
# res://.godot/extension_list.cfg. Этот файл обычно создаёт редактор при
# импорте проекта, но проверка T0.6 запускает игру сразу:
#
#     godot --headless --path godot --quit
#
# Поэтому на чистом клоне расширение не регистрировалось («Cannot get class
# 'NeonDepths'»). Чтобы проверка была воспроизводимой без ручного импорта и
# без запуска редактора, генерируем extension_list.cfg после сборки
# библиотеки. Каталог .godot/ — кеш Godot и в git не попадает.

function(neon_register_godot_extension target project_dir gdextension_res_path)
    if(NOT TARGET ${target})
        message(FATAL_ERROR "neon_register_godot_extension: нет цели '${target}'")
    endif()

    set(_godot_dir "${project_dir}/.godot")
    set(_list "${_godot_dir}/extension_list.cfg")

    add_custom_target(${target}_godot_registry ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_godot_dir}"
        COMMAND ${CMAKE_COMMAND}
            "-DNEON_EXTENSION_LIST=${_list}"
            "-DNEON_EXTENSION_FILE=${gdextension_res_path}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/WriteGodotExtensionList.cmake"
        COMMENT "Godot: регистрирую ${gdextension_res_path} в extension_list.cfg"
        VERBATIM)

    # Список должен появиться после того, как библиотека собрана.
    add_dependencies(${target}_godot_registry ${target})
endfunction()
