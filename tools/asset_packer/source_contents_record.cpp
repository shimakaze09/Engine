// Implements the packer's recorded source contents declared in
// source_contents_record.h.

#include "source_contents_record.h"

#include <cstdint>
#include <filesystem>
#include <utility>

#include "engine/content/source_contents.h"

namespace engine::tools {

namespace {

const char *name_or_empty(const char *name) noexcept {
  return (name != nullptr) ? name : "";
}

SourceContentsRecord::Entry *find_entry(SourceContentsRecord *record,
                                        std::size_t mesh,
                                        std::size_t primitive) noexcept {
  for (SourceContentsRecord::Entry &entry : record->entries) {
    if ((entry.mesh == mesh) && (entry.primitive == primitive)) {
      return &entry;
    }
  }
  return nullptr;
}

} // namespace

SourceContentsRecord begin_source_contents(const cgltf_data &data) {
  SourceContentsRecord record{};
  for (cgltf_size m = 0U; m < data.meshes_count; ++m) {
    const cgltf_mesh &mesh = data.meshes[m];
    for (cgltf_size p = 0U; p < mesh.primitives_count; ++p) {
      if (record.entries.size() == content::kMaxSourceContentsEntries) {
        ++record.omitted;
        continue;
      }
      const cgltf_material *material = mesh.primitives[p].material;
      SourceContentsRecord::Entry entry{};
      entry.mesh = static_cast<std::size_t>(m);
      entry.primitive = static_cast<std::size_t>(p);
      entry.meshName = name_or_empty(mesh.name);
      entry.material =
          name_or_empty((material != nullptr) ? material->name : nullptr);
      entry.notImported = "not selected, and Import All Primitives is off";
      record.entries.push_back(std::move(entry));
    }
  }
  return record;
}

void mark_cooked(SourceContentsRecord *record, std::size_t mesh,
                 std::size_t primitive, const std::string &outputPath) {
  SourceContentsRecord::Entry *entry = find_entry(record, mesh, primitive);
  if (entry != nullptr) {
    entry->output = std::filesystem::path(outputPath).filename().generic_string();
    entry->notImported.clear();
  }
}

void mark_not_imported(SourceContentsRecord *record, std::size_t mesh,
                       std::size_t primitive, const char *reason) {
  SourceContentsRecord::Entry *entry = find_entry(record, mesh, primitive);
  if (entry != nullptr) {
    entry->output.clear();
    entry->notImported = reason;
  }
}

void write_source_contents(core::JsonWriter &writer,
                           const SourceContentsRecord &record) {
  writer.begin_array(content::kSourceContentsKey);
  for (const SourceContentsRecord::Entry &entry : record.entries) {
    writer.begin_object();
    writer.write_uint(content::kSourceEntryMeshKey,
                      static_cast<std::uint32_t>(entry.mesh));
    writer.write_string(content::kSourceEntryMeshNameKey,
                        entry.meshName.c_str());
    writer.write_uint(content::kSourceEntryPrimitiveKey,
                      static_cast<std::uint32_t>(entry.primitive));
    writer.write_string(content::kSourceEntryMaterialKey,
                        entry.material.c_str());
    if (!entry.output.empty()) {
      writer.write_string(content::kSourceEntryOutputKey, entry.output.c_str());
    } else {
      writer.write_string(content::kSourceEntryNotImportedKey,
                          entry.notImported.c_str());
    }
    writer.end_object();
  }
  writer.end_array();
  if (record.omitted > 0U) {
    writer.write_uint(content::kSourceContentsOmittedKey,
                      static_cast<std::uint32_t>(record.omitted));
  }
  if (!record.modelPrefab.empty()) {
    writer.write_string(content::kModelPrefabKey, record.modelPrefab.c_str());
  }
}

} // namespace engine::tools
