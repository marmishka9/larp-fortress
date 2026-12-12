# Подключение субмодулей модуля.
#
# Каждый модуль может иметь подкаталоги src/<module>/<sub>/CMakeLists.txt.
# Они подключаются автоматически, а их цели линкуются в модульную библиотеку,
# чтобы кодеры могли работать параллельно и не править общий
# src/<module>/CMakeLists.txt.
#
# Правило: цель субмодуля не должна линковать родительский модуль (цикл).
# Имя цели рекомендуется <module>_<sub>, например core_ecs.

function(neon_add_module_subdirs module_target)
  file(
    GLOB _neon_subdir_cmakes
    CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*/CMakeLists.txt")

  foreach(_cmake IN LISTS _neon_subdir_cmakes)
    get_filename_component(_dir "${_cmake}" DIRECTORY)
    add_subdirectory("${_dir}")

    get_property(_targets DIRECTORY "${_dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_target IN LISTS _targets)
      if(NOT _target STREQUAL module_target)
        target_link_libraries(${module_target} PUBLIC ${_target})
      endif()
    endforeach()
  endforeach()
endfunction()
