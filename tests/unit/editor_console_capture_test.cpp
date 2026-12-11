// Verifies the editor Console's log capture, filtering, duplicate collapse,
// bounded overflow, the per-level line counts the Log's level filter shows,
// and source/entity navigation metadata (issue #155).
// Exercises the production path: real core::log_message and
// core::log_diagnostic calls through the registered sink, not a copied
// capture model; navigation comes from the record's fields, never from
// the message text.

#include "../asset_root.h"
#include "../test_harness.h"
#include "editor_console_capture.h"
#include "editor_session.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/texture_loader.h"
#include "engine/runtime/world.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <system_error>
#include <thread>
#include <vector>

namespace {

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

using engine::core::LogLevel;
using engine::core::log_message;
using namespace engine::editor;

/// EXPECTATION: a log_message call is captured with the right level,
/// channel, message, and engine/script category classification.
void check_basic_ingest_and_category() noexcept {
  console_capture_clear();

  log_message(LogLevel::Warning, "physics", "blocked body warning");
  log_message(LogLevel::Error, "scripting", "lua error: boom");

  check(console_capture_entry_count() == 2U, "two entries captured");

  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry), "get entry 0");
  check(entry.level == LogLevel::Warning, "entry 0 level");
  check(std::strcmp(entry.channel, "physics") == 0, "entry 0 channel");
  check(std::strcmp(entry.message, "blocked body warning") == 0,
       "entry 0 message");
  check(entry.category == ConsoleSourceCategory::Engine,
       "physics channel classified as Engine");

  check(console_capture_get_entry(1U, &entry), "get entry 1");
  check(entry.category == ConsoleSourceCategory::Script,
       "scripting channel classified as Script");
}

/// EXPECTATION: identical adjacent (level, channel, message) events collapse
/// into one entry with a growing repeat count; a different message in
/// between breaks the collapse run.
void check_duplicate_collapse() noexcept {
  console_capture_clear();

  log_message(LogLevel::Error, "jobs", "worker stall");
  log_message(LogLevel::Error, "jobs", "worker stall");
  log_message(LogLevel::Error, "jobs", "worker stall");
  log_message(LogLevel::Error, "jobs", "different message");
  log_message(LogLevel::Error, "jobs", "worker stall");

  check(console_capture_entry_count() == 3U,
       "three runs after collapsing adjacent repeats");
  check(console_capture_total_ingested() == 5U,
       "total ingested counts every log_message call, pre-collapse");

  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry), "get collapsed run");
  check(entry.repeatCount == 3U, "first run collapsed to repeatCount 3");
  check(console_capture_get_entry(1U, &entry), "get interrupting entry");
  check(entry.repeatCount == 1U, "interrupting message not collapsed");
  check(console_capture_get_entry(2U, &entry), "get final run");
  check(entry.repeatCount == 1U, "post-interrupt repeat starts a new run");
}

/// EXPECTATION: the collapsed view groups every identical line wherever
/// it falls, first-seen order, as Unity's Console Collapse does: A B A B
/// C A is three rows (A x3, B x2, C x1), a back-to-back repeat adds its
/// count, and the same text at another level or channel is its own row.
void check_collapse_groups_interleaved_lines() noexcept {
  console_capture_clear();
  log_message(LogLevel::Warning, "scripting", "line A");
  log_message(LogLevel::Warning, "scripting", "line B");
  log_message(LogLevel::Warning, "scripting", "line A");
  log_message(LogLevel::Warning, "scripting", "line A"); // back to back
  log_message(LogLevel::Warning, "scripting", "line B");
  log_message(LogLevel::Warning, "scripting", "line C");
  log_message(LogLevel::Error, "scripting", "line A"); // another level
  log_message(LogLevel::Warning, "physics", "line A"); // another channel
  log_message(LogLevel::Warning, "scripting", "line A");

  static ConsoleCollapser collapser{};
  collapser.clear();
  for (std::size_t i = 0U; i < console_capture_entry_count(); ++i) {
    ConsoleEntry entry{};
    if (console_capture_get_entry(i, &entry)) {
      collapser.add(entry, i);
    }
  }
  check(collapser.size() == 5U,
        "A, B, C, and A at another level and channel are five rows");
  check((collapser.total(0U) == 4U) && (collapser.first_index(0U) == 0U),
        "A counts every occurrence, the back-to-back repeat included, and "
        "sits where it first appeared");
  check((collapser.total(1U) == 2U) && (collapser.first_index(1U) == 1U),
        "B's two interleaved lines fold into one row");
  check(collapser.total(2U) == 1U, "C appears once");
  check((collapser.total(3U) == 1U) && (collapser.total(4U) == 1U),
        "the same text at another level or channel is its own row");

  collapser.clear();
  check(collapser.size() == 0U, "clear forgets every group");
}

/// EXPECTATION: the ring never exceeds kMaxConsoleEntries; once full, the
/// oldest entry is dropped to admit the newest (explicit drop policy).
void check_bounded_overflow() noexcept {
  console_capture_clear();

  const std::size_t total = kMaxConsoleEntries + 50U;
  for (std::size_t i = 0U; i < total; ++i) {
    char message[64] = {};
    std::snprintf(message, sizeof(message), "overflow probe %zu", i);
    log_message(LogLevel::Info, "assets", message);
  }

  check(console_capture_entry_count() == kMaxConsoleEntries,
       "ring never grows past its fixed capacity");
  check(console_capture_total_ingested() == total,
       "total ingested still counts every call even past capacity");

  ConsoleEntry oldest{};
  check(console_capture_get_entry(0U, &oldest), "get oldest retained entry");
  char expectedOldest[64] = {};
  std::snprintf(expectedOldest, sizeof(expectedOldest), "overflow probe %zu",
               total - kMaxConsoleEntries);
  check(std::strcmp(oldest.message, expectedOldest) == 0,
       "oldest surviving entry is the first one not dropped");
}

/// The level counts hold every line the ring keeps, a collapsed line's
/// repeats each counted, drop what the ring drops, and clear with it.
void check_level_counts() noexcept {
  console_capture_clear();
  log_message(LogLevel::Warning, "assets", "same warning");
  log_message(LogLevel::Warning, "assets", "same warning");
  log_message(LogLevel::Warning, "assets", "another warning");
  log_message(LogLevel::Error, "script", "an error");
  check((console_capture_level_count(LogLevel::Warning) == 3U) &&
            (console_capture_level_count(LogLevel::Error) == 1U) &&
            (console_capture_level_count(LogLevel::Info) == 0U),
        "each level counts its lines, a repeat included");

  // Filling the ring with Info pushes the four out, and their counts go.
  for (std::size_t i = 0U; i < kMaxConsoleEntries; ++i) {
    char message[64] = {};
    std::snprintf(message, sizeof(message), "count probe %zu", i);
    log_message(LogLevel::Info, "assets", message);
  }
  check((console_capture_level_count(LogLevel::Warning) == 0U) &&
            (console_capture_level_count(LogLevel::Error) == 0U) &&
            (console_capture_level_count(LogLevel::Info) ==
             kMaxConsoleEntries),
        "a line the ring drops leaves its level's count");
  console_capture_clear();
  check(console_capture_level_count(LogLevel::Info) == 0U,
        "clearing the log clears the counts");
}

/// EXPECTATION: severity, channel, search-text, and session-scope filters
/// each narrow the visible set independently and in combination.
void check_filtering() noexcept {
  console_capture_clear();

  log_message(LogLevel::Info, "assets", "loaded prop pack");
  log_message(LogLevel::Warning, "shader", "shader compile warning: unused");
  console_capture_begin_session();
  log_message(LogLevel::Error, "scripting", "lua error: nil index");

  ConsoleEntry entries[3] = {};
  for (std::size_t i = 0U; i < 3U; ++i) {
    check(console_capture_get_entry(i, &entries[i]), "fetch filter fixture");
  }

  ConsoleFilter severityOnly{};
  severityOnly.showTrace = severityOnly.showInfo = false;
  check(!console_filter_matches(severityOnly, entries[0]),
       "Info hidden when showInfo is false");
  check(console_filter_matches(severityOnly, entries[1]),
       "Warning still shown");

  ConsoleFilter channelOnly{};
  std::snprintf(channelOnly.channelFilter, sizeof(channelOnly.channelFilter),
               "%s", "shader");
  check(!console_filter_matches(channelOnly, entries[0]),
       "non-matching channel filtered out");
  check(console_filter_matches(channelOnly, entries[1]),
       "matching channel passes");

  ConsoleFilter searchOnly{};
  std::snprintf(searchOnly.searchText, sizeof(searchOnly.searchText), "%s",
               "NIL INDEX");
  check(!console_filter_matches(searchOnly, entries[1]),
       "search text is case-insensitive and must actually match");
  check(console_filter_matches(searchOnly, entries[2]),
       "search text matches message substring case-insensitively");

  ConsoleFilter sessionOnly{};
  sessionOnly.sessionOnly = true;
  check(!console_filter_matches(sessionOnly, entries[0]),
       "entry before begin_session excluded");
  check(!console_filter_matches(sessionOnly, entries[1]),
       "entry before begin_session excluded (2)");
  check(console_filter_matches(sessionOnly, entries[2]),
       "entry after begin_session included");
}

/// EXPECTATION: the default filter hides Trace, the engine's periodic
/// diagnostics, and shows every other severity; the entry is still
/// captured, so ticking Trace shows it.
void check_default_filter_hides_trace() noexcept {
  console_capture_clear();
  log_message(LogLevel::Trace, "slice", "frame=60 alive=3");
  log_message(LogLevel::Info, "scripting", "player spawned");
  log_message(LogLevel::Warning, "audio", "voice pool exhausted");
  log_message(LogLevel::Error, "scripting", "lua error: nil index");

  check(console_capture_entry_count() == 4U, "every severity is captured");
  const ConsoleFilter defaults{};
  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry) &&
            (entry.level == LogLevel::Trace) &&
            !console_filter_matches(defaults, entry),
        "the default filter hides a Trace entry");
  for (std::size_t i = 1U; i < 4U; ++i) {
    check(console_capture_get_entry(i, &entry) &&
              console_filter_matches(defaults, entry),
          "the default filter shows Info, Warning and Error");
  }
  ConsoleFilter withTrace{};
  withTrace.showTrace = true;
  check(console_capture_get_entry(0U, &entry) &&
            console_filter_matches(withTrace, entry),
        "ticking Trace shows the captured Trace entry");
}

/// EXPECTATION: the menu-bar status says nothing while no warning or
/// error is unseen, names each nonzero count with its plural, and refuses
/// rather than truncates a buffer too small for it.
void check_console_status_text() noexcept {
  char status[64] = "stale";
  check(!format_console_status(0U, 0U, status, sizeof(status)) &&
            (status[0] == '\0'),
        "nothing unseen shows nothing");
  check(format_console_status(1U, 0U, status, sizeof(status)) &&
            (std::strcmp(status, "1 error") == 0),
        "one error");
  check(format_console_status(0U, 3U, status, sizeof(status)) &&
            (std::strcmp(status, "3 warnings") == 0),
        "warnings alone");
  check(format_console_status(2U, 1U, status, sizeof(status)) &&
            (std::strcmp(status, "2 errors, 1 warning") == 0),
        "errors then warnings");
  char tiny[8] = "stale";
  check(!format_console_status(2U, 1U, tiny, sizeof(tiny)) &&
            (tiny[0] == '\0'),
        "a status that does not fit is refused, not truncated");
}

/// EXPECTATION: a diagnostic record carrying a path and a line (what
/// binding_util's log_lua_error emits) yields ScriptLocation navigation
/// metadata with that path and 1-based line; a plain log line with the
/// same text yields none, because the console no longer parses text.
void check_script_location_navigation() noexcept {
  console_capture_clear();

  constexpr const char *kText =
      "lua error (on_tick): assets/scripts/island_player.lua:42: "
      "attempt to index nil value (local 'x')\nstack traceback:\n\t"
      "[C]: in ?";
  engine::core::Diagnostic record =
      engine::core::make_diagnostic(LogLevel::Error, "scripting", kText);
  engine::core::diagnostic_set_path(&record,
                                    "assets/scripts/island_player.lua");
  record.line = 42;
  engine::core::log_diagnostic(record);
  // A different text, or the capture would collapse it into the entry above.
  log_message(LogLevel::Error, "scripting",
              "lua error (on_tick): assets/scripts/island_player.lua:42: "
              "attempt to index nil value (local 'y')");

  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry), "get lua error entry");
  check(entry.referenceKind == ConsoleReferenceKind::ScriptLocation,
       "a record with a path and line is a script location");
  check(std::strcmp(entry.referencePath,
                    "assets/scripts/island_player.lua") == 0,
       "the script path is the record's");
  check(entry.referenceLine == 42, "the script line is the record's");
  check(std::strcmp(entry.message, kText) == 0,
       "the message text is unchanged by the record");

  check(console_capture_get_entry(1U, &entry), "get plain text entry");
  check(entry.referenceKind == ConsoleReferenceKind::None,
       "the same text without a record carries no navigation");
}

/// EXPECTATION: the "<path>: <reason>" line every asset loader emits
/// through log_path_diagnostic yields AssetPath navigation metadata from
/// the record's path.
void check_asset_path_navigation() noexcept {
  console_capture_clear();

  engine::core::log_path_diagnostic(LogLevel::Error, "animation",
                                    "assets/character.anim",
                                    "file too short");

  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry), "get asset diagnostic entry");
  check(entry.referenceKind == ConsoleReferenceKind::AssetPath,
       "a record with a path alone is an asset path");
  check(std::strcmp(entry.referencePath, "assets/character.anim") == 0,
       "the asset path is the record's");
  check(std::strcmp(entry.message, "assets/character.anim: file too short") ==
            0,
       "the text line keeps the loader's shape");
}

/// EXPECTATION (#217): the production texture and shader load failures
/// emit `<path>: <reason>` diagnostics the console parses into AssetPath
/// navigation — exercised through the real loaders, not synthetic text.
void check_production_diagnostics_navigate() noexcept {
  console_capture_clear();
  check(engine::renderer::initialize_texture_system(),
       "texture system init for diagnostics");
  static_cast<void>(
      engine::renderer::load_texture("assets/textures/does_not_exist.png"));
  engine::renderer::shutdown_texture_system();

  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry), "get texture diagnostic");
  check(entry.referenceKind == ConsoleReferenceKind::AssetPath,
       "texture load failure carries a navigable asset path (#217)");
  check(std::strcmp(entry.referencePath,
                    "assets/textures/does_not_exist.png") == 0,
       "texture diagnostic names the failed path");

  console_capture_clear();
  check(engine::renderer::initialize_shader_system(),
       "shader system init for diagnostics");
  static_cast<void>(engine::renderer::load_shader_program(
      "assets/shaders/does_not_exist.vert",
      "assets/shaders/does_not_exist.frag"));
  engine::renderer::shutdown_shader_system();

  check(console_capture_get_entry(0U, &entry), "get shader diagnostic");
  check(entry.referenceKind == ConsoleReferenceKind::AssetPath,
       "shader load failure carries a navigable asset path (#217)");
  check(std::strcmp(entry.referencePath,
                    "assets/shaders/does_not_exist.vert") == 0,
       "shader diagnostic names the failed path");
}

/// EXPECTATION: a diagnostic record naming an entity by persistent id
/// resolves to the real, currently alive entity through the production
/// World API, refuses once that entity is destroyed, and resolves again
/// to the entity a reload re-creates under the same persistent id even
/// though its index changed; a plain "entity <n>" text carries nothing.
void check_entity_navigation() noexcept {
  using engine::runtime::Entity;
  using engine::runtime::kInvalidEntity;
  using engine::runtime::World;

  console_capture_clear();

  std::unique_ptr<World> world(new (std::nothrow) World());
  check(world != nullptr, "world allocated");
  if (world == nullptr) {
    return;
  }

  const Entity spawned = world->create_scene_object();
  check(spawned != kInvalidEntity, "entity spawned");
  const engine::runtime::PersistentId persistentId =
      world->persistent_id(spawned);

  char message[64] = {};
  std::snprintf(message, sizeof(message), "Spawned entity %u",
               spawned.index);
  engine::core::Diagnostic record =
      engine::core::make_diagnostic(LogLevel::Info, "cheat", message);
  record.entityPersistentId = persistentId;
  engine::core::log_diagnostic(record);
  char plainMessage[64] = {};
  std::snprintf(plainMessage, sizeof(plainMessage), "Spawned entity %u again",
               spawned.index);
  log_message(LogLevel::Info, "cheat", plainMessage);

  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry), "get spawn entry");
  check(entry.entityPersistentId == persistentId,
       "the entry carries the record's persistent id");
  ConsoleEntry plain{};
  check(console_capture_get_entry(1U, &plain), "get plain spawn entry");
  check(plain.entityPersistentId == engine::runtime::kInvalidPersistentId,
       "the same text without a record names no entity");

  const Entity resolved =
      console_capture_resolve_entity(entry.entityPersistentId, world.get());
  check(resolved == spawned, "the id resolves to the live entity");

  check(console_capture_resolve_entity(entry.entityPersistentId, nullptr) ==
            kInvalidEntity,
       "resolution refuses a null world (unsafe)");

  world->destroy_entity(spawned);
  check(console_capture_resolve_entity(entry.entityPersistentId,
                                       world.get()) == kInvalidEntity,
       "resolution refuses a destroyed entity");

  // A scene reload: a decoy takes the old index first, then the authored
  // entity comes back under its persistent id at a different index.
  const Entity decoy = world->create_scene_object();
  const Entity reloaded =
      world->create_scene_object_with_persistent_id(persistentId);
  check((decoy != kInvalidEntity) && (reloaded != kInvalidEntity) &&
            (reloaded.index != spawned.index),
       "the reload placed the entity at a new index");
  check(console_capture_resolve_entity(entry.entityPersistentId,
                                       world.get()) == reloaded,
       "the entry resolves to the reloaded entity, not the decoy");
}

/// EXPECTATION: unseen badge counters increment on Warning/Error ingest,
/// do not double-count a collapsed repeat, and reset via mark_seen.
void check_unseen_badge_counters() noexcept {
  console_capture_clear();
  console_capture_mark_seen();
  check(console_capture_unseen_error_count() == 0U, "badge starts clean");
  check(console_capture_unseen_warning_count() == 0U,
       "warning badge starts clean");

  log_message(LogLevel::Error, "renderer", "shader link failed");
  log_message(LogLevel::Error, "renderer", "shader link failed");
  log_message(LogLevel::Warning, "audio", "voice pool exhausted");

  check(console_capture_unseen_error_count() == 1U,
       "collapsed repeat only raises the badge once");
  check(console_capture_unseen_warning_count() == 1U, "warning badge raised");

  console_capture_mark_seen();
  check(console_capture_unseen_error_count() == 0U,
       "mark_seen clears the error badge");
  check(console_capture_unseen_warning_count() == 0U,
       "mark_seen clears the warning badge");
}

/// EXPECTATION: log_set_frame_index publishes a value captured into the
/// next ingested entry's frameIndex field.
void check_frame_index_context() noexcept {
  console_capture_clear();
  engine::core::log_set_frame_index(123U);
  log_message(LogLevel::Trace, "jobs", "frame-context probe");

  ConsoleEntry entry{};
  check(console_capture_get_entry(0U, &entry), "get frame-context entry");
  check(entry.frameIndex == 123U, "captured entry records the frame index");
  engine::core::log_set_frame_index(0U);
}

/// EXPECTATION: concurrent log_message calls from multiple threads are all
/// captured (distinct messages avoid collapsing so counts stay exact),
/// proving the sink's lock protects the ring under real contention.
void check_concurrent_ingest_is_safe() noexcept {
  console_capture_clear();

  constexpr int kThreadCount = 6;
  constexpr int kMessagesPerThread = 30;
  std::vector<std::thread> threads;
  threads.reserve(static_cast<std::size_t>(kThreadCount));
  for (int t = 0; t < kThreadCount; ++t) {
    threads.emplace_back([t]() noexcept {
      for (int i = 0; i < kMessagesPerThread; ++i) {
        char message[64] = {};
        std::snprintf(message, sizeof(message), "thread %d message %d", t, i);
        log_message(LogLevel::Trace, "jobs", message);
      }
    });
  }
  for (std::thread &thread : threads) {
    thread.join();
  }

  const std::size_t expected =
      static_cast<std::size_t>(kThreadCount) *
      static_cast<std::size_t>(kMessagesPerThread);
  check(console_capture_total_ingested() == expected,
       "every concurrent log_message call was ingested exactly once");
  check(console_capture_entry_count() == expected,
       "distinct concurrent messages are never collapsed together");
}

/// EXPECTATION (#347): a failed initialize_editor releases the console
/// sink it registered, so the next in-process editor bootstrap — after
/// core shuts down and restarts logging, clearing the sink table — starts
/// with a working Console capture instead of a stale registered flag that
/// silently skips re-registration.
void check_failed_editor_init_does_not_poison_capture_retry() noexcept {
  if (!engine::tests::enter_asset_root()) {
    check(false, "the bundled editor font could be located");
    return;
  }
  // A non-null stand-in for the SDL window: initialize_editor only hands
  // it to SDL calls that validate object identity (and to the ImGui
  // backend, which the forced failure keeps unreached), so no window
  // system is needed.
  alignas(std::max_align_t) static char fakeWindow[512] = {};

  editor_set_initialize_failure_for_tests(true);
  const bool initResult = initialize_editor(&fakeWindow[0]);
  editor_set_initialize_failure_for_tests(false);
  check(!initResult, "forced editor initialization fails");

  // The core restart that follows a failed editor bootstrap: logging goes
  // down (clearing the sink table) and comes back up.
  engine::core::shutdown_logging();
  check(engine::core::initialize_logging(), "logging restarts for the retry");

  // The retry registers capture again through the production entry point;
  // a diagnostic logged afterwards must reach the Console.
  console_capture_initialize();
  log_message(LogLevel::Error, "engine", "post-retry diagnostic");
  check(console_capture_entry_count() == 1U,
       "the retried session captures diagnostics again");
  console_capture_shutdown();
}

} // namespace

/// Runs this executable or test program.
int main() {
  check(engine::core::initialize_logging(), "initialize_logging");
  console_capture_initialize();

  check_basic_ingest_and_category();
  check_duplicate_collapse();
  check_collapse_groups_interleaved_lines();
  check_bounded_overflow();
  check_level_counts();
  check_filtering();
  check_default_filter_hides_trace();
  check_console_status_text();
  check_script_location_navigation();
  check_asset_path_navigation();
  check_production_diagnostics_navigate();
  check_entity_navigation();
  check_unseen_badge_counters();
  check_frame_index_context();
  check_concurrent_ingest_is_safe();

  console_capture_shutdown();
  check_failed_editor_init_does_not_poison_capture_retry();

  engine::core::shutdown_logging();
  return g_tests.finish("editor_console_capture_test");
}
