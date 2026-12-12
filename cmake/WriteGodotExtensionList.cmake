# Генерирует res://.godot/extension_list.cfg со списком GDExtension проекта.
# Вызывается из cmake/NeonDepthsGodotProject.cmake через cmake -P.

if(NOT DEFINED NEON_EXTENSION_LIST OR NOT DEFINED NEON_EXTENSION_FILE)
    message(FATAL_ERROR "WriteGodotExtensionList: нужны NEON_EXTENSION_LIST и NEON_EXTENSION_FILE")
endif()

file(WRITE "${NEON_EXTENSION_LIST}" "${NEON_EXTENSION_FILE}\n")
