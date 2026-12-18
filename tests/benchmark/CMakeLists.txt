# Verifies tests behavior for the Engine test suite.

engine_add_test_executable(engine_bench_ecs_perf
    LABELS benchmark
    SOURCES
    ecs_perf_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_bench_physics_perf
    LABELS benchmark
    SOURCES
    physics_perf_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_bench_instancing_batch
    LABELS benchmark
    SOURCES
    instancing_batch_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_bench_cvar_lookup
    LABELS benchmark
    SOURCES
    cvar_lookup_test.cpp
    PRIVATE_DEPS
    engine_core
)

# The CPU's frame with a still scatter drawn as a GPU instance set, at
# 10,000 and at 1,000,000 instances.
engine_add_test_executable(engine_bench_scatter_frame
    LABELS benchmark
    SOURCES
    scatter_frame_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)
