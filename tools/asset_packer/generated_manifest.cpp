// Implements the packer's generated-source certification: reads
// the directory's generated.manifest and compares the listed size and
// FNV-1a 64 hash against the bytes about to be cooked.

#include "generated_manifest.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "engine/content/cook_contract.h"
#include "engine/core/file_read.h"
#include "engine/core/hash.h"
#include "engine/core/json.h"
#include "engine/core/nothrow_buffer.h"

namespace {

constexpr std::uint64_t kManifestSchema = 1U;

void format_message(char *message, std::size_t capacity, const char *what,
                    const char *path) {
  if ((message == nullptr) || (capacity == 0U)) {
    return;
  }
  std::snprintf(message, capacity, "%s: %s", what, path);
}

} // namespace

bool generated_source_certified(const char *path, std::uint64_t contentHash,
                                char *message, std::size_t messageCapacity) {
  if (path == nullptr) {
    return false;
  }
  const std::filesystem::path sourcePath(path);
  std::filesystem::path directory = sourcePath.parent_path();
  if (directory.empty()) {
    directory = ".";
  }
  engine::core::NothrowBuffer<char> text{};
  std::size_t size = 0U;
  const engine::core::FileReadResult read = engine::core::read_whole_file(
      (directory / engine::content::kGeneratedManifestName).string().c_str(),
      &text, &size);
  if (read == engine::core::FileReadResult::Absent) {
    return true; // not a generated directory
  }
  if (read != engine::core::FileReadResult::Ok) {
    format_message(message, messageCapacity,
                   "generated manifest unreadable (interrupted publish; "
                   "re-run the generator)",
                   path);
    return false;
  }

  engine::core::JsonParser parser{};
  const engine::core::JsonValue *root = nullptr;
  if (!parser.parse(text.data(), size) || ((root = parser.root()) == nullptr) ||
      (root->type != engine::core::JsonValue::Type::Object)) {
    format_message(message, messageCapacity,
                   "generated manifest is not a JSON object (re-run the "
                   "generator)",
                   path);
    return false;
  }
  const engine::core::JsonValue *schema =
      parser.get_object_field(*root, "schema");
  std::uint64_t schemaValue = 0U;
  if ((schema == nullptr) || !parser.as_uint64(*schema, &schemaValue) ||
      (schemaValue != kManifestSchema)) {
    format_message(message, messageCapacity,
                   "generated manifest schema unsupported (re-run this "
                   "tree's generator)",
                   path);
    return false;
  }
  const engine::core::JsonValue *files =
      parser.get_object_field(*root, "files");
  if ((files == nullptr) ||
      (files->type != engine::core::JsonValue::Type::Object)) {
    format_message(message, messageCapacity,
                   "generated manifest lacks its file table (re-run the "
                   "generator)",
                   path);
    return false;
  }
  const std::string name = sourcePath.filename().string();
  const engine::core::JsonValue *entry =
      parser.get_object_field(*files, name.c_str());
  if (entry == nullptr) {
    return true; // hand-authored neighbour of a generated set
  }
  const engine::core::JsonValue *bytes =
      parser.get_object_field(*entry, "bytes");
  const engine::core::JsonValue *hash =
      parser.get_object_field(*entry, "fnv1a64");
  std::uint64_t listedBytes = 0U;
  char hashText[17] = {};
  std::uint64_t listedHash = 0U;
  if ((bytes == nullptr) || (hash == nullptr) ||
      !parser.as_uint64(*bytes, &listedBytes) ||
      !parser.copy_string(*hash, hashText, sizeof(hashText)) ||
      !engine::core::parse_hex_u64(hashText, std::strlen(hashText),
                                   &listedHash)) {
    format_message(message, messageCapacity,
                   "generated manifest entry malformed (re-run the "
                   "generator)",
                   path);
    return false;
  }
  std::error_code sizeError{};
  const std::uintmax_t actualBytes =
      std::filesystem::file_size(sourcePath, sizeError);
  if (sizeError || (actualBytes != listedBytes) ||
      (contentHash != listedHash)) {
    const std::string what =
        name + " is not as generated.manifest beside it lists it: a mixed "
               "generation from an interrupted publish, or an edit since; run "
               "its generator again, or, if you edited it, delete its entry "
               "there";
    format_message(message, messageCapacity, what.c_str(), path);
    return false;
  }
  return true;
}
