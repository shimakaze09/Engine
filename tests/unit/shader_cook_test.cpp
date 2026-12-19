// Verifies the packer's bgfx shader cook (#138 Phase C) through the
// production CLI: a full cook commits every manifest output plus the
// cook stamp, a compute entry, and a draw-stage entry marked as reading
// storage, cook for every profile whose API has a compute stage and for
// no other, and an unchanged re-run skips as up to date. On a manifest of
// one shader, two independent cooks are byte-identical (determinism), a
// source edit recooks through the stamp, and a failing shaderc leaves no
// stamp so a partial generation is never certified.

#include "../test_harness.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using engine::tests::TestContext;

/// Quoted command-line fragment.
std::string quoted(const std::string &value) {
  return "\"" + value + "\"";
}

/// Runs the packer's shader cook against a manifest; returns exit code.
int run_cook(const std::string &packer, const std::string &manifest,
             const std::string &outDir, const std::string &shaderc,
             const std::string &include) {
  std::string command =
      quoted(packer) + " --shader-manifest " + quoted(manifest) +
      " --shader-out " + quoted(outDir) + " --shaderc " + quoted(shaderc) +
      " --shader-include " + quoted(include) +
#if defined(_WIN32)
      // Windows hosts also cook DXBC (#301): the CI lanes prove the
      // s_5_0 compile of the whole manifest through the production CLI.
      " --profiles glsl,essl,spirv,metal,dx11,dxil";
#elif defined(__APPLE__)
      // shaderc ships no DXC for macOS, so no DXIL there.
      " --profiles glsl,essl,spirv,metal";
#else
      " --profiles glsl,essl,spirv,metal,dxil";
#endif
#ifdef _WIN32
  // cmd.exe strips the outer quote pair from the whole command line
  // (same wrap the packer applies to its own shaderc invocations).
  command = "\"" + command + "\"";
#endif
  return std::system(command.c_str());
}

/// True when the byte blob contains the needle text.
bool contains(const std::vector<char> &bytes, const char *needle) {
  return std::string(bytes.begin(), bytes.end()).find(needle) !=
         std::string::npos;
}

/// Whole-file byte read; empty on failure.
std::vector<char> read_file(const fs::path &path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return {};
  }
  return std::vector<char>((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
}

/// Copies the shader source directory into a scratch copy the test may
/// mutate.
bool copy_sources(const fs::path &from, const fs::path &to) {
  std::error_code error;
  fs::create_directories(to, error);
  fs::copy(from, to,
           fs::copy_options::overwrite_existing |
               fs::copy_options::recursive,
           error);
  return !error;
}

} // namespace

int main() {
  TestContext t{};
  const std::string packer = ENGINE_TEST_ASSET_PACKER;
  const std::string shaderc = ENGINE_TEST_SHADERC;
  const std::string include = ENGINE_TEST_SHADER_INCLUDE;
  const fs::path sourceDir = ENGINE_TEST_SHADER_SOURCE_DIR;

  const fs::path scratch =
      fs::temp_directory_path() / "engine_shader_cook_test";
  std::error_code ignored;
  fs::remove_all(scratch, ignored);
  const fs::path sources = scratch / "sources";
  const fs::path outA = scratch / "outA";
  const fs::path outB = scratch / "outB";
  if (!copy_sources(sourceDir, sources)) {
    t.fail("copy shader sources to scratch");
    return t.finish("shader_cook");
  }
  const std::string manifest = (sources / "shaders.manifest").string();

  // Inject a depth-only probe (empty main, the shadow-depth fragment
  // shape) so the bodyless-prototype regression below is provable
  // regardless of which engine shaders the manifest currently lists.
  {
    std::ofstream probe(sources / "empty_probe.fs.sc");
    probe << "// Depth-only cook probe: an empty main body must survive "
             "the cook as a definition.\n\n"
             "#include <bgfx_shader.sh>\n\nvoid main() {\n}\n";
  }
  // And a compute probe: the engine manifest may list no compute stage,
  // and the cook must still prove it builds one per profile.
  {
    std::ofstream probe(sources / "compute_probe.cs.sc");
    probe << "// Compute cook probe: one compute stage, cooked for every "
             "profile whose API has one.\n\n"
             "#include <bgfx_compute.sh>\n\n"
             "BUFFER_RW(probeData, vec4, 0);\n\n"
             "NUM_THREADS(64, 1, 1)\nvoid main()\n{\n"
             "\tprobeData[gl_GlobalInvocationID.x] = vec4_splat(1.0);\n}\n";
  }
  // And a vertex stage reading a storage buffer, marked "storage".
  {
    std::ofstream probe(sources / "storage_probe.vs.sc");
    probe << "$input a_position\n\n"
             "// Storage cook probe: a vertex stage reading a storage "
             "buffer, cooked only where compute is.\n\n"
             "#include <bgfx_compute.sh>\n\n"
             "BUFFER_RO(probeWords, uint, 0);\n\n"
             "void main() {\n"
             "    float word = float(probeWords[uint(gl_InstanceID)]);\n"
             "    gl_Position = vec4(a_position.xy, word, 1.0);\n}\n";
  }
  {
    std::vector<char> text = read_file(manifest);
    const std::string needle = "\"shaders\": [";
    std::string body(text.begin(), text.end());
    const std::size_t at = body.find(needle);
    if (at == std::string::npos) {
      t.fail("manifest shaders array located");
      return t.finish("shader_cook");
    }
    body.insert(at + needle.size(),
                "\n    {\"source\": \"empty_probe.fs.sc\", \"type\": "
                "\"fragment\", \"output\": \"empty_probe.frag\", "
                "\"variants\": [[]]},"
                "\n    {\"source\": \"compute_probe.cs.sc\", \"type\": "
                "\"compute\", \"output\": \"compute_probe.comp\", "
                "\"variants\": [[]]},"
                "\n    {\"source\": \"storage_probe.vs.sc\", \"type\": "
                "\"vertex\", \"output\": \"storage_probe.vert\", "
                "\"variants\": [[]], \"storage\": true},");
    std::ofstream out(manifest, std::ios::binary | std::ios::trunc);
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
  }

  // Full cook commits outputs and the stamp.
  t.check(run_cook(packer, manifest, outA.string(), shaderc, include) == 0,
          "initial cook succeeds");
  const fs::path sample = outA / "debug_line.vert.default.glsl.bin";
  const fs::path stamp = outA / "bgfx_shaders.cookstamp";
  t.check(fs::exists(sample), "cooked binary present");
  t.check(fs::exists(outA / "tonemap.frag.default.spirv.bin"),
          "second profile present");
  t.check(fs::exists(stamp), "cook stamp committed");
  // Metal cooks on any host. Its binaries keep a complete uniform table:
  // the samplers the deferred lighting reads only through texelFetch are
  // still listed, which is why metal links without spirv sidecars (the
  // tables fxc and DXC strip, for dx11 and dxil, are the cases that need
  // them).
  const std::vector<char> deferredMetal =
      read_file(outA / "deferred_lighting.frag.default.metal.bin");
  t.check(!deferredMetal.empty(), "metal profile cooked");
  t.check(contains(deferredMetal, "uLightTableSampler"),
          "metal keeps the fetch-only sampler in its uniform table");
#if !defined(__APPLE__)
  // DXIL, for Direct3D 12: the whole manifest must compile under DXC,
  // which is stricter than fxc.
  const std::vector<char> deferredDxil =
      read_file(outA / "deferred_lighting.frag.default.dxil.bin");
  t.check(contains(deferredDxil, "uInvProjection"),
          "dxil profile cooked with its uniform table");
#endif
  // Compute stages: a "CSH" binary for each profile with a compute
  // stage, and none for essl, whose ES 3.0 API has no compute stage.
  {
    const char *computeProfiles[] = {"glsl", "spirv", "metal",
#if !defined(__APPLE__)
                                     "dxil",
#endif
    };
    for (const char *profile : computeProfiles) {
      const std::vector<char> compute = read_file(
          outA / ("compute_probe.comp.default." + std::string(profile) +
                  ".bin"));
      t.check((compute.size() > 3U) && (compute[0] == 'C') &&
                  (compute[1] == 'S') && (compute[2] == 'H'),
              "a compute stage cooks for each profile that has one");
    }
    t.check(!fs::exists(outA / "compute_probe.comp.default.essl.bin"),
            "no essl compute stage is cooked");
    for (const char *profile : computeProfiles) {
      const std::vector<char> storage =
          read_file(outA / ("storage_probe.vert.default." +
                            std::string(profile) + ".bin"));
      t.check((storage.size() > 3U) && (storage[0] == 'V') &&
                  (storage[1] == 'S') && (storage[2] == 'H'),
              "a storage-reading vertex stage cooks where compute is");
    }
    t.check(!fs::exists(outA / "storage_probe.vert.default.essl.bin"),
            "no essl storage-reading stage is cooked");
  }
  const std::vector<char> firstBytes = read_file(sample);
  t.check(!firstBytes.empty(), "cooked binary non-empty");

  // GL-flavor output fixups (fresh-recook regressions): the essl MRT
  // declaration shrinks to the written attachment count (shaderc's
  // hardcoded [8] exceeds WebGL MAX_DRAW_BUFFERS), and an empty
  // depth-only main survives as a definition (glsl-optimizer otherwise
  // emits a bodyless prototype GL rejects).
  const std::vector<char> gbufferEssl =
      read_file(outA / "gbuffer.frag.default.essl.bin");
  t.check(contains(gbufferEssl, "bgfx_FragData[4];"),
          "essl G-buffer declares only the written MRT slots");
  t.check(!contains(gbufferEssl, "bgfx_FragData[8];"),
          "essl G-buffer sheds shaderc's hardcoded MRT count");
  const std::vector<char> probeEssl =
      read_file(outA / "empty_probe.frag.default.essl.bin");
  t.check(contains(probeEssl, "void main(){}"),
          "essl depth-only fragment keeps a main definition");
  t.check(!contains(probeEssl, "void main ();"),
          "essl depth-only fragment is not a bodyless prototype");
  // The shadow-atlas taps sample at explicit LOD 0. glsl-optimizer can
  // lower an LOD tap to an ES 2.0 extension name bgfx's GLES3 preamble
  // does not map, which fails the WebGL2 compile at first submit (fatal
  // in bgfx); the names that preamble maps onto textureLod are
  // texture2DLod and textureLod itself.
  for (const char *output : {"deferred_lighting.frag.default.essl.bin",
                             "pbr.frag.PBR_FULL.essl.bin"}) {
    const std::vector<char> essl = read_file(outA / output);
    t.check(!essl.empty(), "essl shadow-atlas consumer cooked");
    t.check(!contains(essl, "texture2DArrayLodEXT") &&
                !contains(essl, "texture2DLodEXT"),
            "essl carries no ES 2.0 LOD extension call");
    t.check(contains(essl, "texture2DLod") || contains(essl, "textureLod"),
            "essl samples the shadow atlas at an explicit LOD");
  }

  // Unchanged re-run: stamp-driven skip, bytes untouched.
  t.check(run_cook(packer, manifest, outA.string(), shaderc, include) == 0,
          "unchanged re-run succeeds");
  t.check(read_file(sample) == firstBytes, "skip left bytes untouched");

  // The lifecycle below recooks a whole set at each step, so it runs on a
  // manifest of one shader: four more cooks of the engine's manifest took
  // a Debug build past the suite's timeout, and what each step asserts
  // holds for any set (the full manifest's compile is the build's own
  // cook target, and the checks above).
  const std::string lifecycle = (sources / "lifecycle.manifest").string();
  {
    std::ofstream out(lifecycle, std::ios::binary | std::ios::trunc);
    out << "{\n  \"shaders\": [\n"
           "    {\"source\": \"debug_line.vs.sc\", \"type\": \"vertex\", "
           "\"output\": \"debug_line.vert\", \"variants\": [[]]},\n"
           "    {\"source\": \"debug_line.fs.sc\", \"type\": \"fragment\", "
           "\"output\": \"debug_line.frag\", \"variants\": [[]]}\n"
           "  ]\n}\n";
  }
  const fs::path lifecycleSample = outB / "debug_line.vert.default.glsl.bin";
  const fs::path lifecycleStamp = outB / "bgfx_shaders.cookstamp";

  // Determinism: an independent cook produces identical bytes.
  t.check(run_cook(packer, lifecycle, outB.string(), shaderc, include) == 0,
          "independent cook succeeds");
  t.check(read_file(lifecycleSample) == firstBytes,
          "independent cook is byte-identical");

  // A source edit invalidates the stamp and recooks. Comments are
  // stripped at compile, so the observable is the rewritten stamp (its
  // dependency digests change), not the output bytes.
  const std::vector<char> firstStamp = read_file(lifecycleStamp);
  {
    std::ofstream file(sources / "debug_line.vs.sc", std::ios::app);
    file << "\n// recook probe\n";
  }
  t.check(run_cook(packer, lifecycle, outB.string(), shaderc, include) == 0,
          "recook after source edit succeeds");
  t.check(read_file(lifecycleStamp) != firstStamp,
          "edited source re-certified through a fresh stamp");
  t.check(!read_file(lifecycleSample).empty(), "recooked binary present");

  // #290 regression: a relative --shader-out over a dir last stamped
  // with absolute paths must repack in place, not sweep the fresh set
  // as "stale" and fail the stamp (which destroyed the whole output
  // set before the fix).
  {
    std::ofstream file(sources / "debug_line.vs.sc", std::ios::app);
    file << "\n// relative-out probe\n";
  }
  const fs::path savedCwd = fs::current_path();
  fs::current_path(scratch);
  const int relativeExit =
      run_cook(packer, lifecycle, "outB", shaderc, include);
  fs::current_path(savedCwd);
  t.check(relativeExit == 0, "relative --shader-out recook succeeds");
  t.check(fs::exists(lifecycleSample),
          "relative recook keeps the cooked binary set");
  t.check(fs::exists(lifecycleStamp),
          "relative recook re-certifies the stamp");

  // A failing tool must not certify a partial generation: no stamp.
  const fs::path outC = scratch / "outC";
  t.check(run_cook(packer, lifecycle, outC.string(),
                   (scratch / "missing-shaderc").string(), include) != 0,
          "missing shaderc fails the cook");
  t.check(!fs::exists(outC / "bgfx_shaders.cookstamp"),
          "failed cook leaves no stamp");

  fs::remove_all(scratch, ignored);
  return t.finish("shader_cook");
}
