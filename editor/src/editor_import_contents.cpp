// Implements the import inspector's Contents section and import_contents,
// declared in editor_import_contents.h.

#include "editor_import_contents.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "editor_facet_controls.h"
#include "engine/content/cook_contract.h"
#include "engine/core/console.h"
#include "engine/runtime/editor_asset_service.h"
#include "imgui.h"

namespace engine::editor {

namespace {

struct ContentsCache final {
  std::unique_ptr<content::SourceContents> record{};
  char path[content::kSourceContentsPathBytes] = {};
  bool valid = false;
};

ContentsCache g_cache{};

/// What to say for a source with no listing, or nullptr for a Valid one.
const char *state_note(content::SourceContents::State state) noexcept {
  switch (state) {
  case content::SourceContents::State::Missing:
    return "Not cooked yet, so nothing is recorded about what it holds.";
  case content::SourceContents::State::Unreadable:
    return "Its cook's record (.cookmeta) could not be read.";
  case content::SourceContents::State::Malformed:
    return "Its cook's record (.cookmeta) is malformed; reimport it.";
  case content::SourceContents::State::NotRecorded:
    return "No contents recorded: a source with one primitive has none to "
           "list, and one with more lists them once it is reimported.";
  case content::SourceContents::State::Valid:
    return nullptr;
  }
  return nullptr;
}

/// Writes one entry as a line of text.
void format_entry(const content::SourceContentsEntry &entry, char *out,
                  std::size_t capacity) noexcept {
  std::snprintf(out, capacity, "mesh %u '%s' primitive %u (material '%s'): %s%s",
                static_cast<unsigned>(entry.mesh), entry.meshName,
                static_cast<unsigned>(entry.primitive), entry.material,
                (entry.output[0] != '\0') ? entry.output : "not imported: ",
                (entry.output[0] != '\0') ? "" : entry.notImported);
}

constexpr core::ConsoleArg kContentsArgs[] = {
    {"path", core::ConsoleValueType::String, true,
     "The model source's path in the project, such as assets/hero.gltf",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kContentsSpec{
    "import_contents",
    "Print what a model source holds and what its cook made of each "
    "primitive",
    kContentsArgs,
    1U,
    core::ConsoleValueType::Integer,
    "How many primitives it listed",
    false};

void import_contents_command(const char *const *args, int,
                             void *) noexcept {
  // The containment a cook stamp's paths meet: relative, inside the
  // project, with no "." or ".." segment.
  if (!content::cook_stamp_path_is_contained(args[1])) {
    core::console_fail("import_contents: the path must stay inside the "
                       "project");
    return;
  }
  const content::SourceContents *record = source_contents_for_asset(args[1]);
  const char *note =
      (record != nullptr) ? state_note(record->state) : "out of memory";
  if ((record == nullptr) ||
      ((note != nullptr) &&
       (record->state != content::SourceContents::State::NotRecorded))) {
    char reason[256] = {};
    std::snprintf(reason, sizeof(reason), "import_contents: %s", note);
    core::console_fail(reason);
    return;
  }
  if (note != nullptr) {
    core::console_print(note);
  }
  char line[2 * content::kSourceContentsPathBytes] = {};
  for (std::uint32_t index = 0U; index < record->count; ++index) {
    format_entry(record->entries[index], line, sizeof(line));
    core::console_print(line);
  }
  if (record->omitted > 0U) {
    std::snprintf(line, sizeof(line), "... and %u more primitives",
                  static_cast<unsigned>(record->omitted));
    core::console_print(line);
  }
  if (record->modelPrefab[0] != '\0') {
    std::snprintf(line, sizeof(line), "model prefab: %s", record->modelPrefab);
    core::console_print(line);
  }
  core::console_return_integer(static_cast<std::int64_t>(record->count));
}

} // namespace

const content::SourceContents *
source_contents_for_asset(const char *sourcePath) noexcept {
  if ((sourcePath == nullptr) || (sourcePath[0] == '\0')) {
    return nullptr;
  }
  if (g_cache.record == nullptr) {
    g_cache.record.reset(new (std::nothrow) content::SourceContents());
    g_cache.valid = false;
  }
  if (g_cache.record == nullptr) {
    return nullptr;
  }
  if (!g_cache.valid || (std::strcmp(g_cache.path, sourcePath) != 0)) {
    static_cast<void>(
        runtime::editor_source_contents(sourcePath, g_cache.record.get()));
    std::snprintf(g_cache.path, sizeof(g_cache.path), "%s", sourcePath);
    // A path too long to remember is read again next time, never matched
    // against a cut one.
    g_cache.valid = std::strlen(sourcePath) < sizeof(g_cache.path);
  }
  return g_cache.record.get();
}

void invalidate_source_contents_cache() noexcept { g_cache.valid = false; }

void draw_source_contents(const char *sourcePath) noexcept {
  const content::SourceContents *record = source_contents_for_asset(sourcePath);
  if ((record == nullptr) || !section_header("Contents", Symbol::Scene)) {
    return;
  }
  const char *note = state_note(record->state);
  if (note != nullptr) {
    ImGui::TextWrapped("%s", note);
    return;
  }
  char line[2 * content::kSourceContentsPathBytes] = {};
  for (std::uint32_t index = 0U; index < record->count; ++index) {
    const content::SourceContentsEntry &entry = record->entries[index];
    format_entry(entry, line, sizeof(line));
    if (entry.output[0] != '\0') {
      ImGui::TextWrapped("%s", line);
    } else {
      ImGui::TextDisabled("%s", line);
    }
  }
  if (record->omitted > 0U) {
    ImGui::TextDisabled("... and %u more primitives",
                        static_cast<unsigned>(record->omitted));
  }
  if (record->modelPrefab[0] != '\0') {
    ImGui::Text("Model prefab: %s", record->modelPrefab);
  }
}

bool register_import_contents_command() noexcept {
  return core::console_register(kContentsSpec, &import_contents_command,
                                nullptr);
}

} // namespace engine::editor
