// Finds the directories and files an application ships with, such as the
// engine content root, a bundled sample project and the tools it runs. A
// packaged application keeps them inside its own directory. A macOS
// development build is an .app bundle that the build places next to
// those directories, so they are also looked for beside the bundle.

#pragma once

#include <cstddef>

namespace engine::core {

/// Writes to `out` the directory that holds a macOS application bundle,
/// given the bundle's resource directory as `appDir`
/// (".../Name.app/Contents/Resources", with or without a trailing slash).
/// The result has no trailing slash.
/// Returns false, with `out` empty, when `appDir` is not a bundle's
/// resource directory or the result does not fit `capacity`.
/// Only compares strings and never touches the filesystem, so it behaves
/// the same on every platform.
bool app_bundle_parent_dir(const char *appDir, char *out,
                           std::size_t capacity) noexcept;

/// Finds the directory `relativePath` that ships with the application and
/// writes the first one that exists to `out`. Two places are tried in order:
/// 1. the directory the executable runs from (platform_get_app_dir), which
///    is a packaged bundle's resources, or the executable's own directory
///    on other platforms;
/// 2. the directory that holds the bundle, where a macOS development build
///    finds the content the build copied next to its .app.
/// A candidate whose path does not fit `capacity` is skipped with a logged
/// warning; it is never truncated.
/// Returns false, with `out` empty, when no candidate exists, or when
/// `relativePath` is empty or absolute. Reads the filesystem and may run on
/// any thread.
bool find_app_content_dir(const char *relativePath, char *out,
                          std::size_t capacity) noexcept;

/// Finds the file `relativePath` that ships with the application, such as
/// a tool it runs, in the places find_app_content_dir tries and in the
/// same order, and writes the first that exists to `out`. Fails as
/// find_app_content_dir does.
bool find_app_content_file(const char *relativePath, char *out,
                           std::size_t capacity) noexcept;

} // namespace engine::core
