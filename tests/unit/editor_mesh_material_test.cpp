// Verifies the material rows the Inspector's Mesh section shows, as
// Unity's Inspector shows a renderer's material, on headless ImGui frames
// through draw_mesh_component_fields: a mesh with no material reference
// names the Default Material it draws with, its Physically Based shader
// and its empty texture slots, and offers the mesh's own albedo,
// roughness, metallic and opacity; a mesh referencing a loaded material
// shows that material's shader and textures with a button to edit it,
// and not the mesh's own values, which it does not draw with; and the
// runtime's loaded-material query never reads a file.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_panels_inspector_custom.h"
#include "editor_theme.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/asset_database.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/service_registry.h"
#include "engine/runtime/world.h"

namespace {

engine::tests::TestContext g_tests;

constexpr const char *kMountPrefix = "meshmat";
constexpr const char *kOsPath = "editor_mesh_material_test.mat";
constexpr const char *kVirtualPath = "meshmat/editor_mesh_material_test.mat";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

bool has(const std::string &text, const char *part) noexcept {
  return text.find(part) != std::string::npos;
}

bool write_file(const char *path, const char *text) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::string body(text);
  const std::size_t written = std::fwrite(body.data(), 1U, body.size(), file);
  std::fclose(file);
  return written == body.size();
}

/// What the Mesh section's rows for `mesh` put in ImGui's log.
std::string logged_mesh_rows(engine::runtime::MeshComponent &mesh) noexcept {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 900.0F));
  ImGui::Begin("Mesh");
  ImGui::LogToBuffer();
  static_cast<void>(engine::editor::draw_mesh_component_fields(
      engine::runtime::kInvalidEntity, mesh, true));
  std::string logged = ImGui::GetCurrentContext()->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::End();
  ImGui::Render();
  return logged;
}

/// A mesh with no material draws with the Default Material, and its
/// section says so the way Unity's names Default-Material.
void check_default_material_rows() noexcept {
  engine::runtime::MeshComponent mesh{};
  const std::string rows = logged_mesh_rows(mesh);
  check(has(rows, "Default Material"),
        "a mesh with no material names the Default Material");
  check(has(rows, "Shader") && has(rows, "Physically Based"),
        "the Default Material's shader is Physically Based");
  check(has(rows, "Textures") && has(rows, "Albedo") &&
            has(rows, "Metal/Rough") && has(rows, "Emissive") &&
            has(rows, "Occlusion") && has(rows, "Opacity") &&
            has(rows, "None"),
        "the Default Material's texture slots show, empty");
  check(has(rows, "Roughness") && has(rows, "Metallic"),
        "the mesh's own values, which it draws with, are offered");
  check(!has(rows, "Edit Material"),
        "the built-in Default Material offers no editor");
}

/// A referenced material that is loaded shows its own shader and
/// textures, and the mesh's values, only its fallback, are not offered.
void check_referenced_material_rows() noexcept {
  if (!engine::core::initialize_vfs()) {
    check(false, "the VFS starts");
    return;
  }
  std::unique_ptr<engine::renderer::AssetDatabase> database(
      new (std::nothrow) engine::renderer::AssetDatabase());
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  engine::runtime::EngineAssetDatabaseService service{};
  service.database = database.get();
  service.catalog = catalog.get();
  engine::runtime::set_editor_asset_service(&service);
  const bool ready = (database != nullptr) && (catalog != nullptr) &&
                     engine::core::mount(kMountPrefix, ".") &&
                     write_file(kOsPath, "{\"version\":4,\"shadingModel\":"
                                         "\"toon\",\"roughness\":0.3}");
  check(ready, "the material fixture is written and mounted");

  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(kVirtualPath);
  check(!engine::runtime::editor_loaded_material(id).found,
        "an unloaded material is not found, its file unread");

  engine::runtime::MeshComponent mesh{};
  mesh.materialAssetId = id;
  const std::string unloaded = logged_mesh_rows(mesh);
  check(!has(unloaded, "Shader") && !has(unloaded, "Roughness"),
        "an unloaded material shows neither a shader nor the mesh's values");

  const engine::runtime::EditorMaterialState loaded =
      engine::runtime::editor_load_material(kVirtualPath);
  check(loaded.found && (loaded.materialId == id),
        "the fixture material loads");
  check(engine::runtime::editor_loaded_material(id).found,
        "a loaded material is found");

  const std::string rows = logged_mesh_rows(mesh);
  check(has(rows, "Shader") && has(rows, "Toon"),
        "a referenced material shows its own shader");
  check(has(rows, "Textures") && has(rows, "Metal/Rough"),
        "a referenced material shows its texture slots");
  check(has(rows, "Edit Material"),
        "a referenced material offers its editor");
  check(!has(rows, "Default Material") && !has(rows, "Roughness"),
        "the mesh's own values are not offered beside a material");

  engine::runtime::set_editor_asset_service(nullptr);
  static_cast<void>(std::remove(kOsPath));
  engine::core::shutdown_vfs();
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_cvars()) {
    return 96;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0F, 960.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  engine::editor::register_editor_theme();
  engine::editor::paint_editor_theme();

  check_default_material_rows();
  check_referenced_material_rows();

  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_mesh_material");
}
