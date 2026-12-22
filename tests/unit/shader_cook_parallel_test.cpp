// The shader cook compiles several shaders at once (#1610). Drives the
// production packer CLI with the fake compiler (fake_shaderc_main.cpp),
// one of whose runs can wait for a file another creates, which says which
// of the two ends first without timing either.
//
// - A compile that waits for a later one still finishes: the two overlap.
// - Many more shaders than run at once each get the binary compiled from
//   their own source, in the manifest's order.
// - A cook that fails names the first shader in the manifest's order that
//   does not compile, though a later one failed before it, with what the
//   compiler said of that one alone; the compiles after it are ended, and
//   nothing is written or left behind.

#include "../test_harness.h"
#include "../tool_run.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

engine::tests::TestContext g_tests{};

bool write_text(const fs::path &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return file.good();
}

std::string read_text(const fs::path &path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file),
                     std::istreambuf_iterator<char>());
}

bool holds(const std::string &text, const std::string &what) {
  return text.find(what) != std::string::npos;
}

/// One case's folders under the scratch folder: its sources, the bgfx
/// headers it includes, its outputs, and the files its runs wait for.
struct CookCase final {
  fs::path root{};

  fs::path sources() const { return root / "sources"; }
  fs::path include() const { return root / "include"; }
  fs::path out() const { return root / "out"; }
  /// The line that makes a run create the file `name`.
  std::string mark(const char *name) const {
    return "// FAKE_SHADERC_MARK " + (root / name).generic_string() + "\n";
  }
  /// The line that makes a run wait until the file `name` is there.
  std::string wait_for(const char *name) const {
    return "// FAKE_SHADERC_WAIT_FOR " + (root / name).generic_string() + "\n";
  }
  fs::path binary(std::size_t shader) const {
    return out() /
           ("probe" + std::to_string(shader) + ".frag.default.glsl.bin");
  }
};

/// Writes a manifest of the fragment shaders whose texts are `shaders`,
/// probe0.fs.sc on.
bool write_case(const CookCase &cook, const std::vector<std::string> &shaders) {
  std::error_code ec{};
  fs::create_directories(cook.sources(), ec);
  fs::create_directories(cook.include(), ec);
  bool ok =
      !ec && write_text(cook.include() / "bgfx_shader.sh", "// stub\n") &&
      write_text(cook.include() / "bgfx_compute.sh", "// stub\n") &&
      write_text(cook.sources() / "varying.def.sc", "vec4 v_color : COLOR0;\n");
  std::string manifest = "{\n  \"shaders\": [\n";
  for (std::size_t i = 0U; i < shaders.size(); ++i) {
    const std::string name = "probe" + std::to_string(i);
    ok = ok && write_text(cook.sources() / (name + ".fs.sc"), shaders[i]);
    manifest += std::string((i == 0U) ? "" : ",\n") + "    {\"source\": \"" +
                name + ".fs.sc\", \"type\": \"fragment\", \"output\": \"" +
                name + ".frag\", \"variants\": [[]]}";
  }
  return ok && write_text(cook.sources() / "shaders.manifest",
                          manifest + "\n  ]\n}\n");
}

/// Cooks the case, and keeps what the packer said in `said`.
int run_cook(const CookCase &cook, std::string *said) {
  return engine::tests::run_tool(
      {ENGINE_TEST_ASSET_PACKER, "--shader-manifest",
       (cook.sources() / "shaders.manifest").string(), "--shader-out",
       cook.out().string(), "--shaderc", ENGINE_TEST_FAKE_SHADERC,
       "--shader-include", cook.include().string(), "--profiles", "glsl"},
      said);
}

void check_overlap(const fs::path &scratch) {
  const CookCase cook{scratch / "overlap"};
  std::string said{};
  g_tests.check(write_case(cook, {cook.wait_for("second_ran") + "// first\n",
                                  cook.mark("second_ran") + "// second\n"}),
                "write a shader that waits for the next one");
  g_tests.check((run_cook(cook, &said) == 0) &&
                    holds(read_text(cook.binary(0U)), "// first") &&
                    holds(read_text(cook.binary(1U)), "// second"),
                "a compile still running does not hold up the next");
}

void check_order(const fs::path &scratch) {
  constexpr std::size_t kShaders = 64U;
  const CookCase cook{scratch / "order"};
  std::vector<std::string> shaders;
  for (std::size_t i = 0U; i < kShaders; ++i) {
    shaders.push_back("// shader number " + std::to_string(i) + ".\n");
  }
  std::string said{};
  g_tests.check(write_case(cook, shaders), "write many shaders");
  g_tests.check(run_cook(cook, &said) == 0, "many shaders cook");
  bool own = true;
  std::string index;
  for (std::size_t i = 0U; i < kShaders; ++i) {
    own = own && holds(read_text(cook.binary(i)), shaders[i]);
    index += cook.binary(i).filename().string() + "\n";
  }
  g_tests.check(own, "each binary is compiled from its own source");
  g_tests.check(holds(read_text(cook.out() / "bgfx_shaders"), index),
                "the cook's index lists them in the manifest's order");
}

void check_failure(const fs::path &scratch) {
  const CookCase cook{scratch / "failure"};
  // The second shader fails as soon as it runs, and only then does the
  // first. The third waits for a file nothing creates.
  std::string said{};
  g_tests.check(
      write_case(cook, {cook.wait_for("second_ran") + "// FAKE_SHADERC_FAIL\n",
                        cook.mark("second_ran") + "// FAKE_SHADERC_FAIL\n",
                        cook.wait_for("never") + "// third\n"}),
      "write two shaders that fail and one that hangs");
  g_tests.check(run_cook(cook, &said) == 1, "the cook fails");
  g_tests.check(holds(said, "shaderc failed for") && holds(said, "refused") &&
                    holds(said, "probe0.fs.sc") &&
                    !holds(said, "probe1.fs.sc") &&
                    !holds(said, "probe2.fs.sc"),
                "it reports the first in order, with what the compiler said "
                "of that one alone");
  std::error_code ec{};
  g_tests.check(!fs::exists(cook.root / "never.gave_up", ec) && !ec,
                "a compile after the failure is ended, not waited for");
  g_tests.check(fs::is_empty(cook.out(), ec) && !ec,
                "nothing is written, and no staged file is left behind");
}

} // namespace

int main() {
  const fs::path scratch =
      fs::temp_directory_path() / "engine_shader_cook_parallel_test";
  std::error_code ec{};
  fs::remove_all(scratch, ec);
  check_overlap(scratch);
  check_order(scratch);
  check_failure(scratch);
  fs::remove_all(scratch, ec);
  return g_tests.finish("shader_cook_parallel");
}
