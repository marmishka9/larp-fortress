add_library(core_rng STATIC rng.cpp)

target_include_directories(
    core_rng
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(core_rng PUBLIC neon_deps)

neon_set_warnings(core_rng)

set_target_properties(core_rng PROPERTIES FOLDER "modules/core")
