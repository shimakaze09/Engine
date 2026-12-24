// Verifies the service namespaces scripts reach engine services through
// (decision 0028): every row of the namespace table is a function in its
// namespace, the very function engine.* holds under the name the row
// gives, each namespace holds exactly its rows, building them logs no
// missing function, and a call through a namespace draws the same value
// as the engine.* call it names.

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "engine/core/logging.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"
#include "service_namespaces.h"

namespace {

namespace sc = engine::scripting;
namespace rt = engine::runtime;

constexpr const char *kDriverPath = "lua_service_namespaces_driver.lua";

int g_scriptingErrors = 0;

void count_errors(engine::core::LogLevel level, const char *channel,
                  const char * /*message*/, void * /*userData*/) noexcept {
  if ((level == engine::core::LogLevel::Error) && (channel != nullptr) &&
      (std::strcmp(channel, "scripting") == 0)) {
    ++g_scriptingErrors;
  }
}

/// The driver: check_members raises an error naming the first row whose
/// member is not engine.*'s function, and check_sizes the first namespace
/// holding other than its rows.
std::string driver_text() {
  std::size_t count = 0U;
  const sc::ServiceMember *rows = sc::service_members(&count);
  std::string text = "function check_members()\n";
  for (std::size_t i = 0U; i < count; ++i) {
    const std::string member = std::string(rows[i].space) + "." + rows[i].name;
    text += "  if type(" + member + ") ~= 'function' or not rawequal(" +
            member + ", engine." + rows[i].engineName + ") then error('" +
            member + "') end\n";
  }
  text += "end\nfunction check_sizes()\n";
  for (std::size_t i = 0U; i < count;) {
    std::size_t end = i;
    while ((end < count) && (std::strcmp(rows[end].space, rows[i].space) == 0)) {
      ++end;
    }
    text += "  do local n = 0 for _ in pairs(" + std::string(rows[i].space) +
            ") do n = n + 1 end if n ~= " + std::to_string(end - i) +
            " then error('" + rows[i].space + "') end end\n";
    i = end;
  }
  text += "end\n"
          "function check_random()\n"
          "  Random.set_seed(7) local a = Random.value() local x = Random.int(1, 6)\n"
          "  engine.set_seed(7) local b = engine.random() local y = engine.random_int(1, 6)\n"
          "  if a ~= b or x ~= y then error('random') end\n"
          "end\n";
  return text;
}

bool write_driver(const std::string &text) {
  FILE *file = nullptr;
#ifdef _WIN32
  if ((fopen_s(&file, kDriverPath, "wb") != 0) || (file == nullptr)) {
    return false;
  }
#else
  file = std::fopen(kDriverPath, "wb");
  if (file == nullptr) {
    return false;
  }
#endif
  const bool ok = std::fwrite(text.data(), 1U, text.size(), file) == text.size();
  std::fclose(file);
  return ok;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_errors, nullptr) ||
      !sc::initialize_scripting()) {
    std::fprintf(stderr, "FAIL: initialize\n");
    return 1;
  }
  auto world = std::unique_ptr<rt::World>(new (std::nothrow) rt::World());
  if (world == nullptr) {
    return 1;
  }
  engine::core::ServiceLocator serviceLocator{};
  rt::bind_scripting_runtime(world.get(), serviceLocator);

  engine::tests::TestContext ctx;
  std::size_t count = 0U;
  static_cast<void>(sc::service_members(&count));
  ctx.check(count > 0U, "the namespaces have rows");
  ctx.check(g_scriptingErrors == 0,
            "every row names a function the engine table holds");
  const bool loaded = write_driver(driver_text()) && sc::load_script(kDriverPath);
  ctx.check(loaded, "driver loaded");
  if (loaded) {
    ctx.check(sc::call_script_function("check_members"),
              "every member is the engine.* function its row names");
    ctx.check(sc::call_script_function("check_sizes"),
              "each namespace holds exactly its rows");
    ctx.check(sc::call_script_function("check_random"),
              "a call through a namespace draws what engine.* draws");
  }

  sc::shutdown_scripting();
  engine::core::log_unregister_sink(&count_errors, nullptr);
  static_cast<void>(std::remove(kDriverPath));
  engine::core::shutdown_logging();
  return ctx.finish("lua_service_namespaces");
}
