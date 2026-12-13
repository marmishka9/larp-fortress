# Цель модуля «save» (T0.9 / M3-SAVE-02): собирается отдельно от остальных зон.
#
# Зона файла: src/save/** (AGENTS.md §2). Корневой CMakeLists.txt
# подключает этот файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Собирать: cmake --build build/tasks/M3-SAVE-02 --target save
# Видимые заголовки: include/contracts/** и собственный save.hpp модуля.
# Межмодульные включения из src/<module>/** запрещены (AGENTS.md §2).
#
# save.cpp — SaveWriter (IO-поток, атомарная замена файла), coordinator.cpp —
# SaveCoordinator (реестр ModuleSerializer, snapshot/restore).
# Каталог модуля добавлен в PUBLIC include, чтобы тесты зоны подключали
# "save.hpp" через цель, а не через путь (как save_world делает для себя).

add_library(save STATIC save.cpp coordinator.cpp)

find_package(Threads REQUIRED)

target_include_directories(
    save
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

# core: Archive (framing + module payloads); Threads: std::thread IO-потока.
target_link_libraries(save PUBLIC neon_deps core Threads::Threads)

neon_set_warnings(save)

set_target_properties(save PROPERTIES FOLDER "modules")

include("${PROJECT_SOURCE_DIR}/cmake/NeonDepthsModule.cmake")
neon_add_module_subdirs(save)
