// Verifies that a shader program follows its source when an asset move
// takes the source and its cooked files to another path (#1614): the
// program keeps its handle, a move that keeps the files' times links
// nothing, a rename that cooked them again links them from the new path
// at the next poll, a recook there reloads it, and a load of the new path
// is that program rather than a second one. A program whose files are not
// at the new path keeps the one it draws with and waits on them there. A
// path longer than the shader system holds is refused and logged. The
// programs of two surfaces that took each other's names each follow their
// own (#1637), and a program follows its vertex source too. Moving a
// catalogued surface, alone or with its folder, does the same through
// runtime::relocate_moved_assets. The fake device links the cooked binaries
// the shader system reads, so which file a program came from is what each
// check reads.

#include "engine/content/asset_catalog.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/runtime/asset_relocation.h"

#include "../fake_render_device.h"
#include "../test_harness.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <system_error>

namespace {

namespace ct = engine::content;
namespace er = engine::renderer;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "surface_relocation_project";
constexpr const char *kVertex = "assets/pass.vert";
constexpr const char *kOld = "assets/fx/glow.surface";
constexpr const char *kMoved = "assets/art/glow.surface";
constexpr const char *kNew = "assets/art/shine.surface";

/// The fragment binary the last link read, and how many links there were.
std::string g_linkedFragment{};
std::uint32_t g_links = 0U;
std::uint32_t g_destroyed = 0U;
std::uint32_t g_errors = 0U;

void count_errors(engine::core::LogLevel level, const char *, const char *,
                  void *) noexcept {
  if (level == engine::core::LogLevel::Error) {
    ++g_errors;
  }
}

const char *spirv_profile() noexcept { return "spirv"; }

er::DeviceProgramHandle link_program(const void *, std::ptrdiff_t,
                                     const void *fragment,
                                     std::ptrdiff_t size) noexcept {
  g_linkedFragment.assign(static_cast<const char *>(fragment),
                          static_cast<std::size_t>(size));
  return er::DeviceProgramHandle{++g_links};
}

void destroy_program(er::DeviceProgramHandle) noexcept { ++g_destroyed; }

/// The cooked binary of the source at virtual path `source`, for the
/// variant `key`.
fs::path cooked_file(const char *source, const char *key) {
  char base[256] = {};
  if (!er::cooked_shader_base_path(source, base, sizeof(base))) {
    return fs::path();
  }
  // The virtual path's "assets/" is the project's folder.
  return fs::path(kProject) /
         (std::string(base).substr(std::string("assets/").size()) + "." + key +
          ".spirv.bin");
}

/// Writes the cooked binary of `source`'s variant `key`, a second newer
/// than the last one written, so a change shows on any filesystem's clock.
bool cook(const char *source, const char *key, const std::string &bytes) {
  static const fs::file_time_type started = fs::file_time_type::clock::now();
  static int cooks = 0;
  const fs::path file = cooked_file(source, key);
  std::error_code ec{};
  fs::create_directories(file.parent_path(), ec);
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << bytes;
  out.close();
  if (ec || !out.good()) {
    return false;
  }
  fs::last_write_time(file, started + std::chrono::seconds(++cooks), ec);
  return !ec;
}

/// Moves `from`'s cooked binaries to `to` as asset_packer --move does,
/// each keeping its modification time.
bool move_cook(const char *from, const char *to) {
  bool moved = true;
  for (const char *key : {"default", "PBR_FULL"}) {
    std::error_code ec{};
    const fs::file_time_type time =
        fs::last_write_time(cooked_file(from, key), ec);
    fs::create_directories(cooked_file(to, key).parent_path(), ec);
    fs::rename(cooked_file(from, key), cooked_file(to, key), ec);
    fs::last_write_time(cooked_file(to, key), time, ec);
    moved = moved && !ec;
  }
  return moved;
}

/// Cooks the source at `from` under the name `to`, as a rename does: new
/// binaries holding `bytes`, the old ones removed.
bool rename_cook(const char *from, const char *to, const std::string &bytes) {
  bool renamed = true;
  for (const char *key : {"default", "PBR_FULL"}) {
    std::error_code ec{};
    fs::remove(cooked_file(from, key), ec);
    renamed = renamed && !ec && cook(to, key, bytes);
  }
  return renamed;
}

/// Starts each check from an empty project with the pass's vertex stages
/// and the surface at `kOld` cooked, and no program loaded.
bool start_clean() {
  er::shutdown_shader_system();
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  g_errors = 0U;
  return er::initialize_shader_system() && cook(kVertex, "default", "vertex") &&
         cook(kVertex, "SKINNED", "posed vertex") &&
         cook(kOld, "default", "glow plain") &&
         cook(kOld, "PBR_FULL", "glow full");
}

/// The program the surface at `source` draws with, its skinned sibling
/// for `skinned`: the same fragment behind another vertex stage.
er::ShaderProgramHandle load(const char *source, bool skinned = false) {
  const er::ShaderDefine define{"SKINNED", "1", er::ShaderStages::Vertex};
  er::ShaderVariantDesc desc{};
  desc.vertPath = kVertex;
  desc.fragPath = source;
  desc.defines = skinned ? &define : nullptr;
  desc.defineCount = skinned ? 1U : 0U;
  return er::load_shader_variant(desc);
}

/// Polls and returns how many programs that linked.
std::uint32_t poll() {
  const std::uint32_t before = g_links;
  er::check_shader_reload();
  return g_links - before;
}

void check_program_follows() {
  g_tests.check(start_clean(), "write and load the first project");
  const er::ShaderProgramHandle plain = load(kOld);
  const er::ShaderProgramHandle skinned = load(kOld, true);
  const er::DeviceProgramHandle first = er::shader_device_program(plain);
  g_tests.check((plain != er::kInvalidShaderProgram) &&
                    (skinned != er::kInvalidShaderProgram) && (poll() == 0U),
                "both programs load and the poll is quiet");

  g_tests.check(
      move_cook(kOld, kMoved) && er::relocate_shader_source(kOld, kMoved) &&
          (poll() == 0U) && (er::shader_device_program(plain) == first),
      "files that only moved link nothing");
  g_tests.check(cook(kMoved, "default", "glow edited") && (poll() == 2U) &&
                    (g_linkedFragment == "glow edited"),
                "a recook where they moved reloads both programs");

  const er::DeviceProgramHandle edited = er::shader_device_program(plain);
  g_tests.check(rename_cook(kMoved, kNew, "shine") &&
                    er::relocate_shader_source(kMoved, kNew) &&
                    (er::shader_device_program(plain) == edited),
                "a renamed surface's programs draw on until the next poll");
  g_destroyed = 0U;
  g_tests.check((poll() == 2U) && (g_linkedFragment == "shine") &&
                    (g_destroyed == 2U) &&
                    (er::shader_device_program(plain) != edited),
                "which links both from what the rename cooked");
  g_tests.check(poll() == 0U, "and the poll after it is quiet");

  const std::size_t loaded = er::loaded_shader_program_count();
  g_tests.check((load(kNew) == plain) && (load(kNew, true) == skinned) &&
                    (er::loaded_shader_program_count() == loaded) &&
                    (g_errors == 0U),
                "loading the new path is the program that moved there, and "
                "nothing was an error");
}

void check_failed_link_waits_there() {
  g_tests.check(start_clean(), "write the project");
  const er::ShaderProgramHandle program = load(kOld);
  const er::DeviceProgramHandle first = er::shader_device_program(program);
  std::error_code ec{};
  fs::remove(cooked_file(kOld, "default"), ec);
  g_tests.check(er::relocate_shader_source(kOld, kNew) && (poll() == 0U) &&
                    (g_errors == 1U) &&
                    (er::shader_device_program(program) == first),
                "with no cook at the new path the program stays, said once");
  g_tests.check((poll() == 0U) && (g_errors == 1U),
                "the poll does not repeat it");
  g_tests.check(cook(kNew, "default", "late") && (poll() == 1U) &&
                    (g_linkedFragment == "late"),
                "the cook that lands at the new path is linked");
}

void check_refused_path() {
  g_tests.check(start_clean(), "write the project");
  const er::ShaderProgramHandle program = load(kOld);
  const er::DeviceProgramHandle first = er::shader_device_program(program);
  const std::string longest = "assets/" + std::string(120U, 'a');
  const std::string tooLong = longest + "a";
  g_tests.check(!er::relocate_shader_source(kOld, tooLong.c_str()) &&
                    (g_errors == 1U) && (poll() == 0U) &&
                    (er::shader_device_program(program) == first),
                "a path past the shader system's limit is refused, logged and "
                "changes nothing");
  g_tests.check(
      er::relocate_shader_source("assets/none.surface", tooLong.c_str()) &&
          (g_errors == 1U),
      "a source no program was loaded from needs no relocation");
  g_tests.check(!er::relocate_shader_source(nullptr, kNew) &&
                    !er::relocate_shader_source(kOld, nullptr),
                "a missing path is refused");
}

void check_swapped_sources() {
  g_tests.check(start_clean() && cook(kNew, "default", "shine plain"),
                "write a project of two surfaces");
  const er::ShaderProgramHandle glow = load(kOld);
  const er::ShaderProgramHandle shine = load(kNew);
  const er::DeviceProgramHandle first = er::shader_device_program(glow);
  constexpr const char *kAside = "assets/fx/aside.surface";
  const auto move_default = [](const char *from, const char *to) {
    std::error_code ec{};
    fs::rename(cooked_file(from, "default"), cooked_file(to, "default"), ec);
    return !ec;
  };
  const er::ShaderSourceMove swap[] = {{kOld, kNew}, {kNew, kOld}};
  g_tests.check(move_default(kOld, kAside) && move_default(kNew, kOld) &&
                    move_default(kAside, kNew) &&
                    er::relocate_shader_sources(swap, 2U) && (poll() == 0U) &&
                    (er::shader_device_program(glow) == first),
                "two surfaces that took each other's names link nothing");
  g_tests.check((load(kNew) == glow) && (load(kOld) == shine),
                "and each program is the one of its own surface's new name");
  g_tests.check(cook(kNew, "default", "glow edited") && (poll() == 1U) &&
                    (g_linkedFragment == "glow edited") &&
                    (er::shader_device_program(glow) != first) &&
                    (g_errors == 0U),
                "which a recook there reloads");
}

void check_vertex_source_moves() {
  g_tests.check(start_clean(), "write the project");
  const er::ShaderProgramHandle program = load(kOld);
  const er::DeviceProgramHandle first = er::shader_device_program(program);
  constexpr const char *kThere = "assets/passes/pass.vert";
  const er::ShaderSourceMove moves[] = {{"assets/none.surface", kNew},
                                        {kVertex, kThere}};
  g_tests.check(cook(kThere, "default", "vertex edited") &&
                    er::relocate_shader_sources(moves, 2U) && (poll() == 1U) &&
                    (g_linkedFragment == "glow plain") &&
                    (er::shader_device_program(program) != first) &&
                    (g_errors == 0U),
                "a program links from where its vertex source moved");
}

/// A catalog holding the surface at `path`.
std::unique_ptr<ct::AssetCatalog> make_catalog(const char *path) {
  std::unique_ptr<ct::AssetCatalog> catalog(new (std::nothrow)
                                                ct::AssetCatalog());
  if (catalog == nullptr) {
    return catalog;
  }
  ct::AssetMetadata record{};
  record.assetId = ct::asset_id_for_path(catalog.get(), path);
  record.typeTag = ct::AssetTypeTag::Surface;
  record.ref.guid = engine::core::AssetGuid{1U, 2U};
  ct::write_metadata_path(&record.filePath, path);
  return ct::register_asset_metadata(catalog.get(), record) ? std::move(catalog)
                                                            : nullptr;
}

void check_catalogued_surface_moves() {
  g_tests.check(start_clean(), "write the project");
  const std::unique_ptr<ct::AssetCatalog> catalog = make_catalog(kOld);
  const er::ShaderProgramHandle program = load(kOld);
  if ((catalog == nullptr) || (program == er::kInvalidShaderProgram)) {
    g_tests.fail("catalogue and load the surface");
    return;
  }
  engine::runtime::AssetMove rename{};
  rename.fromVirtualPath = kOld;
  rename.toVirtualPath = "assets/fx/shine.surface";
  rename.sourceGuid = engine::core::AssetGuid{1U, 2U};
  g_tests.check(rename_cook(kOld, rename.toVirtualPath, "renamed") &&
                    (engine::runtime::relocate_moved_assets(catalog.get(),
                                                            nullptr, rename)
                         .relocated == 1U) &&
                    (poll() == 1U) && (g_linkedFragment == "renamed"),
                "a renamed surface's program links from its new name");

  engine::runtime::AssetMove folder{};
  folder.fromVirtualPath = "assets/fx";
  folder.toVirtualPath = "assets/looks";
  folder.folder = true;
  g_tests.check(move_cook(rename.toVirtualPath, "assets/looks/shine.surface") &&
                    (engine::runtime::relocate_moved_assets(catalog.get(),
                                                            nullptr, folder)
                         .relocated == 1U) &&
                    (poll() == 0U),
                "a surface in a moved folder keeps its program too");
  g_tests.check(cook("assets/looks/shine.surface", "default", "edited") &&
                    (poll() == 1U) && (g_linkedFragment == "edited") &&
                    (g_errors == 0U),
                "and an edit cooked there reaches it");
}

} // namespace

int main() {
  engine::tests::reset_fake_device();
  er::RenderDevice &device = engine::tests::fake_device();
  device.caps.cookedPrograms = true;
  device.cooked_program_profile = &spirv_profile;
  device.create_program_binary = &link_program;
  device.destroy_program = &destroy_program;
  std::error_code ec{};
  fs::create_directories(kProject, ec);
  if (ec || !engine::core::initialize_logging() ||
      !engine::core::initialize_vfs() ||
      !engine::core::mount("assets", kProject) ||
      !engine::core::log_register_sink(&count_errors, nullptr)) {
    g_tests.fail("start logging and mount the project");
    return g_tests.finish("surface relocation tests");
  }
  check_program_follows();
  check_failed_link_waits_there();
  check_refused_path();
  check_swapped_sources();
  check_vertex_source_moves();
  check_catalogued_surface_moves();
  er::shutdown_shader_system();
  engine::core::log_unregister_sink(&count_errors, nullptr);
  engine::core::shutdown_vfs();
  engine::core::shutdown_logging();
  fs::remove_all(kProject, ec);
  return g_tests.finish("surface relocation tests");
}
