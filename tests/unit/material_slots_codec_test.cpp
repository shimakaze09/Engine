// Verifies the MaterialSlots component's codec (serialization_util.h): the
// slots round-trip by position, an empty one included; an absent array
// leaves every slot nil; and the component is refused whole for more
// slots than it holds, an entry that is not a string, a string that is
// not a reference, and a value that is not an array.

#include "serialization_util.h"

#include "engine/core/json.h"

#include "../test_harness.h"

#include <cstring>
#include <string>

namespace {

namespace rt = engine::runtime;

engine::tests::TestContext g_tests;

constexpr engine::core::AssetRef kRed{
    engine::core::AssetGuid{0x51a75100a1b2c3d4ULL, 0x0123456789abcdefULL},
    0x7ULL};

/// Reads the component object `body` holds.
bool read_slots(const std::string &body, rt::MaterialSlotsComponent *out) {
  engine::core::JsonParser parser{};
  return parser.parse(body.data(), body.size()) && (parser.root() != nullptr) &&
         rt::read_material_slots_component(parser, *parser.root(), out);
}

/// EXPECTATION: the slots round-trip by position, the empty first one
/// included.
void check_round_trip() {
  rt::MaterialSlotsComponent slots{};
  slots.materialRefs[1] = kRed;
  slots.materialAssetIds[1] = 42U;
  engine::core::JsonWriter writer{};
  writer.begin_object();
  rt::write_material_slots_component(writer, slots);
  writer.end_object();
  engine::core::JsonParser parser{};
  engine::core::JsonValue component{};
  rt::MaterialSlotsComponent read{};
  const char *text = writer.result();
  const bool parsed =
      writer.ok() && parser.parse(text, std::strlen(text)) &&
      parser.get_object_field(*parser.root(), "MaterialSlotsComponent",
                              &component) &&
      rt::read_material_slots_component(parser, component, &read);
  g_tests.check(parsed, "the written slots read back");
  g_tests.check(!engine::core::asset_ref_is_valid(read.materialRefs[0]) &&
                    (read.materialRefs[1] == kRed) &&
                    (read.materialAssetIds[1] == 0U),
                "slot 2 keeps its reference at its index; ids are not saved");
}

/// EXPECTATION: an absent array leaves every slot nil.
void check_absent_array() {
  rt::MaterialSlotsComponent read{};
  read.materialRefs[0] = kRed;
  g_tests.check(read_slots("{}", &read) &&
                    !engine::core::asset_ref_is_valid(read.materialRefs[0]),
                "an absent array reads as every slot nil");
}

/// EXPECTATION: a malformed array refuses the whole component.
void check_refusals() {
  std::string sixteen = "{\"materials\":[";
  for (int i = 0; i < 16; ++i) {
    sixteen += (i == 0) ? "\"\"" : ",\"\"";
  }
  sixteen += "]}";
  rt::MaterialSlotsComponent read{};
  g_tests.check(!read_slots(sixteen, &read),
                "more slots than the component holds is refused");
  g_tests.check(!read_slots("{\"materials\":[7]}", &read),
                "an entry that is not a string is refused");
  g_tests.check(!read_slots("{\"materials\":[\"not a reference\"]}", &read),
                "a string that is not a reference is refused");
  g_tests.check(!read_slots("{\"materials\":\"\"}", &read),
                "a value that is not an array is refused");
}

} // namespace

/// Runs this executable or test program.
int main() {
  check_round_trip();
  check_absent_array();
  check_refusals();
  return g_tests.finish("material_slots_codec");
}
