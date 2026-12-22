// The child engine_unit_process runs through core's process runner: each
// mode does one observable thing -- exit with a status, echo its argument
// vector, write to standard output and error, report an environment
// variable, write more than the capture keeps, the same byte or numbered,
// or sleep -- so the suite can check what the runner hands a child and
// what it reads back.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {

/// The value of `name`, or "<unset>".
std::string env_value(const char *name) {
#ifdef _WIN32
  char buffer[1024] = {};
  std::size_t length = 0U;
  if ((getenv_s(&length, buffer, sizeof(buffer), name) != 0) ||
      (length == 0U)) {
    return "<unset>";
  }
  return buffer;
#else
  const char *value = std::getenv(name);
  return (value != nullptr) ? value : "<unset>";
#endif
}

int run_mode(int argc, char **argv) {
  const char *mode = argv[1];
  if ((std::strcmp(mode, "exit") == 0) && (argc > 2)) {
    return std::atoi(argv[2]);
  }
  if (std::strcmp(mode, "echo-args") == 0) {
    for (int i = 2; i < argc; ++i) {
      std::printf("[%s]\n", argv[i]);
    }
    return 0;
  }
  if ((std::strcmp(mode, "write") == 0) && (argc > 3)) {
    std::fputs(argv[2], stdout);
    std::fflush(stdout);
    std::fputs(argv[3], stderr);
    std::fflush(stderr);
    return 0;
  }
  if ((std::strcmp(mode, "env") == 0) && (argc > 2)) {
    std::printf("%s", env_value(argv[2]).c_str());
    return 0;
  }
  if ((std::strcmp(mode, "flood") == 0) && (argc > 2)) {
    const long bytes = std::atol(argv[2]);
    for (long i = 0; i < bytes; ++i) {
      std::fputc('x', stdout);
    }
    return 0;
  }
  if ((std::strcmp(mode, "count") == 0) && (argc > 2)) {
    const long bytes = std::atol(argv[2]);
    char record[32] = {}; // any long fits; the first eight are written
    for (long i = 0; i < bytes; ++i) {
      if ((i % 8) == 0) {
        std::snprintf(record, sizeof(record), "%07ld ", i / 8);
      }
      std::fputc(record[i % 8], stdout);
    }
    return 0;
  }
  if ((std::strcmp(mode, "sleep") == 0) && (argc > 2)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(std::atol(argv[2])));
    return 0;
  }
  return 99;
}

} // namespace

int main(int argc, char **argv) {
  return (argc > 1) ? run_mode(argc, argv) : 98;
}
