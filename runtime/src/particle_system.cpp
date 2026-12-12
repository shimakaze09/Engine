// Implements the Particle System asset declared in particle_system.h: its
// validation, its curve evaluation, and its strict reader and fixed-order
// writer. A save carries every top-level member of the file on disk that
// this build does not read, so an older editor never erases what a newer
// one wrote there.

#include "engine/runtime/particle_system.h"

#include "engine/content/asset_ref_json.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace engine::runtime {

namespace {

/// Wire names of ParticleShape, by value.
constexpr const char *kShapeNames[] = {"point", "sphere", "cone", "box"};
/// Wire names of ParticleBlend, by value.
constexpr const char *kBlendNames[] = {"alpha", "additive"};

bool in_range(float value, float min, float max) noexcept {
  return (value >= min) && (value <= max);
}

bool range_in(const ParticleRange &range, float min, float max) noexcept {
  return in_range(range.min, min, max) && in_range(range.max, min, max) &&
         (range.min <= range.max);
}

/// Whether `count` keys rise strictly through [0, 1] by `t`.
template <typename Key>
bool keys_rise(const Key *keys, std::uint32_t count) noexcept {
  for (std::uint32_t i = 0U; i < count; ++i) {
    if (!in_range(keys[i].t, 0.0F, 1.0F) ||
        ((i > 0U) && (keys[i].t <= keys[i - 1U].t))) {
      return false;
    }
  }
  return true;
}

bool emission_valid(const ParticleSystemDesc &desc) noexcept {
  if ((desc.maxParticles == 0U) ||
      (desc.maxParticles > kMaxParticlesPerEmitter) ||
      !in_range(desc.duration, 0.05F, 3600.0F) ||
      !in_range(desc.rate, 0.0F, 10000.0F) ||
      (desc.burstCount > kMaxParticleBursts)) {
    return false;
  }
  for (std::uint32_t i = 0U; i < desc.burstCount; ++i) {
    if (!in_range(desc.bursts[i].time, 0.0F, desc.duration) ||
        (desc.bursts[i].count > kMaxParticlesPerEmitter)) {
      return false;
    }
  }
  return true;
}

bool motion_valid(const ParticleSystemDesc &desc) noexcept {
  return (static_cast<std::uint32_t>(desc.shape) <= 3U) &&
         in_range(desc.radius, 0.0F, 1000.0F) &&
         in_range(desc.angle, 0.0F, 90.0F) &&
         in_range(desc.boxSize.x, 0.0F, 1000.0F) &&
         in_range(desc.boxSize.y, 0.0F, 1000.0F) &&
         in_range(desc.boxSize.z, 0.0F, 1000.0F) &&
         range_in(desc.lifetime, 0.01F, 3600.0F) &&
         range_in(desc.speed, -1000.0F, 1000.0F) &&
         range_in(desc.size, 0.0F, 1000.0F) &&
         range_in(desc.rotation, -360.0F, 360.0F) &&
         range_in(desc.angularVelocity, -3600.0F, 3600.0F) &&
         in_range(desc.gravity, -100.0F, 100.0F) &&
         in_range(desc.drag, 0.0F, 100.0F);
}

bool look_valid(const ParticleSystemDesc &desc) noexcept {
  if ((desc.colorKeyCount > kMaxParticleCurveKeys) ||
      (desc.sizeKeyCount > kMaxParticleCurveKeys) ||
      !keys_rise(desc.colorKeys, desc.colorKeyCount) ||
      !keys_rise(desc.sizeKeys, desc.sizeKeyCount)) {
    return false;
  }
  for (std::uint32_t i = 0U; i < desc.colorKeyCount; ++i) {
    const math::Vec4 &c = desc.colorKeys[i].color;
    if (!in_range(c.x, 0.0F, 1000.0F) || !in_range(c.y, 0.0F, 1000.0F) ||
        !in_range(c.z, 0.0F, 1000.0F) || !in_range(c.w, 0.0F, 1.0F)) {
      return false;
    }
  }
  for (std::uint32_t i = 0U; i < desc.sizeKeyCount; ++i) {
    if (!in_range(desc.sizeKeys[i].scale, 0.0F, 1000.0F)) {
      return false;
    }
  }
  return (desc.sheetColumns >= 1U) &&
         (desc.sheetColumns <= kMaxParticleSheetCells) &&
         (desc.sheetRows >= 1U) && (desc.sheetRows <= kMaxParticleSheetCells) &&
         in_range(desc.sheetFrameRate, 0.0F, 240.0F) &&
         in_range(desc.groundHeight, -100000.0F, 100000.0F) &&
         in_range(desc.bounce, 0.0F, 1.0F) &&
         (static_cast<std::uint32_t>(desc.blend) <= 1U) &&
         in_range(desc.softness, 0.0F, 100.0F);
}

/// Where `t` falls among `count` rising keys: the key at or before it and
/// the weight of the key after.
template <typename Key>
void locate(const Key *keys, std::uint32_t count, float t,
            std::uint32_t *outIndex, float *outWeight) noexcept {
  *outIndex = 0U;
  *outWeight = 0.0F;
  if (t <= keys[0].t) {
    return;
  }
  for (std::uint32_t i = 1U; i < count; ++i) {
    if (t < keys[i].t) {
      *outIndex = i - 1U;
      *outWeight = (t - keys[i - 1U].t) / (keys[i].t - keys[i - 1U].t);
      return;
    }
  }
  *outIndex = count - 1U;
}

// --- Reading ---------------------------------------------------------------

/// Copies the member `key` of `object` into `out`; false when absent.
/// The copying lookup, not the pointer one, so a long document never runs
/// the parser's scratch ring out and reads a present member as absent.
bool member(const core::JsonParser &parser, const core::JsonValue &object,
            const char *key, core::JsonValue *out) noexcept {
  return parser.get_object_field(object, key, out);
}

bool read_float(const core::JsonParser &parser, const core::JsonValue &object,
                const char *key, float *out) noexcept {
  core::JsonValue value{};
  return !member(parser, object, key, &value) || parser.as_float(value, out);
}

bool read_uint(const core::JsonParser &parser, const core::JsonValue &object,
               const char *key, std::uint32_t *out) noexcept {
  core::JsonValue value{};
  return !member(parser, object, key, &value) || parser.as_uint(value, out);
}

bool read_bool(const core::JsonParser &parser, const core::JsonValue &object,
               const char *key, bool *out) noexcept {
  core::JsonValue value{};
  return !member(parser, object, key, &value) || parser.as_bool(value, out);
}

/// A [min, max] pair.
bool read_range(const core::JsonParser &parser, const core::JsonValue &object,
                const char *key, ParticleRange *out) noexcept {
  core::JsonValue value{};
  float pair[2] = {};
  if (!member(parser, object, key, &value)) {
    return true;
  }
  if (!parser.as_float_array(value, pair, 2U)) {
    return false;
  }
  *out = ParticleRange{pair[0], pair[1]};
  return true;
}

bool read_vec3(const core::JsonParser &parser, const core::JsonValue &object,
               const char *key, math::Vec3 *out) noexcept {
  core::JsonValue value{};
  float xyz[3] = {};
  if (!member(parser, object, key, &value)) {
    return true;
  }
  if (!parser.as_float_array(value, xyz, 3U)) {
    return false;
  }
  *out = math::Vec3(xyz[0], xyz[1], xyz[2]);
  return true;
}

/// A name from `names`, stored as its index.
template <typename Enum, std::size_t Count>
bool read_name(const core::JsonParser &parser, const core::JsonValue &object,
               const char *key, const char *const (&names)[Count],
               Enum *out) noexcept {
  core::JsonValue value{};
  if (!member(parser, object, key, &value)) {
    return true;
  }
  char text[16] = {};
  if (!parser.copy_string_strict(value, text, sizeof(text))) {
    return false;
  }
  for (std::size_t i = 0U; i < Count; ++i) {
    if (std::strcmp(text, names[i]) == 0) {
      *out = static_cast<Enum>(i);
      return true;
    }
  }
  return false;
}

/// The elements of the array member `key`, each read by `readOne`, into
/// `out` and `*outCount`; false for a non-array, more elements than `out`
/// holds, or an element `readOne` refuses.
template <typename Item, std::size_t Capacity, typename ReadOne>
bool read_list(const core::JsonParser &parser, const core::JsonValue &object,
               const char *key, Item (&out)[Capacity],
               std::uint32_t *outCount, ReadOne readOne) noexcept {
  core::JsonValue value{};
  if (!member(parser, object, key, &value)) {
    return true;
  }
  if (value.type != core::JsonValue::Type::Array) {
    return false;
  }
  const std::size_t count = parser.array_size(value);
  if (count > Capacity) {
    return false;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    core::JsonValue element{};
    if (!parser.get_array_element(value, i, &element) ||
        (element.type != core::JsonValue::Type::Object) ||
        !readOne(element, &out[i])) {
      return false;
    }
  }
  *outCount = static_cast<std::uint32_t>(count);
  return true;
}

bool read_emission(const core::JsonParser &parser, const core::JsonValue &root,
                   ParticleSystemDesc *desc) noexcept {
  return read_uint(parser, root, "maxParticles", &desc->maxParticles) &&
         read_float(parser, root, "duration", &desc->duration) &&
         read_bool(parser, root, "looping", &desc->looping) &&
         read_float(parser, root, "rate", &desc->rate) &&
         read_list(parser, root, "bursts", desc->bursts, &desc->burstCount,
                   [&parser](const core::JsonValue &e, ParticleBurst *b) {
                     return read_float(parser, e, "time", &b->time) &&
                            read_uint(parser, e, "count", &b->count);
                   });
}

bool read_motion(const core::JsonParser &parser, const core::JsonValue &root,
                 ParticleSystemDesc *desc) noexcept {
  return read_name(parser, root, "shape", kShapeNames, &desc->shape) &&
         read_float(parser, root, "radius", &desc->radius) &&
         read_float(parser, root, "angle", &desc->angle) &&
         read_vec3(parser, root, "boxSize", &desc->boxSize) &&
         read_range(parser, root, "lifetime", &desc->lifetime) &&
         read_range(parser, root, "speed", &desc->speed) &&
         read_range(parser, root, "size", &desc->size) &&
         read_range(parser, root, "rotation", &desc->rotation) &&
         read_range(parser, root, "angularVelocity", &desc->angularVelocity) &&
         read_float(parser, root, "gravity", &desc->gravity) &&
         read_float(parser, root, "drag", &desc->drag);
}

bool read_color_key(const core::JsonParser &parser,
                    const core::JsonValue &element,
                    ParticleColorKey *key) noexcept {
  core::JsonValue color{};
  float rgba[4] = {};
  if (member(parser, element, "color", &color)) {
    if (!parser.as_float_array(color, rgba, 4U)) {
      return false;
    }
    key->color = math::Vec4(rgba[0], rgba[1], rgba[2], rgba[3]);
  }
  return read_float(parser, element, "t", &key->t);
}

bool read_look(const core::JsonParser &parser, const core::JsonValue &root,
               ParticleSystemDesc *desc) noexcept {
  core::JsonValue texture{};
  const bool hasTexture = member(parser, root, "texture", &texture);
  return read_list(parser, root, "colorOverLife", desc->colorKeys,
                   &desc->colorKeyCount,
                   [&parser](const core::JsonValue &e, ParticleColorKey *k) {
                     return read_color_key(parser, e, k);
                   }) &&
         read_list(parser, root, "sizeOverLife", desc->sizeKeys,
                   &desc->sizeKeyCount,
                   [&parser](const core::JsonValue &e, ParticleSizeKey *k) {
                     return read_float(parser, e, "t", &k->t) &&
                            read_float(parser, e, "scale", &k->scale);
                   }) &&
         read_uint(parser, root, "sheetColumns", &desc->sheetColumns) &&
         read_uint(parser, root, "sheetRows", &desc->sheetRows) &&
         read_float(parser, root, "sheetFrameRate", &desc->sheetFrameRate) &&
         read_bool(parser, root, "groundCollision", &desc->groundCollision) &&
         read_float(parser, root, "groundHeight", &desc->groundHeight) &&
         read_float(parser, root, "bounce", &desc->bounce) &&
         (!hasTexture ||
          content::read_asset_ref(parser, texture, &desc->texture)) &&
         read_name(parser, root, "blend", kBlendNames, &desc->blend) &&
         read_float(parser, root, "softness", &desc->softness);
}

// --- Writing ---------------------------------------------------------------

void write_range(core::JsonWriter &writer, const char *key,
                 const ParticleRange &range) noexcept {
  writer.begin_array(key);
  writer.write_float_value(range.min);
  writer.write_float_value(range.max);
  writer.end_array();
}

void write_emission(core::JsonWriter &writer,
                    const ParticleSystemDesc &desc) noexcept {
  writer.write_uint("maxParticles", desc.maxParticles);
  writer.write_float("duration", desc.duration);
  writer.write_bool("looping", desc.looping);
  writer.write_float("rate", desc.rate);
  writer.begin_array("bursts");
  for (std::uint32_t i = 0U; i < desc.burstCount; ++i) {
    writer.begin_object();
    writer.write_float("time", desc.bursts[i].time);
    writer.write_uint("count", desc.bursts[i].count);
    writer.end_object();
  }
  writer.end_array();
}

void write_motion(core::JsonWriter &writer,
                  const ParticleSystemDesc &desc) noexcept {
  writer.write_string("shape", kShapeNames[static_cast<int>(desc.shape)]);
  writer.write_float("radius", desc.radius);
  writer.write_float("angle", desc.angle);
  writer.begin_array("boxSize");
  writer.write_float_value(desc.boxSize.x);
  writer.write_float_value(desc.boxSize.y);
  writer.write_float_value(desc.boxSize.z);
  writer.end_array();
  write_range(writer, "lifetime", desc.lifetime);
  write_range(writer, "speed", desc.speed);
  write_range(writer, "size", desc.size);
  write_range(writer, "rotation", desc.rotation);
  write_range(writer, "angularVelocity", desc.angularVelocity);
  writer.write_float("gravity", desc.gravity);
  writer.write_float("drag", desc.drag);
}

void write_curves(core::JsonWriter &writer,
                  const ParticleSystemDesc &desc) noexcept {
  writer.begin_array("colorOverLife");
  for (std::uint32_t i = 0U; i < desc.colorKeyCount; ++i) {
    const ParticleColorKey &key = desc.colorKeys[i];
    writer.begin_object();
    writer.write_float("t", key.t);
    writer.begin_array("color");
    writer.write_float_value(key.color.x);
    writer.write_float_value(key.color.y);
    writer.write_float_value(key.color.z);
    writer.write_float_value(key.color.w);
    writer.end_array();
    writer.end_object();
  }
  writer.end_array();
  writer.begin_array("sizeOverLife");
  for (std::uint32_t i = 0U; i < desc.sizeKeyCount; ++i) {
    writer.begin_object();
    writer.write_float("t", desc.sizeKeys[i].t);
    writer.write_float("scale", desc.sizeKeys[i].scale);
    writer.end_object();
  }
  writer.end_array();
}

void write_look(core::JsonWriter &writer,
                const ParticleSystemDesc &desc) noexcept {
  write_curves(writer, desc);
  writer.write_uint("sheetColumns", desc.sheetColumns);
  writer.write_uint("sheetRows", desc.sheetRows);
  writer.write_float("sheetFrameRate", desc.sheetFrameRate);
  writer.write_bool("groundCollision", desc.groundCollision);
  writer.write_float("groundHeight", desc.groundHeight);
  writer.write_float("bounce", desc.bounce);
  content::write_asset_ref(writer, "texture", desc.texture);
  writer.write_string("blend", kBlendNames[static_cast<int>(desc.blend)]);
  writer.write_float("softness", desc.softness);
}

void log_document_error(const char *virtualPath, const char *reason) noexcept {
  char message[384] = {};
  std::snprintf(message, sizeof(message), "particle system '%s': %s",
                virtualPath, reason);
  core::log_message(core::LogLevel::Error, "particles", message);
}

void carry_member(const char *key, std::size_t keyLength, const char *value,
                  std::size_t valueLength, void *userData) noexcept {
  static_cast<core::JsonWriter *>(userData)->write_raw_member(
      key, keyLength, value, valueLength);
}

/// Carries every top-level member of the document on disk that this
/// build does not read into `writer`.
void carry_unknown_members(const char *virtualPath,
                           core::JsonWriter *writer) noexcept {
  char *previous = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_file_exists(virtualPath) ||
      !core::vfs_read_text(virtualPath, &previous, &size)) {
    return;
  }
  core::JsonParser parser{};
  core::JsonReadTracker tracker{};
  if (parser.parse(previous, size) && tracker.reset_for(previous, size) &&
      (parser.root()->type == core::JsonValue::Type::Object)) {
    parser.set_read_tracker(&tracker);
    const core::JsonValue root = *parser.root();
    ParticleSystemDesc scratch{};
    static_cast<void>(read_particle_system(parser, root, &scratch));
    parser.set_read_tracker(nullptr);
    static_cast<void>(core::json_visit_unread_top_level_members(
        parser, root, tracker, &carry_member, writer));
  }
  core::vfs_free(previous);
}

// --- Equality ------------------------------------------------------------

bool ranges_equal(const ParticleRange &a, const ParticleRange &b) noexcept {
  return (a.min == b.min) && (a.max == b.max);
}

bool vec3_equal(const math::Vec3 &a, const math::Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

bool emission_equal(const ParticleSystemDesc &a,
                    const ParticleSystemDesc &b) noexcept {
  if ((a.maxParticles != b.maxParticles) || (a.duration != b.duration) ||
      (a.looping != b.looping) || (a.rate != b.rate) ||
      (a.burstCount != b.burstCount)) {
    return false;
  }
  for (std::uint32_t i = 0U; (i < a.burstCount) && (i < kMaxParticleBursts);
       ++i) {
    if ((a.bursts[i].time != b.bursts[i].time) ||
        (a.bursts[i].count != b.bursts[i].count)) {
      return false;
    }
  }
  return true;
}

bool motion_equal(const ParticleSystemDesc &a,
                  const ParticleSystemDesc &b) noexcept {
  return (a.shape == b.shape) && (a.radius == b.radius) &&
         (a.angle == b.angle) && vec3_equal(a.boxSize, b.boxSize) &&
         ranges_equal(a.lifetime, b.lifetime) &&
         ranges_equal(a.speed, b.speed) && ranges_equal(a.size, b.size) &&
         ranges_equal(a.rotation, b.rotation) &&
         ranges_equal(a.angularVelocity, b.angularVelocity) &&
         (a.gravity == b.gravity) && (a.drag == b.drag) &&
         (a.groundCollision == b.groundCollision) &&
         (a.groundHeight == b.groundHeight) && (a.bounce == b.bounce);
}

bool curves_equal(const ParticleSystemDesc &a,
                  const ParticleSystemDesc &b) noexcept {
  if ((a.colorKeyCount != b.colorKeyCount) ||
      (a.sizeKeyCount != b.sizeKeyCount)) {
    return false;
  }
  for (std::uint32_t i = 0U;
       (i < a.colorKeyCount) && (i < kMaxParticleCurveKeys); ++i) {
    const math::Vec4 &ca = a.colorKeys[i].color;
    const math::Vec4 &cb = b.colorKeys[i].color;
    if ((a.colorKeys[i].t != b.colorKeys[i].t) || (ca.x != cb.x) ||
        (ca.y != cb.y) || (ca.z != cb.z) || (ca.w != cb.w)) {
      return false;
    }
  }
  for (std::uint32_t i = 0U;
       (i < a.sizeKeyCount) && (i < kMaxParticleCurveKeys); ++i) {
    if ((a.sizeKeys[i].t != b.sizeKeys[i].t) ||
        (a.sizeKeys[i].scale != b.sizeKeys[i].scale)) {
      return false;
    }
  }
  return true;
}

bool look_equal(const ParticleSystemDesc &a,
                const ParticleSystemDesc &b) noexcept {
  return curves_equal(a, b) && (a.sheetColumns == b.sheetColumns) &&
         (a.sheetRows == b.sheetRows) &&
         (a.sheetFrameRate == b.sheetFrameRate) && (a.texture == b.texture) &&
         (a.blend == b.blend) && (a.softness == b.softness);
}

// --- Clamping ------------------------------------------------------------

/// `value` within [min, max]; NaN, which fails every comparison, to min.
float clamped(float value, float min, float max) noexcept {
  if (!(value >= min)) {
    return min;
  }
  return (value <= max) ? value : max;
}

std::uint32_t clamped_count(std::uint32_t value, std::uint32_t min,
                            std::uint32_t max) noexcept {
  return (value < min) ? min : ((value > max) ? max : value);
}

void clamp_range(ParticleRange &range, float min, float max) noexcept {
  range.min = clamped(range.min, min, max);
  range.max = clamped(range.max, range.min, max);
}

/// Keeps keys rising strictly through [0, 1] in index order; returns how
/// many fit.
template <typename Key>
std::uint32_t rising_keys(Key *keys, std::uint32_t count) noexcept {
  for (std::uint32_t i = 0U; i < count; ++i) {
    keys[i].t = clamped(keys[i].t, 0.0F, 1.0F);
    if ((i > 0U) && (keys[i].t <= keys[i - 1U].t)) {
      const float after = std::nextafter(keys[i - 1U].t, 2.0F);
      if (after > 1.0F) {
        return i;
      }
      keys[i].t = after;
    }
  }
  return count;
}

void clamp_emission(ParticleSystemDesc &desc) noexcept {
  desc.maxParticles =
      clamped_count(desc.maxParticles, 1U, kMaxParticlesPerEmitter);
  desc.duration = clamped(desc.duration, 0.05F, 3600.0F);
  desc.rate = clamped(desc.rate, 0.0F, 10000.0F);
  desc.burstCount = clamped_count(
      desc.burstCount, 0U, static_cast<std::uint32_t>(kMaxParticleBursts));
  for (std::uint32_t i = 0U; i < desc.burstCount; ++i) {
    desc.bursts[i].time = clamped(desc.bursts[i].time, 0.0F, desc.duration);
    desc.bursts[i].count =
        clamped_count(desc.bursts[i].count, 0U, kMaxParticlesPerEmitter);
  }
}

void clamp_motion(ParticleSystemDesc &desc) noexcept {
  if (static_cast<std::uint32_t>(desc.shape) > 3U) {
    desc.shape = ParticleShape::Point;
  }
  desc.radius = clamped(desc.radius, 0.0F, 1000.0F);
  desc.angle = clamped(desc.angle, 0.0F, 90.0F);
  desc.boxSize.x = clamped(desc.boxSize.x, 0.0F, 1000.0F);
  desc.boxSize.y = clamped(desc.boxSize.y, 0.0F, 1000.0F);
  desc.boxSize.z = clamped(desc.boxSize.z, 0.0F, 1000.0F);
  clamp_range(desc.lifetime, 0.01F, 3600.0F);
  clamp_range(desc.speed, -1000.0F, 1000.0F);
  clamp_range(desc.size, 0.0F, 1000.0F);
  clamp_range(desc.rotation, -360.0F, 360.0F);
  clamp_range(desc.angularVelocity, -3600.0F, 3600.0F);
  desc.gravity = clamped(desc.gravity, -100.0F, 100.0F);
  desc.drag = clamped(desc.drag, 0.0F, 100.0F);
}

void clamp_curves(ParticleSystemDesc &desc) noexcept {
  constexpr auto kMaxKeys = static_cast<std::uint32_t>(kMaxParticleCurveKeys);
  desc.colorKeyCount = rising_keys(
      desc.colorKeys, clamped_count(desc.colorKeyCount, 0U, kMaxKeys));
  desc.sizeKeyCount = rising_keys(
      desc.sizeKeys, clamped_count(desc.sizeKeyCount, 0U, kMaxKeys));
  for (std::uint32_t i = 0U; i < desc.colorKeyCount; ++i) {
    math::Vec4 &c = desc.colorKeys[i].color;
    c.x = clamped(c.x, 0.0F, 1000.0F);
    c.y = clamped(c.y, 0.0F, 1000.0F);
    c.z = clamped(c.z, 0.0F, 1000.0F);
    c.w = clamped(c.w, 0.0F, 1.0F);
  }
  for (std::uint32_t i = 0U; i < desc.sizeKeyCount; ++i) {
    desc.sizeKeys[i].scale = clamped(desc.sizeKeys[i].scale, 0.0F, 1000.0F);
  }
}

void clamp_look(ParticleSystemDesc &desc) noexcept {
  clamp_curves(desc);
  desc.sheetColumns = clamped_count(desc.sheetColumns, 1U,
                                    kMaxParticleSheetCells);
  desc.sheetRows = clamped_count(desc.sheetRows, 1U, kMaxParticleSheetCells);
  desc.sheetFrameRate = clamped(desc.sheetFrameRate, 0.0F, 240.0F);
  desc.groundHeight = clamped(desc.groundHeight, -100000.0F, 100000.0F);
  desc.bounce = clamped(desc.bounce, 0.0F, 1.0F);
  if (static_cast<std::uint32_t>(desc.blend) > 1U) {
    desc.blend = ParticleBlend::Alpha;
  }
  desc.softness = clamped(desc.softness, 0.0F, 100.0F);
}

} // namespace

bool particle_system_is_valid(const ParticleSystemDesc &desc) noexcept {
  return emission_valid(desc) && motion_valid(desc) && look_valid(desc);
}

void clamp_particle_system(ParticleSystemDesc *desc) noexcept {
  if (desc != nullptr) {
    clamp_emission(*desc);
    clamp_motion(*desc);
    clamp_look(*desc);
  }
}

bool particle_systems_equal(const ParticleSystemDesc &a,
                            const ParticleSystemDesc &b) noexcept {
  return emission_equal(a, b) && motion_equal(a, b) && look_equal(a, b);
}

math::Vec4 particle_color_at(const ParticleSystemDesc &desc, float t) noexcept {
  if (desc.colorKeyCount == 0U) {
    return math::Vec4(1.0F, 1.0F, 1.0F, 1.0F);
  }
  std::uint32_t index = 0U;
  float weight = 0.0F;
  locate(desc.colorKeys, desc.colorKeyCount, t, &index, &weight);
  const math::Vec4 &a = desc.colorKeys[index].color;
  if (weight <= 0.0F) {
    return a;
  }
  const math::Vec4 &b = desc.colorKeys[index + 1U].color;
  return math::Vec4(a.x + ((b.x - a.x) * weight), a.y + ((b.y - a.y) * weight),
                    a.z + ((b.z - a.z) * weight), a.w + ((b.w - a.w) * weight));
}

float particle_size_scale_at(const ParticleSystemDesc &desc, float t) noexcept {
  if (desc.sizeKeyCount == 0U) {
    return 1.0F;
  }
  std::uint32_t index = 0U;
  float weight = 0.0F;
  locate(desc.sizeKeys, desc.sizeKeyCount, t, &index, &weight);
  const float a = desc.sizeKeys[index].scale;
  if (weight <= 0.0F) {
    return a;
  }
  return a + ((desc.sizeKeys[index + 1U].scale - a) * weight);
}

bool read_particle_system(const core::JsonParser &parser,
                          const core::JsonValue &root,
                          ParticleSystemDesc *out) noexcept {
  if ((out == nullptr) || (root.type != core::JsonValue::Type::Object)) {
    return false;
  }
  std::uint32_t version = 0U;
  core::JsonValue versionValue{};
  if (!member(parser, root, "version", &versionValue) ||
      !parser.as_uint(versionValue, &version) ||
      (version != kParticleSystemVersion)) {
    return false;
  }
  ParticleSystemDesc desc{};
  if (!read_emission(parser, root, &desc) ||
      !read_motion(parser, root, &desc) || !read_look(parser, root, &desc) ||
      !particle_system_is_valid(desc)) {
    return false;
  }
  *out = desc;
  return true;
}

bool write_particle_system(core::JsonWriter &writer,
                           const ParticleSystemDesc &desc) noexcept {
  if (!particle_system_is_valid(desc)) {
    return false;
  }
  writer.write_uint("version", kParticleSystemVersion);
  write_emission(writer, desc);
  write_motion(writer, desc);
  write_look(writer, desc);
  return true;
}

bool load_particle_system(const char *virtualPath,
                          ParticleSystemDesc *out) noexcept {
  char *text = nullptr;
  std::size_t size = 0U;
  if ((virtualPath == nullptr) || (out == nullptr) ||
      !core::vfs_read_text(virtualPath, &text, &size)) {
    log_document_error((virtualPath != nullptr) ? virtualPath : "(null)",
                       "the file cannot be read");
    return false;
  }
  core::JsonParser parser{};
  const bool parsed = parser.parse(text, size) && (parser.root() != nullptr);
  const bool read = parsed && read_particle_system(parser, *parser.root(), out);
  core::vfs_free(text);
  if (!read) {
    log_document_error(virtualPath,
                       parsed ? "a member is malformed or out of range, or "
                                "the version is not one this build reads"
                              : "it is not a JSON document");
  }
  return read;
}

bool save_particle_system(const char *virtualPath,
                          const ParticleSystemDesc &desc) noexcept {
  core::JsonWriter writer(core::JsonLayout::Lines);
  writer.begin_object();
  if (!write_particle_system(writer, desc)) {
    log_document_error(virtualPath, "the asset is not valid");
    return false;
  }
  carry_unknown_members(virtualPath, &writer);
  writer.end_object();
  if (!writer.ok() ||
      !core::vfs_write_text(virtualPath, writer.result(),
                            writer.result_size())) {
    log_document_error(virtualPath, "the staged write failed");
    return false;
  }
  return true;
}

} // namespace engine::runtime
