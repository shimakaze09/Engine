// Verifies a material's authored program (#644): the "program" key names
// a catalogued surface and records it as a dependency; a reference that
// is not a surface, or names nothing, refuses the load, as does null in a
// material with no parent; a child inherits its parent's program and null
// clears it; a save writes the key only where a program is set, and null
// where a child clears it; resolve_material_programs gives each material
// the id the acquire callback claims, asks once per material until one is
// claimed, and asks again after a reload; recheck_material_programs asks
// again for every material holding an id, and only for those, so the
// backend can load one whose surface has since cooked; a live edit keeps
// the program's
// catalog edge and its registered id, and one that changes the program
// moves the edge and clears the id; and the draw key carries the program
// a material draws through.

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/content/asset_catalog.h"
#include "engine/core/vfs.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/material_inheritance.h"
#include "engine/renderer/material_loader.h"
#include "engine/renderer/material_writer.h"

#include "../material_ref_fixture.h"

namespace {

using engine::content::AssetId;
using engine::renderer::AcquiredProgram;
using engine::renderer::AssetDatabase;

engine::content::AssetCatalog *g_catalog = nullptr;

constexpr const char *kSurfacePath = "mat/material_program_toon.surface";
constexpr const char *kOtherSurfacePath = "mat/material_program_ink.surface";
constexpr const char *kTexturePath = "mat/material_program_albedo.png";
constexpr const char *kParentOs = "material_program_parent.json";
constexpr const char *kChildOs = "material_program_child.json";
constexpr const char *kSavedOs = "material_program_saved.json";
constexpr const char *kParentPath = "mat/material_program_parent.json";
constexpr const char *kChildPath = "mat/material_program_child.json";
constexpr const char *kSavedPath = "mat/material_program_saved.json";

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
  const std::size_t size = std::strlen(text);
  const std::size_t written = std::fwrite(text, 1U, size, file);
  std::fclose(file);
  return written == size;
}

/// The file's text, or empty; at most 1 KiB.
struct FileText final {
  char text[1024] = {};
};

FileText read_file(const char *path) noexcept {
  FileText out{};
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file != nullptr) {
    const std::size_t read =
        std::fread(out.text, 1U, sizeof(out.text) - 1U, file);
    out.text[read] = '\0';
    std::fclose(file);
  }
  return out;
}

void remove_files() noexcept {
  for (const char *path : {kParentOs, kChildOs, kSavedOs}) {
    static_cast<void>(std::remove(path));
  }
}

/// A document naming `program` as raw JSON text (a quoted ref, null), or
/// none when null.
bool write_material(const char *osPath, const char *parentRef,
                    const char *program) noexcept {
  char json[384] = {};
  char parent[96] = {};
  char programField[96] = {};
  if (parentRef != nullptr) {
    std::snprintf(parent, sizeof(parent), ",\"parent\":\"%s\"", parentRef);
  }
  if (program != nullptr) {
    std::snprintf(programField, sizeof(programField), ",\"program\":%s",
                  program);
  }
  std::snprintf(json, sizeof(json),
                "{\"version\":4,\"shadingModel\":\"toon\"%s%s}", parent,
                programField);
  return write_file(osPath, json);
}

/// `ref` as a JSON string.
struct Quoted final {
  char text[64] = {};
};
Quoted quoted(const engine::tests::MaterialRefText &ref) noexcept {
  Quoted out{};
  std::snprintf(out.text, sizeof(out.text), "\"%s\"", ref.text);
  return out;
}

const engine::renderer::Material *params_of(const AssetDatabase *database,
                                            AssetId id) noexcept {
  return engine::renderer::find_material_params(database, id);
}

bool depends_on(AssetId material, AssetId dependency) noexcept {
  AssetId deps[engine::content::AssetMetadata::kMaxDependencies] = {};
  const std::size_t count = engine::content::get_dependencies(
      g_catalog, material, deps,
      engine::content::AssetMetadata::kMaxDependencies);
  for (std::size_t i = 0U; i < count; ++i) {
    if (deps[i] == dependency) {
      return true;
    }
  }
  return false;
}

/// EXPECTATION: "program" names a surface by its identity, resolves to
/// the surface's id with a catalog edge to it, and a reference that is
/// not a catalogued surface, or null in a root material, refuses the load
/// rather than drawing the material as if it named nothing.
int check_reads(AssetDatabase *database) noexcept {
  const auto surface = engine::tests::catalog_material_asset(
      g_catalog, kSurfacePath, engine::content::AssetTypeTag::Surface);
  const auto texture = engine::tests::catalog_texture(g_catalog, kTexturePath);
  const AssetId surfaceId =
      engine::content::make_asset_id_from_path(kSurfacePath);
  if (!write_material(kParentOs, nullptr, quoted(surface).text)) {
    return 10;
  }
  const auto loaded =
      engine::renderer::load_material_asset(database, g_catalog, kParentPath);
  if (!loaded.has_value()) {
    return 11;
  }
  const engine::renderer::Material *params = params_of(database, *loaded);
  if ((params == nullptr) || (params->program != surfaceId) ||
      (params->authoredProgram != 0U) || !depends_on(*loaded, surfaceId)) {
    return 12;
  }
  const Quoted textureProgram = quoted(texture);
  const struct {
    const char *program;
    int code;
  } refused[] = {{textureProgram.text, 13},
                 {"\"7d3c9b2a-1e4f-4a6b-8c0d-2e4f6a8b0c1d\"", 14},
                 {"null", 15},
                 {"3", 16}};
  for (const auto &row : refused) {
    if (!write_material(kChildOs, nullptr, row.program) ||
        engine::renderer::load_material_asset(database, g_catalog, kChildPath)
            .has_value()) {
      return row.code;
    }
  }
  return 0;
}

/// EXPECTATION: a child that does not name a program draws through its
/// parent's, follows a reload of the parent to a new surface, and null in
/// the child clears the parent's.
int check_inheritance(AssetDatabase *database) noexcept {
  const auto surface = engine::tests::catalog_material_asset(
      g_catalog, kSurfacePath, engine::content::AssetTypeTag::Surface);
  const auto other = engine::tests::catalog_material_asset(
      g_catalog, kOtherSurfacePath, engine::content::AssetTypeTag::Surface);
  const auto parentRef =
      engine::tests::catalog_material(g_catalog, kParentPath);
  if (!write_material(kParentOs, nullptr, quoted(surface).text) ||
      !write_material(kChildOs, parentRef.text, nullptr)) {
    return 20;
  }
  const auto parent =
      engine::renderer::load_material_asset(database, g_catalog, kParentPath);
  const auto child =
      engine::renderer::load_material_asset(database, g_catalog, kChildPath);
  if (!parent.has_value() || !child.has_value()) {
    return 21;
  }
  const AssetId surfaceId =
      engine::content::make_asset_id_from_path(kSurfacePath);
  const AssetId otherId =
      engine::content::make_asset_id_from_path(kOtherSurfacePath);
  if (params_of(database, *child)->program != surfaceId) {
    return 22;
  }
  if (!write_material(kParentOs, nullptr, quoted(other).text) ||
      !engine::renderer::reload_material_asset(database, g_catalog, kParentPath)
           .has_value() ||
      (params_of(database, *child)->program != otherId)) {
    return 23;
  }
  if (!write_material(kChildOs, parentRef.text, "null") ||
      !engine::renderer::reload_material_asset(database, g_catalog, kChildPath)
           .has_value() ||
      (params_of(database, *child)->program != 0U)) {
    return 24;
  }
  return 0;
}

/// EXPECTATION: a save writes "program" as the surface's identity where
/// one is set and no key where none is, so a preset-shaded material's
/// document is as it was; a child clearing its parent's program writes
/// null, which loads back as cleared.
int check_saves(AssetDatabase *database) noexcept {
  const auto surface = engine::tests::catalog_material_asset(
      g_catalog, kSurfacePath, engine::content::AssetTypeTag::Surface);
  engine::renderer::Material params{};
  params.program = engine::content::make_asset_id_from_path(kSurfacePath);
  params.authoredProgram = 9U;
  const engine::renderer::MaterialTextureSlots slots{};
  if (!engine::renderer::save_material_asset(g_catalog, kSavedPath, params,
                                             slots, {})) {
    return 30;
  }
  char expected[96] = {};
  std::snprintf(expected, sizeof(expected), "\"program\": \"%s\"",
                surface.text);
  if (std::strstr(read_file(kSavedOs).text, expected) == nullptr) {
    return 31;
  }
  params.program = 0U;
  if (!engine::renderer::save_material_asset(g_catalog, kSavedPath, params,
                                             slots, {}) ||
      (std::strstr(read_file(kSavedOs).text, "program") != nullptr)) {
    return 32;
  }
  const engine::renderer::MaterialParent parent{
      kParentPath, engine::renderer::material_field::kProgram};
  if ((engine::tests::catalog_material(g_catalog, kParentPath).text[0] ==
       '\0') ||
      !write_material(kParentOs, nullptr, quoted(surface).text) ||
      !engine::renderer::load_material_asset(database, g_catalog, kParentPath)
           .has_value() ||
      !engine::renderer::save_material_asset(g_catalog, kSavedPath, params,
                                             slots, parent) ||
      (std::strstr(read_file(kSavedOs).text, "\"program\": null") == nullptr)) {
    return 33;
  }
  const auto saved =
      engine::renderer::load_material_asset(database, g_catalog, kSavedPath);
  if (!saved.has_value() || (params_of(database, *saved)->program != 0U)) {
    return 34;
  }
  return 0;
}

/// What the fake acquire answers, and how often it was asked.
struct FakeBackend final {
  AcquiredProgram answer{};
  int calls = 0;
  AssetId lastSurface = 0U;
};

AcquiredProgram fake_acquire(AssetId surface, const char *surfacePath,
                             void *userData) noexcept {
  auto *backend = static_cast<FakeBackend *>(userData);
  ++backend->calls;
  backend->lastSurface =
      (std::strcmp(surfacePath, kSurfacePath) == 0) ? surface : 0U;
  return backend->answer;
}

/// EXPECTATION: a material naming a surface gets the id the backend
/// claims for it, asked once; a material naming none is never asked
/// about; no claimed id leaves the material to its preset and asks again;
/// a claimed id whose program did not load is kept; and a reload clears
/// the id, so the next resolve asks again.
int check_resolve(AssetDatabase *database) noexcept {
  const auto surface = engine::tests::catalog_material_asset(
      g_catalog, kSurfacePath, engine::content::AssetTypeTag::Surface);
  if (!write_material(kParentOs, nullptr, quoted(surface).text) ||
      !write_material(kChildOs, nullptr, nullptr)) {
    return 40;
  }
  const auto named =
      engine::renderer::load_material_asset(database, g_catalog, kParentPath);
  const auto plain =
      engine::renderer::load_material_asset(database, g_catalog, kChildPath);
  if (!named.has_value() || !plain.has_value()) {
    return 41;
  }
  FakeBackend backend{};
  if ((engine::renderer::resolve_material_programs(
           database, g_catalog, &fake_acquire, &backend) != 0U) ||
      (backend.calls != 1) ||
      (backend.lastSurface !=
       engine::content::make_asset_id_from_path(kSurfacePath)) ||
      (params_of(database, *named)->authoredProgram != 0U)) {
    return 42;
  }
  backend.answer = AcquiredProgram{7U, false};
  if ((engine::renderer::resolve_material_programs(
           database, g_catalog, &fake_acquire, &backend) != 1U) ||
      (backend.calls != 2) ||
      (params_of(database, *named)->authoredProgram != 7U) ||
      (params_of(database, *plain)->authoredProgram != 0U)) {
    return 43;
  }
  if ((engine::renderer::resolve_material_programs(
           database, g_catalog, &fake_acquire, &backend) != 0U) ||
      (backend.calls != 2)) {
    return 44;
  }
  if (!engine::renderer::reload_material_asset(database, g_catalog, kParentPath)
           .has_value() ||
      (params_of(database, *named)->authoredProgram != 0U)) {
    return 45;
  }
  backend.answer = AcquiredProgram{8U, true};
  if ((engine::renderer::resolve_material_programs(
           database, g_catalog, &fake_acquire, &backend) != 1U) ||
      (params_of(database, *named)->authoredProgram != 8U)) {
    return 46;
  }
  return 0;
}

/// EXPECTATION: the hot reload's recheck asks the backend again for every
/// material that holds a program id -- whatever it answered before --
/// and for no other, and counts the programs it reports loaded.
int check_recheck(AssetDatabase *database) noexcept {
  const auto surface = engine::tests::catalog_material_asset(
      g_catalog, kSurfacePath, engine::content::AssetTypeTag::Surface);
  if (!write_material(kParentOs, nullptr, quoted(surface).text) ||
      !write_material(kChildOs, nullptr, nullptr)) {
    return 70;
  }
  const auto named =
      engine::renderer::load_material_asset(database, g_catalog, kParentPath);
  const auto plain =
      engine::renderer::load_material_asset(database, g_catalog, kChildPath);
  FakeBackend backend{};
  if (!named.has_value() || !plain.has_value() ||
      (engine::renderer::recheck_material_programs(
           database, g_catalog, &fake_acquire, &backend) != 0U) ||
      (backend.calls != 0)) {
    return 71; // a material with no id yet is resolve's, not the recheck's
  }
  backend.answer = AcquiredProgram{7U, false};
  if (engine::renderer::resolve_material_programs(
          database, g_catalog, &fake_acquire, &backend) != 1U) {
    return 72;
  }
  backend.answer = AcquiredProgram{7U, true};
  if ((engine::renderer::recheck_material_programs(
           database, g_catalog, &fake_acquire, &backend) != 1U) ||
      (backend.calls != 2) ||
      (params_of(database, *named)->authoredProgram != 7U)) {
    return 73;
  }
  return 0;
}

/// EXPECTATION: an editor edit of another field keeps the material's edge
/// to its surface and the id its program is registered under, whatever
/// id the editor's copy of the record holds; an edit to another surface
/// moves the edge and clears the id, so the next resolve claims the new
/// program's.
int check_live_edit(AssetDatabase *database) noexcept {
  const auto surface = engine::tests::catalog_material_asset(
      g_catalog, kSurfacePath, engine::content::AssetTypeTag::Surface);
  static_cast<void>(engine::tests::catalog_material_asset(
      g_catalog, kOtherSurfacePath, engine::content::AssetTypeTag::Surface));
  if (!write_material(kParentOs, nullptr, quoted(surface).text)) {
    return 60;
  }
  const auto id =
      engine::renderer::load_material_asset(database, g_catalog, kParentPath);
  FakeBackend backend{AcquiredProgram{7U, true}, 0, 0U};
  if (!id.has_value() ||
      (engine::renderer::resolve_material_programs(
           database, g_catalog, &fake_acquire, &backend) != 1U)) {
    return 61;
  }
  const AssetId surfaceId =
      engine::content::make_asset_id_from_path(kSurfacePath);
  const AssetId otherId =
      engine::content::make_asset_id_from_path(kOtherSurfacePath);
  engine::renderer::Material params = *params_of(database, *id);
  params.albedo = engine::math::Vec3(0.2F, 0.4F, 0.6F);
  params.authoredProgram = 0U;
  const engine::renderer::MaterialTextureSlots slots{};
  if (!engine::renderer::edit_material_asset(database, g_catalog, *id, params,
                                             slots) ||
      !depends_on(*id, surfaceId) ||
      (params_of(database, *id)->authoredProgram != 7U)) {
    return 62;
  }
  params.program = otherId;
  params.authoredProgram = 7U;
  if (!engine::renderer::edit_material_asset(database, g_catalog, *id, params,
                                             slots) ||
      depends_on(*id, surfaceId) || !depends_on(*id, otherId) ||
      (params_of(database, *id)->authoredProgram != 0U)) {
    return 63;
  }
  return 0;
}

/// EXPECTATION: a material draws through its authored program once one
/// is registered and its preset's until then, and the draw key carries
/// that id whole.
int check_program_id() noexcept {
  engine::renderer::Material material{};
  material.shadingModel = engine::renderer::ShadingModel::Toon;
  if (engine::renderer::material_program_id(material) !=
      engine::renderer::shading_program_id(
          engine::renderer::ShadingModel::Toon)) {
    return 50;
  }
  for (const std::uint8_t id : {std::uint8_t{3U}, std::uint8_t{127U}}) {
    material.authoredProgram = id;
    const engine::renderer::DrawKey key{
        engine::renderer::draw_key_shading_program_bits(
            engine::renderer::material_program_id(material))};
    if (engine::renderer::draw_key_shading_model(key) != id) {
      return 51;
    }
  }
  return 0;
}

using Check = int (*)(AssetDatabase *) noexcept;

} // namespace

int main() {
  std::unique_ptr<engine::content::AssetCatalog> catalogOwner(
      new (std::nothrow) engine::content::AssetCatalog());
  if (catalogOwner == nullptr) {
    return 1;
  }
  g_catalog = catalogOwner.get();
  if (!engine::core::initialize_vfs()) {
    return 2;
  }
  if (!engine::core::mount("mat", ".")) {
    engine::core::shutdown_vfs();
    return 3;
  }

  int result = check_program_id();
  for (const Check check : {&check_reads, &check_inheritance, &check_saves,
                            &check_resolve, &check_live_edit, &check_recheck}) {
    if (result != 0) {
      break;
    }
    std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
    engine::content::clear_asset_catalog(g_catalog);
    result = (database == nullptr) ? 4 : check(database.get());
    remove_files();
  }

  engine::core::shutdown_vfs();
  if (result != 0) {
    std::fprintf(stderr, "material_program_test failed: %d\n", result);
    return result;
  }
  std::printf("material_program_test: all tests passed\n");
  return 0;
}
