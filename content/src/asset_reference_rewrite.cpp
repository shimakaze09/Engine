// Implements rewrite_document_paths, declared in asset_references.h: the
// document scanner finds each path a document names, and the rewrite
// splices the mapped ones into a copy of the text, byte for byte
// elsewhere.

#include <cstring>
#include <new>
#include <utility>

#include "engine/content/asset_references.h"
#include "engine/core/json_escape.h"

namespace engine::content {
namespace {

/// The longest path a mapper may write; a catalogued path fits.
constexpr std::size_t kMaxMappedPath = 260U;

/// Appends escaped bytes to `out` while there is room, and counts them
/// whether or not there is.
struct Splicer final {
  char *out = nullptr;
  std::size_t capacity = 0U;
  std::size_t written = 0U;
};

bool splice_bytes(const char *bytes, std::size_t size, void *user) noexcept {
  Splicer &splicer = *static_cast<Splicer *>(user);
  if ((splicer.out != nullptr) &&
      (splicer.written + size <= splicer.capacity)) {
    std::memcpy(splicer.out + splicer.written, bytes, size);
  }
  splicer.written += size;
  return true;
}

/// One pass over the document: counts the output's size, and fills it
/// once `splicer.out` is set. `cursor` is the next input byte not yet
/// copied.
struct RewritePass final {
  DocumentPathMapper map = nullptr;
  void *userData = nullptr;
  Splicer splicer{};
  const char *cursor = nullptr;
  std::size_t rewritten = 0U;
  bool failed = false;
};

void rewrite_one(const DocumentReference &reference, void *user) noexcept {
  RewritePass &pass = *static_cast<RewritePass *>(user);
  char mapped[kMaxMappedPath] = {};
  if (pass.failed || reference.isRef || (reference.sourceBegin == nullptr) ||
      (reference.sourceBegin < pass.cursor) ||
      !pass.map(reference.text, mapped, sizeof(mapped), pass.userData)) {
    return;
  }
  if (std::memchr(mapped, '\0', sizeof(mapped)) == nullptr) {
    pass.failed = true;
    return;
  }
  splice_bytes(pass.cursor,
               static_cast<std::size_t>(reference.sourceBegin - pass.cursor),
               &pass.splicer);
  static_cast<void>(core::json_escape(mapped, &splice_bytes, &pass.splicer));
  pass.cursor = reference.sourceEnd;
  ++pass.rewritten;
}

/// Runs one pass; false when the text is not JSON or a mapping failed.
bool run_pass(const char *text, std::size_t size, RewritePass *pass) noexcept {
  pass->cursor = text;
  if (!scan_document_references(text, size, &rewrite_one, pass) ||
      pass->failed) {
    return false;
  }
  splice_bytes(pass->cursor,
               static_cast<std::size_t>((text + size) - pass->cursor),
               &pass->splicer);
  return true;
}

} // namespace

bool rewrite_document_paths(const char *text, std::size_t size,
                            DocumentPathMapper map, void *userData,
                            RewrittenDocument *out) noexcept {
  if ((text == nullptr) || (map == nullptr) || (out == nullptr)) {
    return false;
  }
  RewritePass counting{};
  counting.map = map;
  counting.userData = userData;
  if (!run_pass(text, size, &counting)) {
    return false;
  }
  const std::size_t length = counting.splicer.written;
  std::unique_ptr<char[]> buffer(new (std::nothrow) char[length + 1U]);
  if (buffer == nullptr) {
    return false;
  }
  RewritePass filling{};
  filling.map = map;
  filling.userData = userData;
  filling.splicer.out = buffer.get();
  filling.splicer.capacity = length;
  // The mapper answers the same way twice, so the second pass writes
  // exactly the bytes the first one counted.
  if (!run_pass(text, size, &filling) || (filling.splicer.written != length)) {
    return false;
  }
  buffer[length] = '\0';
  out->text = std::move(buffer);
  out->size = length;
  out->rewritten = filling.rewritten;
  return true;
}

} // namespace engine::content
