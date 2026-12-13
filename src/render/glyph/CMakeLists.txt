# Цель субмодуля «render_glyph» (M3-RENDER-01): ASCII-рендер без Godot.
#
# Зона файла: src/render/glyph/** (AGENTS.md §2). Собирать:
#   cmake --build build/tasks/M3-RENDER-01 --target render_glyph
# Родительский src/render/CMakeLists.txt подключает подкаталог через
# neon_add_module_subdirs() и линкует цель в `render` — общий файл не трогается.
# Видимые заголовки: include/contracts/**; читаем World через контракт, а
# tile-grid включать из чужой зоны нельзя.

add_library(render_glyph STATIC glyph_renderer.cpp glyph_palette.cpp)

target_include_directories(
    render_glyph
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(render_glyph PUBLIC world core)

neon_set_warnings(render_glyph)

set_target_properties(render_glyph PROPERTIES FOLDER "modules/render")
