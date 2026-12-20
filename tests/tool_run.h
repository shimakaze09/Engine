// Runs a tool the way the engine runs one, through core's child-process
// runner with no shell between (engine/core/process.h), so a test hands
// each argument over verbatim and reads the tool's own exit code.

#pragma once

#include "engine/core/process.h"

#include <string>
#include <vector>

namespace engine::tests {

/// Runs `args` (args[0] the program) to exit and returns its exit code,
/// or -1 when it could not start. With `errorOut`, its standard error is
/// captured into it, the first core::kProcessOutputBytes bytes.
inline int run_tool(const std::vector<std::string> &args,
                    std::string *errorOut = nullptr) {
  std::vector<const char *> argv{};
  for (const std::string &arg : args) {
    argv.push_back(arg.c_str());
  }
  argv.push_back(nullptr);
  core::ProcessSpec spec{};
  spec.argv = argv.data();
  if (errorOut != nullptr) {
    spec.standardError = core::ProcessStream::Capture;
  }
  core::ChildProcess child{};
  const std::expected<int, core::ProcessError> result =
      core::run_process(spec, child);
  if (errorOut != nullptr) {
    errorOut->assign(child.output(), child.output_size());
  }
  return result.has_value() ? *result : -1;
}

} // namespace engine::tests
