// Verifies that a mesh a streaming worker loaded follows a cook that lands
// right after: the finished request carries the time of the cook it ran on
// to the mesh's record, so the first hot-reload poll compares with that one
// and not with whatever is on disk by then. It holds for a load that failed,
// for a request a script held, and for a cook that lands while the file is
// read; without a new cook nothing is loaded twice. Drives the production
// load and upload callbacks over the streaming queue, on the null device.

#include "engine_runtime_streaming.h"

#include "../cook_fixture.h"
#include "../test_harness.h"

#include "engine/content/asset_streaming.h"
#include "engine/core/cvar.h"
#include "engine/core/mesh_asset.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/asset_manager.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_hot_reload.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"
#include "engine/runtime/service_registry.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <thread>

namespace {

namespace fs = std::filesystem;
using namespace engine;

tests::TestContext g_tests{};

constexpr const char *kUnchanged = "streamed_unchanged.mesh";
constexpr const char *kAtOnce = "streamed_recooked_at_once.mesh";
constexpr const char *kMeanwhile = "streamed_recooked_meanwhile.mesh";
constexpr const char *kGarbage = "streamed_garbage.mesh";
constexpr const char *kMissing = "streamed_missing.mesh";
constexpr const char *kScriptGarbage = "streamed_script_garbage.mesh";
constexpr const char *kScriptMissing = "streamed_script_missing.mesh";

void remove_meshes() {
  for (const char *path : {kUnchanged, kAtOnce, kMeanwhile, kGarbage, kMissing,
                           kScriptGarbage, kScriptMissing}) {
    tests::remove_with_stamp(path);
  }
}

/// Moves the stamp beside `path` a whole second past the last cook's, so a
/// cook has another time however coarse the disk's clock.
bool stamp_later(const char *path) {
  static int cooks = 0;
  static const fs::file_time_type start = fs::file_time_type::clock::now();
  std::error_code ec{};
  fs::last_write_time(std::string(path) + ".cookstamp",
                      start + std::chrono::seconds(++cooks), ec);
  return !ec;
}

/// Cooks a triangle `size` wide to `path`, its stamp last.
bool cook(const char *path, float size) {
  core::MeshAssetHeader header{};
  header.magic = core::kMeshAssetMagic;
  header.version = core::kMeshAssetVersion;
  header.vertexCount = 3U;
  header.indexCount = 3U;
  // Version 1: a position and a normal per vertex.
  const std::array<float, 18U> vertices = {0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F,
                                           size, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F,
                                           0.0F, size, 0.0F, 0.0F, 1.0F, 0.0F};
  const std::array<std::uint32_t, 3U> indices = {0U, 1U, 2U};
  std::array<unsigned char, sizeof(header) + sizeof(vertices) + sizeof(indices)>
      bytes{};
  std::memcpy(bytes.data(), &header, sizeof(header));
  std::memcpy(bytes.data() + sizeof(header), vertices.data(), sizeof(vertices));
  std::memcpy(bytes.data() + sizeof(header) + sizeof(vertices), indices.data(),
              sizeof(indices));
  return tests::write_bytes(path, bytes.data(), bytes.size()) &&
         tests::write_certifying_stamp(path) && stamp_later(path);
}

/// Leaves at `path` a finished cook that does not load.
bool cook_garbage(const char *path) {
  const char text[] = "not a mesh";
  return tests::write_bytes(path, text, sizeof(text)) &&
         tests::write_certifying_stamp(path) && stamp_later(path);
}

/// The production load, with a new cook landing as it ends.
bool load_then_recook(content::AssetId id, const char *path,
                      std::uint64_t *outSize, void *userData) noexcept {
  const bool loaded = runtime_streaming_load_mesh(id, path, outSize, userData);
  return cook(path, 8.0F) && loaded;
}

/// What the pipeline's asset and hot-reload stages work on.
struct Streaming final {
  std::unique_ptr<renderer::AssetDatabase> database =
      std::make_unique<renderer::AssetDatabase>();
  std::unique_ptr<renderer::AssetManager> manager =
      std::make_unique<renderer::AssetManager>();
  std::unique_ptr<renderer::GpuMeshRegistry> registry =
      std::make_unique<renderer::GpuMeshRegistry>();
  std::unique_ptr<content::AssetStreamingQueue> queue =
      std::make_unique<content::AssetStreamingQueue>();
  std::unique_ptr<RuntimeAssetStreamingState> state =
      std::make_unique<RuntimeAssetStreamingState>();
  std::unique_ptr<runtime::EngineAssetDatabaseService> service =
      std::make_unique<runtime::EngineAssetDatabaseService>();

  /// Runs frames of the asset stage until the mesh at `path` is settled,
  /// and returns the state it ended in. With `heldByScript` a script holds
  /// the request, and the pass it runs before its next load retires it.
  content::AssetState
  stream(const char *path, bool heldByScript = false,
         content::AssetLoadCallback load = &runtime_streaming_load_mesh) {
    const content::AssetId id = content::make_asset_id_from_path(path);
    static_cast<void>(
        renderer::request_mesh_asset_streaming_load(database.get(), id, path));
    const content::LoadHandle request = content::load_asset_async(
        queue.get(), id, path, content::LoadPriority::Normal);
    if (heldByScript) {
      service->scriptLoadHandles[0] = {id, request, 1U, true};
    }
    for (int frame = 0;
         (frame < 5000) && (renderer::mesh_asset_state(database.get(), id) ==
                            content::AssetState::Loading);
         ++frame) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      content::begin_streaming_frame(queue.get());
      static_cast<void>(content::update_asset_streaming(
          queue.get(), load, &runtime_streaming_upload_mesh, state.get()));
      if (heldByScript) {
        retire_terminal_script_loads(service.get());
      } else {
        sync_streaming_failures(service.get());
      }
    }
    return renderer::mesh_asset_state(database.get(), id);
  }

  /// One poll for changed cooks and the asset stage that serves it; returns
  /// how many reloads the poll asked for.
  std::size_t poll() {
    const std::size_t queued =
        renderer::poll_mesh_changes(manager.get(), database.get());
    static_cast<void>(renderer::update_asset_manager(
        manager.get(), database.get(), nullptr, registry.get(), 16U));
    return queued;
  }

  /// How wide the mesh in use at `path` is; 0 when none is.
  float width(const char *path) const {
    const renderer::GpuMesh *mesh = renderer::lookup_gpu_mesh(
        registry.get(),
        renderer::peek_mesh_asset(database.get(),
                                  content::make_asset_id_from_path(path)));
    return (mesh != nullptr) ? (2.0F * mesh->boundsHalfExtents.x) : 0.0F;
  }
};

/// EXPECTATION: a cook that landed after the load and before the first poll
/// is loaded, once.
void check_recooked_after_load(Streaming &streaming) {
  g_tests.check(cook(kUnchanged, 2.0F) && (streaming.stream(kUnchanged) ==
                                           content::AssetState::Ready),
                "a cooked mesh is streamed in");
  const float before = streaming.width(kUnchanged);
  g_tests.check((before > 1.9F) && (before < 2.1F), "as wide as it is");
  g_tests.check((streaming.poll() == 0U) &&
                    (streaming.width(kUnchanged) == before),
                "a mesh nobody cooked again is not loaded twice");

  g_tests.check(cook(kAtOnce, 2.0F) &&
                    (streaming.stream(kAtOnce) == content::AssetState::Ready) &&
                    cook(kAtOnce, 4.0F),
                "another is cooked again before any poll saw it");
  g_tests.check((streaming.poll() == 1U) && (streaming.width(kAtOnce) > 3.9F),
                "the first poll loads the new cook");
  g_tests.check((streaming.poll() == 0U) && (streaming.width(kAtOnce) > 3.9F),
                "and the next has nothing left to do");
}

/// EXPECTATION: the same for a cook that lands while the worker reads the
/// file it replaces.
void check_recooked_during_load(Streaming &streaming) {
  g_tests.check(cook(kMeanwhile, 2.0F) &&
                    (streaming.stream(kMeanwhile, false, &load_then_recook) ==
                     content::AssetState::Ready) &&
                    (streaming.width(kMeanwhile) < 2.1F),
                "a mesh is cooked again while it is read");
  g_tests.check((streaming.poll() == 1U) &&
                    (streaming.width(kMeanwhile) > 7.9F) &&
                    (streaming.poll() == 0U),
                "the poll loads the cook that landed meanwhile, once");
}

/// EXPECTATION: a mesh that did not load is tried again for a new cook, not
/// for the one that failed; `heldByScript` as in Streaming::stream.
void check_failed_load(Streaming &streaming, const char *garbage,
                       const char *missing, bool heldByScript) {
  g_tests.check(cook_garbage(garbage) &&
                    (streaming.stream(garbage, heldByScript) ==
                     content::AssetState::Failed) &&
                    (streaming.poll() == 0U) && (streaming.poll() == 0U),
                "a cook that does not load is not tried twice");
  g_tests.check(cook(garbage, 2.0F) && (streaming.poll() == 1U) &&
                    (streaming.width(garbage) > 1.9F),
                "the next cook is");

  g_tests.check((streaming.stream(missing, heldByScript) ==
                 content::AssetState::Failed) &&
                    cook(missing, 2.0F),
                "a mesh is cooked right after it was looked for in vain");
  g_tests.check((streaming.poll() == 1U) && (streaming.width(missing) > 1.9F) &&
                    (streaming.poll() == 0U),
                "the first poll loads it");
}

} // namespace

/// Runs this executable or test program.
int main() {
  remove_meshes();
  core::initialize_cvars();
  renderer::initialize_renderer();
  if (!renderer::initialize_render_device()) {
    g_tests.fail("open the render device");
    return g_tests.finish("streamed mesh reload");
  }
  {
    Streaming streaming{};
    streaming.state->database = streaming.database.get();
    streaming.state->meshRegistry = streaming.registry.get();
    streaming.service->database = streaming.database.get();
    streaming.service->streamingQueue = streaming.queue.get();
    g_tests.check(content::initialize_asset_streaming(streaming.queue.get()),
                  "the streaming workers start");
    check_recooked_after_load(streaming);
    check_recooked_during_load(streaming);
    check_failed_load(streaming, kGarbage, kMissing, false);
    check_failed_load(streaming, kScriptGarbage, kScriptMissing, true);
    content::shutdown_asset_streaming(streaming.queue.get());
  }
  remove_meshes();
  renderer::shutdown_renderer();
  core::shutdown_cvars();
  return g_tests.finish("streamed mesh reload");
}
