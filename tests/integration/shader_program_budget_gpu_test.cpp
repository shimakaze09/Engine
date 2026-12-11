// GPU check for #848: a booted renderer's own programs fit the budget the
// program tables are sized by (renderer/src/program_capacity.h), and every
// program the published shading-program limit admits loads on the real
// device on top of them. After two settled frames, so every engine pass
// has loaded its programs, the shader system must hold no more than
// kMaxEnginePrograms. Then the engine's own present program pair is loaded
// again and again until the shader system is full: each load must link on
// the device, the count must reach kMaxEnginePrograms plus three programs
// for each of kMaxShadingPrograms, and one more load must be refused.
#include "../gpu_scene_fixture.h"
#include "command_buffer_init_internal.h"
#include "engine/renderer/shader_system.h"
#include "program_capacity.h"

#include <cstddef>
#include <cstdio>
#include <vector>

namespace {

namespace rr = engine::renderer;

int run(engine::EnginePipeline &pipeline, engine::runtime::World &) noexcept {
  if (!engine::tests::settle_frames(pipeline, 2)) {
    return 10;
  }
  const std::size_t engineOwn = rr::loaded_shader_program_count();
  std::printf("engine programs: %zu of a budget of %zu; capacity %zu\n",
              engineOwn, rr::kMaxEnginePrograms, rr::shader_program_capacity());
  if ((engineOwn == 0U) || (engineOwn > rr::kMaxEnginePrograms)) {
    std::fprintf(stderr, "FAIL: the engine's %zu programs exceed its budget\n",
                 engineOwn);
    return 11;
  }

  std::vector<rr::ShaderProgramHandle> added;
  added.reserve(rr::shader_program_capacity());
  while (rr::loaded_shader_program_count() < rr::shader_program_capacity()) {
    const rr::ShaderProgramHandle program =
        rr::load_configured_shader_program("fullscreen.vert",
                                           "present_blit.frag");
    if ((program == rr::kInvalidShaderProgram) ||
        (rr::shader_device_program(program) == rr::kInvalidDeviceProgram)) {
      std::fprintf(stderr, "FAIL: program %zu did not load on the device\n",
                   rr::loaded_shader_program_count() + 1U);
      return 12;
    }
    added.push_back(program);
  }
  const std::size_t needed =
      rr::kMaxEnginePrograms +
      (rr::kMaxShadingPrograms * rr::kProgramsPerShadingProgram);
  int result = 0;
  if (rr::loaded_shader_program_count() < needed) {
    std::fprintf(stderr, "FAIL: %zu programs loaded, the limit needs %zu\n",
                 rr::loaded_shader_program_count(), needed);
    result = 13;
  }
  if (rr::load_configured_shader_program("fullscreen.vert",
                                         "present_blit.frag") !=
      rr::kInvalidShaderProgram) {
    std::fprintf(stderr, "FAIL: a program past the capacity loaded\n");
    result = 14;
  }
  for (const rr::ShaderProgramHandle program : added) {
    rr::destroy_shader_program(program);
  }
  if (rr::loaded_shader_program_count() != engineOwn) {
    std::fprintf(stderr, "FAIL: destroying the added programs left %zu\n",
                 rr::loaded_shader_program_count());
    result = 15;
  }
  // The engine still draws with its own programs after the table filled.
  if (!engine::tests::settle_frames(pipeline, 1)) {
    result = 16;
  }
  return result;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("shader_program_budget_gpu_test",
                                           &run);
}
