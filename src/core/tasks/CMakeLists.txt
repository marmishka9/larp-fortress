add_library(core_tasks STATIC task_pool.cpp)

target_include_directories(
    core_tasks
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(core_tasks PUBLIC neon_deps)

neon_set_warnings(core_tasks)

set_target_properties(core_tasks PROPERTIES FOLDER "modules/core")
