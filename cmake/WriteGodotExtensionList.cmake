# Генерирует res://.godot/extension_list.cfg со списком GDExtension проекта.
# Вызывается из cmake/NeonDepthsGodotProject.cmake через cmake -P.
#
# Запись атомарная: содержимое пишется во временный файл рядом с целевым и
# затем переименовывается (file(RENAME)). Godot может читать .godot/ в этот
# момент (например, параллельный `godot --headless`), и полупустой файл ломал
# бы загрузку расширения. Если содержимое не изменилось — файл не трогаем,
# чтобы не дёргать инкрементальные проверки/кеш Godot.

if(NOT DEFINED NEON_EXTENSION_LIST OR NOT DEFINED NEON_EXTENSION_FILE)
    message(FATAL_ERROR "WriteGodotExtensionList: нужны NEON_EXTENSION_LIST и NEON_EXTENSION_FILE")
endif()

set(_content "${NEON_EXTENSION_FILE}\n")
set(_changed FALSE)

if(EXISTS "${NEON_EXTENSION_LIST}")
    file(READ "${NEON_EXTENSION_LIST}" _existing)
    if(NOT _existing STREQUAL _content)
        set(_changed TRUE)
    endif()
else()
    set(_changed TRUE)
endif()

if(_changed)
    set(_tmp "${NEON_EXTENSION_LIST}.tmp")
    file(WRITE "${_tmp}" "${_content}")
    file(RENAME "${_tmp}" "${NEON_EXTENSION_LIST}")
    message(STATUS "WriteGodotExtensionList: обновлён ${NEON_EXTENSION_LIST}")
else()
    message(STATUS "WriteGodotExtensionList: без изменений ${NEON_EXTENSION_LIST}")
endif()
