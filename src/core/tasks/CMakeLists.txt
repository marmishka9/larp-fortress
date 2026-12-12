add_library(core_tasks STATIC task_pool.cpp task_graph.cpp)

find_package(Threads REQUIRED)

target_include_directories(
    core_tasks
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

# std::thread lives in libpthread on older glibc; Threads::Threads is the
# portable way to link it.
target_link_libraries(core_tasks PUBLIC neon_deps Threads::Threads)

neon_set_warnings(core_tasks)

set_target_properties(core_tasks PROPERTIES FOLDER "modules/core")
