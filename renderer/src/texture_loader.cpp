// Implements texture loader behavior for the Engine renderer system.

#include "engine/renderer/texture_loader.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

#include "engine/content/import_settings_resolve.h"
#include "engine/core/cvar.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"
#include "engine/math/interpolation.h"
#include "engine/math/vec3.h"
#include "engine/renderer/render_device.h"
#include "texture_handle_codec.h"

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdisabled-macro-expansion"
#pragma clang diagnostic ignored "-Wcast-align"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wdouble-promotion"
#pragma clang diagnostic ignored "-Wcomma"
#pragma clang diagnostic ignored "-Wsign-conversion"
#pragma clang diagnostic ignored "-Wmissing-prototypes"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wcast-qual"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4244) // conversion from 'int' to 'short'
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

// stb tells a format by the bytes, whatever the file is called, so a decoder
// built in is reached by any file named .png. These four are the formats of
// the asset type table that stb knows; the packer's stb_impl.cpp builds the
// same ones.
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_TGA
#define STBI_ONLY_HDR
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include <stb_image.h>

#ifdef __clang__
#pragma clang diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace engine::renderer {

namespace {

// Every slot the handle's slot field can name; slot 0 is the invalid
// handle. asset_database.cpp checks this holds the whole material texture
// table with room over for the sky, captures and character textures.
constexpr std::size_t kMaxTextureSlots = std::size_t{1}
                                         << texture_handle_detail::kSlotBits;
constexpr std::size_t kMaxPathLen = 260U;
constexpr std::int32_t kHdrCubemapChannels = 3;
constexpr std::int32_t kMaxCubemapFaceSize = 4096;
constexpr double kPi = 3.14159265358979323846264338327950288;

/// Turns anisotropic sampling on for mipmapped content textures. Off by
/// default: which quality tier turns it on is the quality tiers' call.
constexpr const char *kAnisotropicFilteringCvar = "r_anisotropic_filtering";

/// The filter a content texture with a mip chain samples by.
TextureFilter mipmapped_filter() noexcept {
  return core::cvar_get_bool(kAnisotropicFilteringCvar, false)
             ? TextureFilter::Anisotropic
             : TextureFilter::LinearMipmap;
}

/// Maps an stb channel count onto the engine 8-bit texel format.
TextureFormat ldr_format_for_channels(int channels) noexcept {
  switch (channels) {
  case 1:
    return TextureFormat::R8;
  case 2:
    return TextureFormat::RG8;
  case 3:
    return TextureFormat::RGB8;
  default:
    return TextureFormat::RGBA8;
  }
}

/// Maps an stb channel count onto the engine half-float texel format.
TextureFormat hdr_format_for_channels(int channels) noexcept {
  switch (channels) {
  case 1:
    return TextureFormat::R16F;
  case 2:
    return TextureFormat::RG16F;
  case 3:
    return TextureFormat::RGB16F;
  default:
    return TextureFormat::RGBA16F;
  }
}

struct TextureSlot final {
  DeviceTextureHandle device{};
  std::uint32_t generation = 1U;
  bool occupied = false;
  bool hdr = false;
  bool cubemap = false;
  // External slots alias a device texture owned elsewhere (e.g. a scene
  // capture target); the texture system never destroys their object.
  bool external = false;
  // The colour space came from the texture's import settings, not from
  // the slot that asked for it.
  bool colorSpaceAuthored = false;
  // Texels across and down its top mip (a cubemap's face); 0 for an
  // external slot, whose size its owner knows.
  int width = 0;
  int height = 0;
  std::array<char, kMaxPathLen> path{};
};

struct TextureSystemState final {
  bool initialized = false;
  std::array<TextureSlot, kMaxTextureSlots> slots{};
};

TextureSystemState g_texState{};


/// Builds an externally visible handle for a live texture slot.
TextureHandle make_texture_handle(std::size_t slotIndex) noexcept {
  if ((slotIndex == 0U) || (slotIndex >= kMaxTextureSlots)) {
    return kInvalidTextureHandle;
  }

  const TextureSlot &slot = g_texState.slots[slotIndex];
  return texture_handle_detail::make_handle(slotIndex, slot.generation);
}

/// Resets a texture slot while preserving stale-handle invalidation.
void reset_texture_slot(TextureSlot &slot) noexcept {
  const std::uint32_t generation =
      texture_handle_detail::next_generation(slot.generation);
  slot = TextureSlot{};
  slot.device = kInvalidDeviceTexture;
  slot.generation = generation;
}

/// Copies a texture VFS path into a fixed-size slot field.
void safe_copy_path(char *dst, std::size_t dstSize, const char *src) noexcept {
  core::copy_string(dst, dstSize, src);
}

/// What a texture brings to the slot it lands in.
struct SlotFill final {
  DeviceTextureHandle device{};
  int width = 0;
  int height = 0;
  bool hdr = false;
  bool cubemap = false;
  bool external = false;
  bool colorSpaceAuthored = false;
  const char *path = "";
};

/// Marks `slot` occupied by `fill`, keeping its generation.
void occupy_texture_slot(TextureSlot &slot, const SlotFill &fill) noexcept {
  slot.device = fill.device;
  slot.occupied = true;
  slot.hdr = fill.hdr;
  slot.cubemap = fill.cubemap;
  slot.external = fill.external;
  slot.colorSpaceAuthored = fill.colorSpaceAuthored;
  slot.width = fill.width;
  slot.height = fill.height;
  safe_copy_path(slot.path.data(), slot.path.size(), fill.path);
}

/// Finds a free texture slot; slot 0 is reserved as the invalid handle.
std::size_t find_free_texture_slot() noexcept {
  for (std::size_t i = 1U; i < kMaxTextureSlots; ++i) {
    if (!g_texState.slots[i].occupied) {
      return i;
    }
  }

  return 0U;
}

TextureSlot *lookup_texture_slot(TextureHandle handle,
                                 std::size_t *outSlotIndex = nullptr) noexcept {
  if (!g_texState.initialized || handle == kInvalidTextureHandle) {
    return nullptr;
  }

  const std::uint32_t slotIndex = texture_handle_detail::slot_index(handle);
  const std::uint32_t generation = texture_handle_detail::generation(handle);
  if ((slotIndex == 0U) || (slotIndex >= kMaxTextureSlots) ||
      (generation == 0U) || !g_texState.slots[slotIndex].occupied ||
      (g_texState.slots[slotIndex].generation != generation)) {
    return nullptr;
  }

  if (outSlotIndex != nullptr) {
    *outSlotIndex = static_cast<std::size_t>(slotIndex);
  }
  return &g_texState.slots[slotIndex];
}

} // namespace

bool texture_input_size_fits_stb(std::size_t fileSize,
                                 int *outStbSize) noexcept {
  if ((outStbSize == nullptr) ||
      (fileSize > static_cast<std::size_t>(std::numeric_limits<int>::max()))) {
    return false;
  }

  *outStbSize = static_cast<int>(fileSize);
  return true;
}

namespace {

// Decoded-image budgets, enforced from the encoded header
// before any full decode — file size is no proxy for decoded size, since
// a compressible or hostile header can expand far beyond its bytes on
// disk. 16384 matches the common GL max texture size; 512 MiB bounds one
// decoded image (a 16k x 8k RGBA8, or an 8k x 4k RGBA32F HDR); the
// equirect conversion's transient total is bounded by construction at
// this cap plus the kMaxCubemapFaceSize six-face footprint (~1.5 GiB).
constexpr int kMaxDecodedTextureDimension = 16384;
constexpr std::uint64_t kMaxDecodedTextureBytes = 512ULL << 20U;

/// Logs one texture diagnostic with its path carried in the record.
void log_texture_path_error(const char *path, const char *reason) noexcept {
  core::log_path_diagnostic(core::LogLevel::Error, core::LogChannel::Renderer,
                            path, reason);
}

/// False, with one diagnostic naming the device's capacity, when the device
/// keeps a texture table and it has no room: checked before the file is
/// read, so a texture the device cannot hold costs no decode or upload.
bool device_has_texture_room(const RenderDevice *dev,
                             const char *path) noexcept {
  if ((dev == nullptr) || (dev->texture_slots_free == nullptr) ||
      (dev->texture_slots_free() > 0U)) {
    return true;
  }
  char reason[128] = {};
  std::snprintf(reason, sizeof(reason),
                "not loaded: the GPU texture table is full (%u textures)",
                static_cast<unsigned>(dev->caps.maxTextures));
  log_texture_path_error(path, reason);
  return false;
}

/// Logs one decode-budget rejection with the offending numbers.
void log_decode_budget_rejection(const char *label, const char *reason,
                                 long long a, long long b) noexcept {
  char message[640] = {};
  std::snprintf(message, sizeof(message),
                "texture exceeds the decode budget (%s: %lld vs %lld): %s",
                reason, a, b, (label != nullptr) ? label : "(null)");
  core::log_message(core::LogLevel::Error, "renderer", message);
}

} // namespace

bool texture_decode_within_budget(const unsigned char *encodedBytes,
                                  int encodedByteCount, bool decodeAsHdr,
                                  int forcedChannels, const char *label,
                                  std::uint64_t *outDecodedBytes) noexcept {
  if (outDecodedBytes != nullptr) {
    *outDecodedBytes = 0ULL;
  }

  int width = 0;
  int height = 0;
  int channels = 0;
  if ((encodedBytes == nullptr) || (encodedByteCount <= 0) ||
      (stbi_info_from_memory(encodedBytes, encodedByteCount, &width, &height,
                             &channels) == 0) ||
      (width <= 0) || (height <= 0) || (channels <= 0)) {
    char message[640] = {};
    std::snprintf(message, sizeof(message),
                  "texture is not a PNG, JPEG, TGA or HDR picture: %s",
                  (label != nullptr) ? label : "(null)");
    core::log_message(core::LogLevel::Error, "renderer", message);
    return false;
  }

  if ((width > kMaxDecodedTextureDimension) ||
      (height > kMaxDecodedTextureDimension)) {
    log_decode_budget_rejection(
        label, "dimension", (width > height) ? width : height,
        kMaxDecodedTextureDimension);
    return false;
  }

  // Dimensions are capped above, so the 64-bit products cannot overflow.
  const int decodedChannels = (forcedChannels > 0) ? forcedChannels : channels;
  const std::uint64_t texels =
      static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
  const std::uint64_t bytesPerTexel =
      static_cast<std::uint64_t>(decodedChannels) *
      (decodeAsHdr ? sizeof(float) : sizeof(unsigned char));
  const std::uint64_t decodedBytes = texels * bytesPerTexel;
  if (decodedBytes > kMaxDecodedTextureBytes) {
    log_decode_budget_rejection(label, "decoded bytes",
                                static_cast<long long>(decodedBytes),
                                static_cast<long long>(kMaxDecodedTextureBytes));
    return false;
  }

  if (outDecodedBytes != nullptr) {
    *outDecodedBytes = decodedBytes;
  }
  return true;
}

namespace {

int clamp_int(int value, int minValue, int maxValue) noexcept {
  if (value < minValue) {
    return minValue;
  }
  if (value > maxValue) {
    return maxValue;
  }
  return value;
}

float clamp_float(float value, float minValue, float maxValue) noexcept {
  if (value < minValue) {
    return minValue;
  }
  if (value > maxValue) {
    return maxValue;
  }
  return value;
}

int wrap_index(int value, int count) noexcept {
  int result = value % count;
  if (result < 0) {
    result += count;
  }
  return result;
}

using math::Vec3;

/// Unit direction through a cubemap texel for equirect resampling.
Vec3 cube_face_direction(int face, float u, float v) noexcept {
  switch (face) {
  case 0:
    return math::normalize(Vec3(1.0F, -v, -u));
  case 1:
    return math::normalize(Vec3(-1.0F, -v, u));
  case 2:
    return math::normalize(Vec3(u, 1.0F, v));
  case 3:
    return math::normalize(Vec3(u, -1.0F, -v));
  case 4:
    return math::normalize(Vec3(u, -v, 1.0F));
  default:
    return math::normalize(Vec3(-u, -v, -1.0F));
  }
}

float sample_equirect_channel(const float *pixels, int width, int height,
                              double u, double v, int channel) noexcept {
  u -= std::floor(u);
  const double clampedV = (v < 0.0) ? 0.0 : ((v > 1.0) ? 1.0 : v);

  const double sourceX = u * static_cast<double>(width) - 0.5;
  const double sourceY = clampedV * static_cast<double>(height) - 0.5;
  const int x0 = static_cast<int>(std::floor(sourceX));
  const int y0 = static_cast<int>(std::floor(sourceY));
  const int x1 = x0 + 1;
  const int y1 = y0 + 1;
  const float tx = static_cast<float>(sourceX - static_cast<double>(x0));
  const float ty = static_cast<float>(sourceY - static_cast<double>(y0));

  const int wrappedX0 = wrap_index(x0, width);
  const int wrappedX1 = wrap_index(x1, width);
  const int clampedY0 = clamp_int(y0, 0, height - 1);
  const int clampedY1 = clamp_int(y1, 0, height - 1);

  const auto pixel_at = [pixels, width](int x, int y, int c) noexcept {
    const std::size_t idx =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
         static_cast<std::size_t>(x)) *
            static_cast<std::size_t>(kHdrCubemapChannels) +
        static_cast<std::size_t>(c);
    return pixels[idx];
  };

  const float c00 = pixel_at(wrappedX0, clampedY0, channel);
  const float c10 = pixel_at(wrappedX1, clampedY0, channel);
  const float c01 = pixel_at(wrappedX0, clampedY1, channel);
  const float c11 = pixel_at(wrappedX1, clampedY1, channel);
  const float cx0 = math::lerp(c00, c10, tx);
  const float cx1 = math::lerp(c01, c11, tx);
  return math::lerp(cx0, cx1, ty);
}

void sample_equirect_direction(const float *pixels, int width, int height,
                               Vec3 direction, float *outRgb) noexcept {
  const double theta = std::atan2(static_cast<double>(direction.z),
                                  static_cast<double>(direction.x));
  const double u = (theta / (2.0 * kPi)) + 0.5;
  const double v =
      std::acos(static_cast<double>(clamp_float(direction.y, -1.0F, 1.0F))) /
      kPi;

  for (int channel = 0; channel < kHdrCubemapChannels; ++channel) {
    outRgb[channel] =
        sample_equirect_channel(pixels, width, height, u, v, channel);
  }
}

bool allocate_equirect_cubemap_faces(
    const float *pixels, int width, int height, std::int32_t faceSize,
    std::array<std::unique_ptr<float[]>, 6> &faces) noexcept {
  if ((pixels == nullptr) || (width <= 0) || (height <= 0) || (faceSize <= 0) ||
      (faceSize > kMaxCubemapFaceSize)) {
    return false;
  }

  const auto faceSizeU = static_cast<std::size_t>(faceSize);
  const std::size_t maxSize = std::numeric_limits<std::size_t>::max();
  if (faceSizeU > (maxSize / faceSizeU) ||
      (faceSizeU * faceSizeU) >
          (maxSize / static_cast<std::size_t>(kHdrCubemapChannels))) {
    return false;
  }

  const std::size_t texelCount = faceSizeU * faceSizeU;
  const std::size_t floatCount =
      texelCount * static_cast<std::size_t>(kHdrCubemapChannels);

  for (auto &face : faces) {
    face.reset(new (std::nothrow) float[floatCount]);
    if (face == nullptr) {
      return false;
    }
  }

  for (int face = 0; face < 6; ++face) {
    float *dst = faces[static_cast<std::size_t>(face)].get();
    for (std::int32_t y = 0; y < faceSize; ++y) {
      const float v = (2.0F * (static_cast<float>(y) + 0.5F) /
                       static_cast<float>(faceSize)) -
                      1.0F;
      for (std::int32_t x = 0; x < faceSize; ++x) {
        const float u = (2.0F * (static_cast<float>(x) + 0.5F) /
                         static_cast<float>(faceSize)) -
                        1.0F;
        const Vec3 dir = cube_face_direction(face, u, v);
        const std::size_t dstIdx =
            (static_cast<std::size_t>(y) * faceSizeU +
             static_cast<std::size_t>(x)) *
            static_cast<std::size_t>(kHdrCubemapChannels);
        sample_equirect_direction(pixels, width, height, dir, &dst[dstIdx]);
      }
    }
  }

  return true;
}

} // namespace

/// Initializes the owning system for texture system.
bool initialize_texture_system() noexcept {
  if (g_texState.initialized) {
    return true;
  }
  // Registered once; a later initialize finds it present, which is not a
  // failure.
  static_cast<void>(core::cvar_register_bool(
      kAnisotropicFilteringCvar, false,
      "Sample mipmapped content textures anisotropically (applies to "
      "textures loaded after the change)"));

  g_texState.initialized = true;
  return true;
}

/// Shuts down the owning system for texture system. The registry owns the
/// device object of every non-external slot, so it must close while the
/// device is live: engine::shutdown closes it before the renderer releases
/// the device. A close that finds no device still empties the registry but
/// reports the textures it could no longer release, because a backend that
/// does not reclaim children on device teardown would leak them.
void shutdown_texture_system() noexcept {
  if (!g_texState.initialized) {
    return;
  }

  const RenderDevice *dev = render_device();
  const bool canRelease = (dev != nullptr) && (dev->destroy_texture != nullptr);
  std::size_t unreleased = 0U;
  for (std::size_t i = 0U; i < kMaxTextureSlots; ++i) {
    if (g_texState.slots[i].occupied &&
        (g_texState.slots[i].device != kInvalidDeviceTexture) &&
        !g_texState.slots[i].external) {
      if (canRelease) {
        dev->destroy_texture(g_texState.slots[i].device);
      } else {
        ++unreleased;
      }
    }
    reset_texture_slot(g_texState.slots[i]);
  }

  if (unreleased != 0U) {
    char message[160] = {};
    std::snprintf(message, sizeof(message),
                  "texture registry closed after the render device: %zu "
                  "owned texture(s) could not be released by their owner",
                  unreleased);
    core::log_message(core::LogLevel::Warning, "renderer", message);
  }

  g_texState.initialized = false;
}

namespace {

/// The import settings of the texture at `virtualPath`, from its sidecar.
/// A texture with no sidecar, no settings or a sidecar that will not read
/// (which the reader logs) loads at the defaults: the image still shows.
content::TextureImportSettings
texture_import_settings(const char *virtualPath) noexcept {
  char osPath[1024] = {};
  content::ResolvedImportSettings resolved{};
  if (core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath)) &&
      content::resolve_import_settings(osPath, &resolved)) {
    return resolved.texture;
  }
  return content::TextureImportSettings{};
}

} // namespace

std::int64_t texture_input_write_time(const char *virtualPath) noexcept {
  if (virtualPath == nullptr) {
    return 0;
  }
  const std::int64_t image = core::vfs_file_mtime(virtualPath);
  char osPath[1024] = {};
  if ((image == 0) ||
      !core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath))) {
    return image;
  }
  // The texture's settings live in its own sidecar or an enclosing
  // folder's, so an edit to any of them reloads it as an edited image does.
  const std::int64_t settings = content::import_settings_write_time(osPath);
  return (settings > image) ? settings : image;
}

bool texture_color_space_authored(TextureHandle handle) noexcept {
  const TextureSlot *slot = lookup_texture_slot(handle);
  return (slot != nullptr) && slot->colorSpaceAuthored;
}

TextureHandle load_texture(const char *virtualPath,
                           TextureColorSpace space) noexcept {
  if ((virtualPath == nullptr) || !g_texState.initialized) {
    return kInvalidTextureHandle;
  }

  const std::size_t freeSlot = find_free_texture_slot();
  if (freeSlot == 0U) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "texture registry full");
    return kInvalidTextureHandle;
  }

  if (!device_has_texture_room(render_device(), virtualPath)) {
    return kInvalidTextureHandle;
  }

  void *fileData = nullptr;
  std::size_t fileSize = 0U;
  if (!core::vfs_read_binary(virtualPath, &fileData, &fileSize)) {
    log_texture_path_error(virtualPath, "failed to read texture file");
    return kInvalidTextureHandle;
  }

  if ((fileData == nullptr) || (fileSize == 0U)) {
    if (fileData != nullptr) {
      core::vfs_free(fileData);
    }
    log_texture_path_error(virtualPath, "texture file is empty");
    return kInvalidTextureHandle;
  }

  const content::TextureImportSettings settings =
      texture_import_settings(virtualPath);
  const bool colorSpaceAuthored =
      settings.colorSpace != content::TextureColorSpaceSetting::Auto;
  if (colorSpaceAuthored) {
    space = (settings.colorSpace == content::TextureColorSpaceSetting::Srgb)
                ? TextureColorSpace::Srgb
                : TextureColorSpace::Linear;
  }
  const TextureWrap wrap = (settings.wrap == content::TextureWrapSetting::Clamp)
                               ? TextureWrap::ClampEdge
                               : TextureWrap::Repeat;
  const bool nearest =
      settings.filter == content::TextureFilterSetting::Nearest;

  const auto *fileBytes = static_cast<const unsigned char *>(fileData);
  int width = 0;
  int height = 0;
  int channels = 0;
  bool isHdr = false;
  DeviceTextureHandle deviceTexture{};
  int stbFileSize = 0;
  if (!texture_input_size_fits_stb(fileSize, &stbFileSize)) {
    core::vfs_free(fileData);
    log_texture_path_error(virtualPath, "texture file is too large");
    return kInvalidTextureHandle;
  }

  // Reject over-budget decodes from the header, before stb
  // allocates the full decoded image.
  const bool decodeAsHdr = stbi_is_hdr_from_memory(fileBytes, stbFileSize) != 0;
  // An sRGB texture is expanded to RGBA8, the one 8-bit format devices
  // sample as sRGB, so its budget is checked at four channels; a data
  // texture keeps its channel count.
  const bool srgb = !decodeAsHdr && (space == TextureColorSpace::Srgb);
  const int desiredChannels = srgb ? 4 : 0;
  if (!texture_decode_within_budget(fileBytes, stbFileSize, decodeAsHdr,
                                    desiredChannels, virtualPath, nullptr)) {
    core::vfs_free(fileData);
    return kInvalidTextureHandle;
  }

  if (decodeAsHdr) {
      float *pixels = stbi_loadf_from_memory(
        fileBytes, stbFileSize, &width, &height, &channels, 0);
    core::vfs_free(fileData);

    if (pixels == nullptr) {
      log_texture_path_error(virtualPath, "failed to decode HDR texture");
      return kInvalidTextureHandle;
    }

    const RenderDevice *dev = render_device();
    if (dev != nullptr && dev->create_texture != nullptr) {
      TextureDesc desc{};
      desc.kind = TextureKind::Tex2D;
      desc.format = hdr_format_for_channels(channels);
      desc.width = width;
      desc.height = height;
      desc.mipLevels = 1;
      desc.filter = nearest ? TextureFilter::Nearest : TextureFilter::Linear;
      desc.wrap = wrap;
      desc.pixelData = TexelData::F32;
      desc.pixels = pixels;
      deviceTexture = dev->create_texture(desc);
    }
    stbi_image_free(pixels);
    isHdr = true;
  } else {
    unsigned char *pixels = stbi_load_from_memory(
        fileBytes, stbFileSize, &width, &height, &channels, desiredChannels);
    if (srgb) {
      channels = 4;
    }
    core::vfs_free(fileData);

    if (pixels == nullptr) {
      log_texture_path_error(virtualPath, "failed to decode texture");
      return kInvalidTextureHandle;
    }

    const RenderDevice *dev = render_device();
    if (dev != nullptr && dev->create_texture != nullptr) {
      TextureDesc desc{};
      desc.kind = TextureKind::Tex2D;
      desc.format = ldr_format_for_channels(channels);
      desc.width = width;
      desc.height = height;
      // A full generated chain unless the settings turn it off.
      desc.mipLevels = settings.generateMips ? 0 : 1;
      desc.filter = nearest                 ? TextureFilter::Nearest
                    : settings.generateMips ? mipmapped_filter()
                                            : TextureFilter::Linear;
      desc.wrap = wrap;
      desc.pixelData = TexelData::U8;
      desc.srgb = srgb;
      desc.pixels = pixels;
      deviceTexture = dev->create_texture(desc);
    }
    stbi_image_free(pixels);
  }

  if (deviceTexture == kInvalidDeviceTexture) {
    log_texture_path_error(virtualPath, "failed to create GPU texture");
    return kInvalidTextureHandle;
  }

  occupy_texture_slot(g_texState.slots[freeSlot],
                      {.device = deviceTexture, .width = width,
                       .height = height, .hdr = isHdr,
                       .colorSpaceAuthored = colorSpaceAuthored,
                       .path = virtualPath});

  return make_texture_handle(freeSlot);
}

/// Loads the requested resource for hdr equirect cubemap.
TextureHandle load_hdr_equirect_cubemap(const char *virtualPath,
                                        std::int32_t faceSize) noexcept {
  if ((virtualPath == nullptr) || !g_texState.initialized || (faceSize <= 0) ||
      (faceSize > kMaxCubemapFaceSize)) {
    return kInvalidTextureHandle;
  }

  const std::size_t freeSlot = find_free_texture_slot();
  if (freeSlot == 0U) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "texture registry full");
    return kInvalidTextureHandle;
  }

  if (!device_has_texture_room(render_device(), virtualPath)) {
    return kInvalidTextureHandle;
  }

  void *fileData = nullptr;
  std::size_t fileSize = 0U;
  if (!core::vfs_read_binary(virtualPath, &fileData, &fileSize)) {
    log_texture_path_error(virtualPath, "failed to read HDR equirect texture file");
    return kInvalidTextureHandle;
  }

  if ((fileData == nullptr) || (fileSize == 0U)) {
    if (fileData != nullptr) {
      core::vfs_free(fileData);
    }
    log_texture_path_error(virtualPath, "HDR equirect texture file is empty");
    return kInvalidTextureHandle;
  }

  const auto *fileBytes = static_cast<const unsigned char *>(fileData);
  int stbFileSize = 0;
  if (!texture_input_size_fits_stb(fileSize, &stbFileSize)) {
    core::vfs_free(fileData);
    log_texture_path_error(virtualPath, "HDR equirect texture file is too large");
    return kInvalidTextureHandle;
  }

  if (stbi_is_hdr_from_memory(fileBytes, stbFileSize) == 0) {
    core::vfs_free(fileData);
    log_texture_path_error(virtualPath, "equirect cubemap import requires an HDR texture");
    return kInvalidTextureHandle;
  }

  // The conversion holds the decoded source and six faces at once.
  // The source decode is budgeted here from the header; faceSize is
  // already capped at kMaxCubemapFaceSize above, so the transient total is
  // bounded by construction at kMaxDecodedTextureBytes source + ~1.5 GiB
  // faces — no separate total check can trip while both caps hold.
  if (!texture_decode_within_budget(fileBytes, stbFileSize, true,
                                    kHdrCubemapChannels, virtualPath,
                                    nullptr)) {
    core::vfs_free(fileData);
    return kInvalidTextureHandle;
  }

  int width = 0;
  int height = 0;
  int sourceChannels = 0;
  float *pixels =
      stbi_loadf_from_memory(fileBytes, stbFileSize, &width, &height,
                             &sourceChannels, kHdrCubemapChannels);
  core::vfs_free(fileData);

  if ((pixels == nullptr) || (width <= 0) || (height <= 0)) {
    if (pixels != nullptr) {
      stbi_image_free(pixels);
    }
    log_texture_path_error(virtualPath, "failed to decode HDR equirect texture");
    return kInvalidTextureHandle;
  }

  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || (dev->create_texture == nullptr)) {
    stbi_image_free(pixels);
    log_texture_path_error(virtualPath, "failed to create HDR cubemap texture");
    return kInvalidTextureHandle;
  }

  std::array<std::unique_ptr<float[]>, 6> faces{};
  if (!allocate_equirect_cubemap_faces(pixels, width, height, faceSize,
                                       faces)) {
    stbi_image_free(pixels);
    log_texture_path_error(virtualPath, "failed to convert HDR equirect texture to cubemap");
    return kInvalidTextureHandle;
  }
  stbi_image_free(pixels);

  std::array<const void *, 6> facePixels{};
  for (std::size_t i = 0U; i < facePixels.size(); ++i) {
    facePixels[i] = faces[i].get();
  }

  TextureDesc cubeDesc{};
  cubeDesc.kind = TextureKind::Cube;
  cubeDesc.format = TextureFormat::RGB16F;
  cubeDesc.width = faceSize;
  cubeDesc.mipLevels = 0; // generated chain (prefilter source sampling)
  cubeDesc.filter = TextureFilter::LinearMipmap;
  cubeDesc.wrap = TextureWrap::ClampEdge;
  cubeDesc.pixelData = TexelData::F32;
  cubeDesc.facePixels = facePixels.data();
  const DeviceTextureHandle deviceTexture = dev->create_texture(cubeDesc);
  if (deviceTexture == kInvalidDeviceTexture) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to upload HDR cubemap texture");
    return kInvalidTextureHandle;
  }

  occupy_texture_slot(g_texState.slots[freeSlot],
                      {.device = deviceTexture, .width = faceSize,
                       .height = faceSize, .hdr = true, .cubemap = true,
                       .path = virtualPath});

  return make_texture_handle(freeSlot);
}

void unload_texture(TextureHandle handle) noexcept {
  if (!g_texState.initialized || handle == kInvalidTextureHandle) {
    return;
  }

  std::size_t slotIndex = 0U;
  TextureSlot *slot = lookup_texture_slot(handle, &slotIndex);
  if (slot == nullptr) {
    return;
  }

  const RenderDevice *dev = render_device();
  if ((dev != nullptr) && (dev->destroy_texture != nullptr) &&
      (slot->device != kInvalidDeviceTexture) && !slot->external) {
    dev->destroy_texture(slot->device);
  }

  reset_texture_slot(g_texState.slots[slotIndex]);
}

TextureHandle register_external_texture(
    DeviceTextureHandle texture) noexcept {
  if (!g_texState.initialized) {
    return kInvalidTextureHandle;
  }

  const std::size_t freeSlot = find_free_texture_slot();
  if (freeSlot == 0U) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "texture registry full");
    return kInvalidTextureHandle;
  }

  occupy_texture_slot(g_texState.slots[freeSlot],
                      {.device = texture, .external = true,
                       .path = "<external>"});
  return make_texture_handle(freeSlot);
}

bool update_external_texture(TextureHandle handle,
                             DeviceTextureHandle texture) noexcept {
  TextureSlot *slot = lookup_texture_slot(handle);
  if ((slot == nullptr) || !slot->external) {
    return false;
  }

  slot->device = texture;
  return true;
}

DeviceTextureHandle texture_device_handle(TextureHandle handle) noexcept {
  const TextureSlot *slot = lookup_texture_slot(handle);
  if (slot == nullptr) {
    return kInvalidDeviceTexture;
  }

  return slot->device;
}

bool texture_size(TextureHandle handle, int *outWidth,
                  int *outHeight) noexcept {
  const TextureSlot *slot = lookup_texture_slot(handle);
  if ((slot == nullptr) || (slot->width <= 0) || (outWidth == nullptr) ||
      (outHeight == nullptr)) {
    return false;
  }
  *outWidth = slot->width;
  *outHeight = slot->height;
  return true;
}

/// Returns whether is texture hdr.
bool is_texture_hdr(TextureHandle handle) noexcept {
  const TextureSlot *slot = lookup_texture_slot(handle);
  if (slot == nullptr) {
    return false;
  }

  return slot->hdr;
}

/// Returns whether is texture cubemap.
bool is_texture_cubemap(TextureHandle handle) noexcept {
  const TextureSlot *slot = lookup_texture_slot(handle);
  if (slot == nullptr) {
    return false;
  }

  return slot->cubemap;
}

} // namespace engine::renderer
