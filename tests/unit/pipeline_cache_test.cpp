// Verifies the pipeline cache (renderer/src/pipeline_cache.h) as a backend
// uses it: what one run's driver compiled is handed to the next run's, byte
// for byte, and the newest form of it; nobody but its owner is handed
// anything, whichever part of the owner differs; no damaged byte and no cut
// file ever reaches a driver; a full cache lets go of what has gone unused
// for longest, and never of what this run uses; two programs saving one file
// keep each other's pipelines; and a save that fails loses nothing.

#include "pipeline_cache.h"

#include "../test_harness.h"
#include "engine/core/file_read.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <system_error>

namespace {

namespace fs = std::filesystem;
using engine::renderer::kMaxCachedPipelineBytes;
using engine::renderer::kMaxCachedPipelines;
using engine::renderer::PipelineCache;
using engine::renderer::PipelineCacheOwner;

engine::tests::TestContext g_tests;

constexpr const char *kFolder = "pipeline_cache_test_files";
/// What the cache names the file of owner() in it.
constexpr const char *kFile =
    "pipeline_cache_test_files/vulkan-10de-13c0.pipelines";

/// The lines logged at each level since forget_lines.
struct LogLines final {
  int traces = 0;
  int warnings = 0;
  int errors = 0;
};
LogLines g_lines{};

void count_line(engine::core::LogLevel level, const char *, const char *,
                void *) noexcept {
  g_lines.traces += (level == engine::core::LogLevel::Trace) ? 1 : 0;
  g_lines.warnings += (level == engine::core::LogLevel::Warning) ? 1 : 0;
  g_lines.errors += (level == engine::core::LogLevel::Error) ? 1 : 0;
}

PipelineCacheOwner owner() noexcept {
  PipelineCacheOwner here{};
  engine::core::copy_string(here.backend, sizeof(here.backend), "vulkan");
  here.vendorId = 0x10DEU;
  here.deviceId = 0x13C0U;
  here.driverVersion = 0x00200000000F2056U;
  here.idVersion = 153U;
  return here;
}

/// `size` bytes no other pipeline's form has.
std::string form_of(std::uint64_t id, std::size_t size) {
  std::string form(size, '\0');
  for (std::size_t i = 0U; i < size; ++i) {
    form[i] = static_cast<char>((id * 31U) + (i * 7U) + (i >> 8U));
  }
  return form;
}

/// The few bytes a driver gives a pipeline in the cases that do not care.
std::string small_form(std::uint64_t id) {
  return form_of(id, 4U + static_cast<std::size_t>(id));
}

/// Creates pipeline `id` as bgfx does: asks for its stored form, hands that
/// to the driver, and offers what the driver has for it afterwards,
/// `driverForm`. What the driver was handed; empty for nothing.
std::string create(PipelineCache &cache, std::uint64_t id,
                   const std::string &driverForm) {
  std::string handed(cache.request(id), '\0');
  if (!handed.empty() &&
      !cache.read(id, handed.data(),
                  static_cast<std::uint32_t>(handed.size()))) {
    handed.clear();
  }
  cache.keep(id, driverForm.data(),
             static_cast<std::uint32_t>(driverForm.size()));
  return handed;
}

/// Whether `cache` holds pipeline `id` in `form`.
bool holds(PipelineCache &cache, std::uint64_t id, const std::string &form) {
  std::string held(form.size(), '\0');
  return (cache.request(id) == form.size()) &&
         cache.read(id, held.data(), static_cast<std::uint32_t>(held.size())) &&
         (held == form);
}

std::string file_bytes(const char *path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), {});
}

bool put_file(const char *path, const std::string &bytes) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  file.close();
  return !file.fail();
}

/// Starts a case over with no file and no logged line.
void start_over() {
  std::error_code ec{};
  fs::remove_all(kFolder, ec);
  g_lines = LogLines{};
}

/// One run that creates each of `ids` and ends; whether it could keep them.
bool run_that_creates(std::initializer_list<std::uint64_t> ids) {
  PipelineCache cache;
  if (!cache.open(kFolder, owner())) {
    return false;
  }
  for (const std::uint64_t id : ids) {
    static_cast<void>(create(cache, id, small_form(id)));
  }
  return cache.save();
}

/// EXPECTATION: a first run is handed nothing, says so in no line, and keeps
/// what its driver compiled; the next is handed exactly that.
void check_kept_between_runs() {
  start_over();
  const std::string first = form_of(1U, 42000U);
  const std::string second = form_of(2U, 1U);
  {
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()) && (cache.count() == 0U) &&
                      (cache.bytes() == 0U),
                  "a first run holds nothing");
    g_tests.check(create(cache, 1U, first).empty() &&
                      create(cache, 2U, second).empty(),
                  "a first run is handed nothing");
    g_tests.check((cache.counts().compiled == 2U) &&
                      (cache.counts().reused == 0U),
                  "a first run compiles both pipelines");
    g_tests.check((cache.count() == 2U) &&
                      (cache.bytes() == (first.size() + second.size())),
                  "both forms are held");
    g_tests.check(cache.save(), "the first run's pipelines are saved");
  }
  g_tests.check((g_lines.warnings + g_lines.errors + g_lines.traces) == 0,
                "a first run logs nothing");
  PipelineCache cache;
  g_tests.check(cache.open(kFolder, owner()) && (cache.count() == 2U) &&
                    (cache.bytes() == (first.size() + second.size())),
                "the next run holds what the first kept");
  g_tests.check((create(cache, 2U, second) == second) &&
                    (create(cache, 1U, first) == first),
                "the next run is handed the first one's forms");
  g_tests.check((cache.counts().compiled == 0U) &&
                    (cache.counts().reused == 2U),
                "the next run compiles nothing");
  char wrongSize[8] = {'u', 'n', 't', 'o', 'u', 'c', 'h', '\0'};
  g_tests.check(!cache.read(1U, wrongSize, sizeof(wrongSize)) &&
                    (std::string(wrongSize) == "untouch"),
                "a read of another size gives nothing");
}

/// EXPECTATION: a run whose driver gives back the forms it was handed writes
/// no file. The file is taken away meanwhile, so that a write would show.
void check_nothing_new_writes_nothing() {
  start_over();
  g_tests.check(run_that_creates({1U, 2U, 3U}), "three pipelines are kept");
  PipelineCache cache;
  g_tests.check(cache.open(kFolder, owner()), "the next run opens them");
  std::error_code ec{};
  fs::remove(kFile, ec);
  for (const std::uint64_t id : {3U, 1U, 2U}) {
    static_cast<void>(create(cache, id, small_form(id)));
  }
  g_tests.check(cache.save() && !fs::exists(kFile, ec),
                "a run with nothing new writes nothing");
}

/// EXPECTATION: a driver that gives a pipeline another form is handed that
/// one from then on: one of the same size, as Direct3D 12 gives, a smaller
/// and a larger one.
void check_newest_form_wins() {
  start_over();
  std::uint64_t which = 0U;
  for (const std::size_t size : {300U, 300U, 20U, 5000U}) {
    const std::string form = form_of(++which, size);
    {
      PipelineCache cache;
      g_tests.check(cache.open(kFolder, owner()), "the cache opens");
      static_cast<void>(create(cache, 7U, form));
      g_tests.check((cache.count() == 1U) && (cache.bytes() == size),
                    "another form takes the old one's place");
      g_tests.check(cache.save(), "the newest form is saved");
    }
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()) && holds(cache, 7U, form),
                  "the next run is handed the newest form");
  }
}

/// EXPECTATION: a changed driver, bgfx or pointer size is handed nothing,
/// which is said without alarm, and takes the file over.
void check_changed_owner() {
  PipelineCacheOwner owners[3] = {owner(), owner(), owner()};
  owners[0].driverVersion += 1U;
  owners[1].idVersion += 1U;
  owners[2].pointerBytes = 4U;
  for (const PipelineCacheOwner &other : owners) {
    start_over();
    g_tests.check(run_that_creates({1U, 2U}), "two pipelines are kept");
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, other) && (cache.count() == 0U) &&
                      create(cache, 1U, "theirs").empty(),
                  "another owner is handed nothing");
    g_tests.check((g_lines.traces == 1) &&
                      ((g_lines.warnings + g_lines.errors) == 0),
                  "another owner's file is no fault");
    g_tests.check(cache.save() && cache.open(kFolder, other) &&
                      (cache.count() == 1U) && holds(cache, 1U, "theirs"),
                  "the new owner takes the file over");
    g_tests.check(cache.open(kFolder, owner()) && (cache.count() == 0U),
                  "the former owner is handed nothing after that");
  }
}

/// EXPECTATION: each backend and GPU has a file of its own, and one that
/// lies under another's name gives nothing.
void check_each_gpu_keeps_its_own() {
  PipelineCacheOwner owners[3] = {owner(), owner(), owner()};
  engine::core::copy_string(owners[0].backend, sizeof(owners[0].backend),
                            "d3d12");
  owners[1].vendorId = 0x1002U;
  owners[2].deviceId = 0x13C2U;
  const char *files[3] = {
      "pipeline_cache_test_files/d3d12-10de-13c0.pipelines",
      "pipeline_cache_test_files/vulkan-1002-13c0.pipelines",
      "pipeline_cache_test_files/vulkan-10de-13c2.pipelines"};
  for (std::size_t i = 0U; i < std::size(owners); ++i) {
    start_over();
    g_tests.check(run_that_creates({1U, 2U}), "two pipelines are kept");
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owners[i]) && (cache.count() == 0U),
                  "another GPU starts with nothing");
    static_cast<void>(create(cache, 1U, "theirs"));
    std::error_code ec{};
    g_tests.check(cache.save() && fs::exists(files[i], ec),
                  "another GPU keeps a file of its own");
    g_tests.check(cache.open(kFolder, owner()) && (cache.count() == 2U),
                  "the first GPU's file is as it was");
    fs::copy_file(kFile, files[i], fs::copy_options::overwrite_existing, ec);
    g_tests.check(!ec && cache.open(kFolder, owners[i]) &&
                      (cache.count() == 0U),
                  "a file under another GPU's name gives nothing");
  }
}

/// Opens what `file` holds and creates pipelines 1 and 2, whose true forms
/// are `one` and `two`. How many the driver was handed; -1 when it was
/// handed anything else.
int handed_from(const std::string &file, const std::string &one,
                const std::string &two) {
  PipelineCache cache;
  if (!put_file(kFile, file) || !cache.open(kFolder, owner())) {
    return -1;
  }
  const std::string first = create(cache, 1U, one);
  const std::string second = create(cache, 2U, two);
  if ((!first.empty() && (first != one)) ||
      (!second.empty() && (second != two))) {
    return -1;
  }
  return static_cast<int>(!first.empty()) + static_cast<int>(!second.empty());
}

/// EXPECTATION: whichever byte of the file has a bit flipped, the driver is
/// never handed a byte its predecessor did not write, and the pipeline or
/// the file that holds it is refused with a warning.
void check_every_damaged_byte() {
  start_over();
  const std::string one = small_form(1U);
  const std::string two = small_form(2U);
  g_tests.check(run_that_creates({1U, 2U}), "two pipelines are kept");
  const std::string whole = file_bytes(kFile);
  g_tests.check(handed_from(whole, one, two) == 2, "the whole file serves");
  g_tests.check((g_lines.warnings + g_lines.errors) == 0,
                "the whole file is no fault");
  std::size_t wrong = 0U;
  std::size_t missed = 0U;
  std::size_t silent = 0U;
  for (std::size_t at = 0U; at < whole.size(); ++at) {
    std::string damaged = whole;
    damaged[at] = static_cast<char>(damaged[at] ^ (1 << (at % 8U)));
    g_lines = LogLines{};
    const int handed = handed_from(damaged, one, two);
    wrong += (handed < 0) ? 1U : 0U;
    missed += (handed == 2) ? 1U : 0U;
    silent += (g_lines.warnings == 0) ? 1U : 0U;
  }
  g_tests.check(wrong == 0U, "no driver is handed a damaged form");
  g_tests.check(missed == 0U, "no damaged file passes for a whole one");
  // Another engine writes another number for the file's layout, so the four
  // bytes of that read as its file and not as damage.
  g_tests.check(silent == 4U, "each damage is told of");
}

/// EXPECTATION: a file cut short anywhere, or with anything after its end,
/// gives nothing, and the next save mends it.
void check_every_cut() {
  start_over();
  const std::string one = small_form(1U);
  const std::string two = small_form(2U);
  g_tests.check(run_that_creates({1U, 2U}), "two pipelines are kept");
  const std::string whole = file_bytes(kFile);
  std::size_t served = 0U;
  for (std::size_t length = 0U; length < whole.size(); ++length) {
    served += (handed_from(whole.substr(0U, length), one, two) != 0) ? 1U : 0U;
  }
  g_tests.check(served == 0U, "a cut file gives nothing");
  g_tests.check(handed_from(whole + 'x', one, two) == 0,
                "a file with more after its end gives nothing");
  g_tests.check(put_file(kFile, whole.substr(0U, whole.size() - 1U)),
                "a cut file is in place");
  g_tests.check(run_that_creates({1U, 2U}) && (file_bytes(kFile) == whole),
                "the next save mends the file");
}

/// EXPECTATION: one damaged pipeline is compiled again and the others are
/// still handed out; the run's save mends the file.
void check_one_damaged_pipeline() {
  start_over();
  g_tests.check(run_that_creates({1U, 2U, 3U}), "three pipelines are kept");
  const std::string whole = file_bytes(kFile);
  std::string damaged = whole;
  damaged.back() = static_cast<char>(damaged.back() ^ 0x40);
  g_tests.check(put_file(kFile, damaged), "the last pipeline is damaged");
  {
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()) && (cache.count() == 3U),
                  "the damage is not looked for before it matters");
    for (const std::uint64_t id : {1U, 2U, 3U}) {
      static_cast<void>(create(cache, id, small_form(id)));
    }
    g_tests.check((cache.counts().compiled == 1U) &&
                      (cache.counts().reused == 2U),
                  "only the damaged pipeline is compiled again");
    g_tests.check((g_lines.warnings == 1) && (g_lines.errors == 0),
                  "the damage is told of once");
    g_tests.check(cache.save(), "the run's pipelines are saved");
  }
  g_tests.check(file_bytes(kFile) == whole, "the save mends the file");
}

/// EXPECTATION: a cache holds kMaxCachedPipelines, and one more takes the
/// place of the one unused for longest; what this run uses stays, so when
/// that is all of them the next one is refused, which is told of once.
void check_most_pipelines() {
  start_over();
  {
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()), "the cache opens");
    for (std::uint64_t id = 0U; id < kMaxCachedPipelines; ++id) {
      cache.keep(id, &id, sizeof(id));
    }
    g_tests.check((cache.count() == kMaxCachedPipelines) &&
                      (g_lines.warnings == 0),
                  "the cache takes as many as it says");
    for (std::uint64_t id = 5000U; id < 5010U; ++id) {
      cache.keep(id, &id, sizeof(id));
    }
    g_tests.check((cache.count() == kMaxCachedPipelines) &&
                      (cache.request(5000U) == 0U) &&
                      (cache.request(0U) == sizeof(std::uint64_t)),
                  "nothing this run uses makes room for another");
    g_tests.check(g_lines.warnings == 1, "that there is no room is told once");
    g_tests.check(cache.save(), "the full cache is saved");
  }
  PipelineCache cache;
  g_tests.check(cache.open(kFolder, owner()) &&
                    (cache.count() == kMaxCachedPipelines),
                "the next run holds all of them");
  const std::uint64_t last = kMaxCachedPipelines - 1U;
  std::uint64_t held = 0U;
  g_tests.check(cache.read(last, &held, sizeof(held)) && (held == last),
                "the next run uses the last of them");
  cache.keep(6000U, &held, sizeof(held));
  g_tests.check((cache.count() == kMaxCachedPipelines) &&
                    (cache.request(6000U) == sizeof(held)) &&
                    (cache.request(last) == sizeof(held)) &&
                    (cache.request(last - 1U) == 0U),
                "a new one takes the place of the last unused one");
}

/// EXPECTATION: the pipelines together take kMaxCachedPipelineBytes and not
/// one byte more. Nothing this run uses makes room for another; of what an
/// earlier run left, the last unused one does, but not for one that would
/// not fit even then.
void check_most_bytes() {
  start_over();
  const std::string half = form_of(1U, kMaxCachedPipelineBytes / 2U);
  const auto quarter = static_cast<std::uint32_t>(half.size() / 2U);
  {
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()), "the cache opens");
    for (std::uint64_t id = 1U; id <= 4U; ++id) {
      cache.keep(id, half.data(), quarter);
    }
    g_tests.check((cache.count() == 4U) &&
                      (cache.bytes() == kMaxCachedPipelineBytes) &&
                      (g_lines.warnings == 0),
                  "the cache takes as many bytes as it says");
    cache.keep(5U, half.data(), 1U);
    g_tests.check((cache.count() == 4U) && (cache.request(5U) == 0U) &&
                      (g_lines.warnings == 1),
                  "one byte more is refused, which is told of");
    g_tests.check(cache.save(), "the full cache is saved");
  }
  PipelineCache cache;
  g_tests.check(cache.open(kFolder, owner()) &&
                    (cache.bytes() == kMaxCachedPipelineBytes),
                "the next run holds as many bytes");
  std::string held(quarter, '\0');
  for (std::uint64_t id = 1U; id <= 3U; ++id) {
    g_tests.check(cache.read(id, held.data(), quarter),
                  "it uses three of four");
  }
  cache.keep(6U, half.data(), 2U * quarter);
  g_tests.check((cache.count() == 4U) && (cache.request(4U) == quarter) &&
                    (cache.request(6U) == 0U),
                "one that cannot fit drives no other out");
  cache.keep(5U, half.data(), 1U);
  g_tests.check((cache.count() == 4U) && (cache.request(4U) == 0U) &&
                    (cache.request(5U) == 1U) &&
                    (cache.bytes() == ((3U * std::size_t{quarter}) + 1U)),
                "one that fits takes the place of the unused one");
}

/// How many of the pipelines `from` to `to`, the last not included, `cache`
/// holds.
std::size_t held_between(PipelineCache &cache, std::uint64_t from,
                         std::uint64_t to) {
  std::size_t held = 0U;
  for (std::uint64_t id = from; id < to; ++id) {
    held += (cache.request(id) != 0U) ? 1U : 0U;
  }
  return held;
}

/// EXPECTATION: what the last runs used outlives what they did not, whatever
/// order it was first kept in, and a save changes nothing about that: what
/// was dropped to make room stays gone, though the file still has it.
void check_longest_unused_goes_first() {
  start_over();
  constexpr std::uint64_t kAll = kMaxCachedPipelines;
  {
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()), "the cache opens");
    for (std::uint64_t id = 0U; id < kAll; ++id) {
      cache.keep(id, &id, sizeof(id));
    }
    g_tests.check(cache.save(), "a full cache is saved");
  }
  {
    // A run that uses the last hundred, and finds one of them changed.
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()), "the second run opens it");
    std::uint64_t held = 0U;
    for (std::uint64_t id = kAll - 100U; id < kAll; ++id) {
      static_cast<void>(cache.read(id, &held, sizeof(held)));
    }
    cache.keep(kAll - 1U, "new", 3U);
    g_tests.check(cache.save(), "the second run saves");
  }
  {
    PipelineCache cache;
    g_tests.check(cache.open(kFolder, owner()) && (cache.count() == kAll),
                  "the third run holds all of them");
    for (std::uint64_t id = 9000U; id < 9100U; ++id) {
      cache.keep(id, &id, sizeof(id));
    }
    g_tests.check((cache.count() == kAll) &&
                      (held_between(cache, kAll - 100U, kAll) == 100U) &&
                      (held_between(cache, kAll - 200U, kAll - 100U) == 0U),
                  "a hundred new ones take the place of the hundred that went "
                  "unused for longest");
    g_tests.check(cache.save(), "the third run saves");
  }
  PipelineCache cache;
  g_tests.check(cache.open(kFolder, owner()) && (cache.count() == kAll),
                "the fourth run holds as many");
  g_tests.check((held_between(cache, 9000U, 9100U) == 100U) &&
                    (held_between(cache, kAll - 100U, kAll) == 100U) &&
                    (held_between(cache, kAll - 200U, kAll - 100U) == 0U),
                "the save brought back none of those dropped");
}

/// EXPECTATION: two programs that opened the same file each keep what the
/// other added, and of a pipeline both have, the one that saved last does.
void check_two_programs() {
  start_over();
  g_tests.check(run_that_creates({1U}), "one pipeline is kept");
  PipelineCache first;
  PipelineCache second;
  g_tests.check(first.open(kFolder, owner()) && second.open(kFolder, owner()),
                "two programs open the file");
  static_cast<void>(create(first, 2U, "first's own"));
  static_cast<void>(create(first, 4U, "of both, by the first"));
  static_cast<void>(create(second, 3U, "second's own"));
  static_cast<void>(create(second, 4U, "of both, by the second"));
  g_tests.check(first.save() && second.save(), "both save");
  PipelineCache next;
  g_tests.check(next.open(kFolder, owner()) && (next.count() == 4U),
                "the next run holds what either had");
  g_tests.check(holds(next, 1U, small_form(1U)) &&
                    holds(next, 2U, "first's own") &&
                    holds(next, 3U, "second's own") &&
                    holds(next, 4U, "of both, by the second"),
                "each in its newest form");
}

/// EXPECTATION: a save leaves behind what another program's file holds
/// damaged, and takes the rest of it along.
void check_damage_is_not_taken_along() {
  start_over();
  PipelineCache second;
  g_tests.check(second.open(kFolder, owner()), "one program opens no file");
  g_tests.check(run_that_creates({1U, 2U}), "another keeps two pipelines");
  std::string file = file_bytes(kFile);
  file.back() = static_cast<char>(file.back() ^ 0x01);
  g_tests.check(put_file(kFile, file), "the second of them is damaged");
  static_cast<void>(create(second, 3U, "own"));
  g_tests.check(second.save(), "the first program saves after it");
  PipelineCache next;
  g_lines = LogLines{};
  g_tests.check(next.open(kFolder, owner()) && (next.count() == 2U) &&
                    holds(next, 1U, small_form(1U)) && holds(next, 3U, "own") &&
                    (g_lines.warnings == 0),
                "the next run holds what is whole of both");
}

/// EXPECTATION: a full file another program saved makes way for what this
/// one uses, and fills the rest.
void check_two_programs_past_the_limit() {
  start_over();
  PipelineCache second;
  g_tests.check(second.open(kFolder, owner()), "one program opens no file");
  {
    PipelineCache first;
    g_tests.check(first.open(kFolder, owner()), "another opens none either");
    for (std::uint64_t id = 0U; id < kMaxCachedPipelines; ++id) {
      first.keep(id, &id, sizeof(id));
    }
    g_tests.check(first.save(), "the other saves a full file");
  }
  static_cast<void>(create(second, 7000U, "own"));
  g_tests.check(second.save(), "the first saves after it");
  PipelineCache next;
  g_tests.check(next.open(kFolder, owner()) &&
                    (next.count() == kMaxCachedPipelines) &&
                    holds(next, 7000U, "own") &&
                    (next.request(0U) == sizeof(std::uint64_t)) &&
                    (next.request(kMaxCachedPipelines - 1U) == 0U),
                "the file holds its own pipeline and all but one of the "
                "other's");
}

/// EXPECTATION: a save that cannot put its file in place says so, leaves
/// nothing behind, and can be made again.
void check_failed_save() {
  start_over();
  std::error_code ec{};
  fs::create_directories(kFile, ec);
  PipelineCache cache;
  g_tests.check(!ec && cache.open(kFolder, owner()) && (cache.count() == 0U),
                "a folder in the file's place gives nothing");
  static_cast<void>(create(cache, 1U, "kept"));
  g_lines = LogLines{};
  g_tests.check(!cache.save() && ((g_lines.warnings + g_lines.errors) > 0),
                "a save that fails is told of");
  std::size_t entries = 0U;
  for (const fs::directory_entry &entry : fs::directory_iterator(kFolder, ec)) {
    static_cast<void>(entry);
    ++entries;
  }
  g_tests.check(entries == 1U, "a save that fails leaves nothing behind");
  fs::remove_all(kFile, ec);
  g_tests.check(cache.save() && cache.open(kFolder, owner()) &&
                    holds(cache, 1U, "kept"),
                "the same save can be made again");

  start_over();
  g_tests.check(put_file(kFolder, "a file where the folder goes"),
                "a file stands where the folder goes");
  g_tests.check(cache.open(kFolder, owner()), "the cache opens all the same");
  static_cast<void>(create(cache, 1U, "kept"));
  g_tests.check(!cache.save() &&
                    (file_bytes(kFolder) == "a file where the folder goes"),
                "a save with nowhere to go fails and touches nothing");
}

/// EXPECTATION: a closed cache hands out and takes nothing, writes nothing,
/// and still counts what is compiled.
void check_closed() {
  start_over();
  PipelineCache cache;
  g_tests.check(create(cache, 1U, "never kept").empty() &&
                    create(cache, 1U, "never kept").empty(),
                "a cache that never opened hands out nothing");
  g_tests.check((cache.count() == 0U) && (cache.counts().compiled == 2U) &&
                    (cache.counts().reused == 0U),
                "it takes nothing and counts what is compiled");
  std::error_code ec{};
  g_tests.check(cache.save() && !fs::exists(kFolder, ec), "it writes nothing");
  g_tests.check(cache.open(kFolder, owner()) && (cache.counts().compiled == 0U),
                "opening it starts the count over");
  static_cast<void>(create(cache, 1U, "lost"));
  cache.close();
  g_tests.check((cache.count() == 0U) && (cache.bytes() == 0U) &&
                    (cache.counts().compiled == 0U) && cache.save() &&
                    !fs::exists(kFolder, ec),
                "closing it forgets what was not saved");
}

/// EXPECTATION: a folder whose path does not fit whole is refused, never
/// cut to another one.
void check_folder_too_long() {
  start_over();
  PipelineCache cache;
  const std::string folder(1000U, 'f');
  g_tests.check(!cache.open(folder.c_str(), owner()) && (g_lines.warnings == 1),
                "a path that does not fit is refused");
  g_tests.check(!cache.open(nullptr, owner()), "no folder is refused");
  static_cast<void>(create(cache, 1U, "never kept"));
  g_tests.check((cache.count() == 0U) && cache.save(),
                "a refused cache is closed");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_line, nullptr)) {
    g_tests.fail("the log takes a sink");
    return g_tests.finish("pipeline_cache_test");
  }
  check_kept_between_runs();
  check_nothing_new_writes_nothing();
  check_newest_form_wins();
  check_changed_owner();
  check_each_gpu_keeps_its_own();
  check_every_damaged_byte();
  check_every_cut();
  check_one_damaged_pipeline();
  check_most_pipelines();
  check_most_bytes();
  check_longest_unused_goes_first();
  check_two_programs();
  check_damage_is_not_taken_along();
  check_two_programs_past_the_limit();
  check_failed_save();
  check_closed();
  check_folder_too_long();
  std::error_code ec{};
  fs::remove_all(kFolder, ec);
  engine::core::log_unregister_sink(&count_line, nullptr);
  engine::core::shutdown_logging();
  return g_tests.finish("pipeline_cache_test");
}
