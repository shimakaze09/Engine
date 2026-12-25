# Builds the benchmark programs. tools/ci/run_perf_gate.py names each and the
# figures it holds it to; one it does not name fails tools/test_tool_gates.py.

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

# The whole pipeline's CPU frame, and a scene's save and load, each at two
# sizes.
engine_add_test_executable(engine_bench_frame
    LABELS benchmark
    SOURCES
    frame_test.cpp
    PRIVATE_DEPS
    engine_runtime
)
# It runs beside other tests in the headless suite, where a slow machine may
# take minutes over it.
set_tests_properties(engine_bench_frame PROPERTIES
    TIMEOUT 600
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# All that the benchmark lane runs, with what the programs load: without the
# cooked shaders engine_bench_frame has nothing to time.
get_property(engine_benchmark_programs DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
add_custom_target(engine_benchmarks)
add_dependencies(engine_benchmarks ${engine_benchmark_programs}
    copy_engine_assets copy_sample_project)
if(TARGET bgfx_shader_cook)
    add_dependencies(engine_benchmarks bgfx_shader_cook)
endif()
