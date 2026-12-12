add_library(core_events STATIC event_bus.cpp)

target_include_directories(
    core_events
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(core_events PUBLIC neon_deps)

neon_set_warnings(core_events)

set_target_properties(core_events PROPERTIES FOLDER "modules/core")
