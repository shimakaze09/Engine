// Stands in for bgfx shaderc so the packer's shader-cook invocation can be
// observed without a real shader compiler: it records the argument vector it
// was launched with and writes stub bytes to the output path the cook asked
// for, so a cook driven against it reaches its commit stage. The stub bytes
// carry the source file's text, and an authored surface's, which reaches a
// compiler through its include path, so two generations of a cooked output
// can be told apart. Text containing FAKE_SHADERC_FAIL makes the run fail
// the way a compile error does; FAKE_SHADERC_FAIL_LOUDLY also prints more
// than core's process runner keeps before the line that says why, as the
// real compiler prints the whole source before its error. The recording is
// what the argv suite asserts on - one line per argument, so an argument that
// was split or rewritten on its way to the child is visible as a line count
// or a line body that does not match what the manifest authored.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

namespace {

/// Reads the recording file's path from the ENGINE_FAKE_SHADERC_ARGV
/// environment variable; empty when the variable is unset. Windows hosts read
/// it through the bounds-checked form their CRT offers, since the plain one
/// is deprecated there.
std::string argv_log_path() {
#ifdef _WIN32
  char buffer[4096] = {};
  std::size_t length = 0U;
  if ((getenv_s(&length, buffer, sizeof(buffer),
                "ENGINE_FAKE_SHADERC_ARGV") != 0) ||
      (length == 0U)) {
    return {};
  }
  return buffer;
#else
  const char *value = std::getenv("ENGINE_FAKE_SHADERC_ARGV");
  return (value != nullptr) ? std::string(value) : std::string{};
#endif
}

/// Appends this run's argument vector to the recording file; a run with no
/// recording file configured records nothing.
void record_arguments(int argc, char **argv) {
  const std::string logPath = argv_log_path();
  if (logPath.empty()) {
    return;
  }
  std::ofstream log(logPath, std::ios::binary | std::ios::app);
  if (!log) {
    return;
  }
  // Runs append, so a cook that invoked the tool more than once is
  // distinguishable from one that invoked it once with more arguments.
  log << "<run>\n";
  for (int i = 1; i < argc; ++i) {
    log << argv[i] << "\n";
  }
}

/// The argument following `flag`, or null.
const char *argument_after(int argc, char **argv, const char *flag) {
  const char *value = nullptr;
  for (int i = 1; (i + 1) < argc; ++i) {
    if (std::strcmp(argv[i], flag) == 0) {
      value = argv[i + 1];
    }
  }
  return value;
}

/// The whole text of the file at `path`; empty when there is none.
std::string read_text(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

/// The whole text of the source following -f, then of the authored surface
/// (authored_surface.sh) in any folder following -i; empty when there is
/// none.
std::string read_source(int argc, char **argv) {
  const char *sourcePath = argument_after(argc, argv, "-f");
  std::string text = (sourcePath != nullptr) ? read_text(sourcePath) : "";
  for (int i = 1; (i + 1) < argc; ++i) {
    if (std::strcmp(argv[i], "-i") == 0) {
      text += read_text(std::string(argv[i + 1]) + "/authored_surface.sh");
    }
  }
  return text;
}

/// Prints a listing longer than core::kProcessOutputBytes, then the reason.
void print_long_failure() {
  for (int line = 0; line < 600; ++line) {
    std::fprintf(stderr, "%6d: a line of the source being compiled\n", line);
  }
  std::fprintf(stderr, "fake shaderc: the reason comes last\n");
}

/// Writes stub bytes to the path following -o; false when no output path was
/// given, the source asks for a failure, or the write failed.
bool write_stub_output(int argc, char **argv) {
  const char *outPath = argument_after(argc, argv, "-o");
  if (outPath == nullptr) {
    return false;
  }
  const std::string source = read_source(argc, argv);
  if (source.find("FAKE_SHADERC_FAIL") != std::string::npos) {
    if (source.find("FAKE_SHADERC_FAIL_LOUDLY") != std::string::npos) {
      print_long_failure();
    }
    return false;
  }
  std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  out << "FAKE-SHADER-BINARY\n" << source;
  return out.good();
}

} // namespace

/// Runs this executable or test program.
int main(int argc, char **argv) {
  record_arguments(argc, argv);
  return write_stub_output(argc, argv) ? 0 : 1;
}
