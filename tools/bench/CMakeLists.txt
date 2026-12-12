# tools/bench — headless-бенчмарк «Глубины» (задача T0.10).
#
# Зона: tools/bench/** (perf, AGENTS.md §2). Корневой CMakeLists подключает
# tools/*/CMakeLists.txt автоматически, поэтому общие файлы не трогаются.
#
# Цель `bench` — консольный бинарник без GDExtension и без godot-cpp: бенчу
# достаточно std. Бинарник кладётся в ${CMAKE_BINARY_DIR}/bin/bench (пресеты
# дают build/debug/bin/bench и build/release/bin/bench).
#
# Результаты по умолчанию пишутся в <repo>/bench/results/<timestamp>/
# (docs/PERFORMANCE.md §9); каталог в .gitignore. Переопределяется --out-dir.

find_package(Threads REQUIRED)

add_executable(bench main.cpp)

target_compile_features(bench PRIVATE cxx_std_20)
target_link_libraries(bench PRIVATE Threads::Threads)
if(WIN32)
    # GetProcessMemoryInfo живёт в psapi.
    target_link_libraries(bench PRIVATE psapi)
endif()

set_target_properties(
    bench
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tools")

# Значение по умолчанию для --out-dir: путь к bench/results в дереве исходников.
# Путь абсолютный, чтобы бинарник работал из любого cwd; --out-dir перекрывает.
target_compile_definitions(
    bench PRIVATE NEON_BENCH_DEFAULT_RESULTS_DIR="${CMAKE_SOURCE_DIR}/bench/results")

neon_set_warnings(bench)
