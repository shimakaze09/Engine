// Verifies the display driver's version as the platform reports it
// (platform_gpu_driver_version): for each adapter the desktop knows, the
// very version the registry carries for its driver, which the platform does
// not read it from; and 0 for an adapter that is not there, as for every
// adapter on a system that is not asked.

#include "engine/core/platform.h"

#include "../test_harness.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

engine::tests::TestContext g_tests;

#if defined(_WIN32)

/// The driver's version in the registry key `key`, which the desktop names as
/// an adapter's own; empty when it has none.
std::string registry_version(const char *key) {
  constexpr const char kMachine[] = "\\Registry\\Machine\\";
  constexpr std::size_t kMachineLength = sizeof(kMachine) - 1U;
  char version[64] = {};
  DWORD bytes = sizeof(version);
  if ((_strnicmp(key, kMachine, kMachineLength) != 0) ||
      (RegGetValueA(HKEY_LOCAL_MACHINE, key + kMachineLength, "DriverVersion",
                    RRF_RT_REG_SZ, nullptr, version,
                    &bytes) != ERROR_SUCCESS)) {
    return {};
  }
  return version;
}

/// EXPECTATION: each PCI adapter the desktop lists has its driver's version,
/// all four parts of it.
void check_present_adapters() {
  int adapters = 0;
  DISPLAY_DEVICEA device{};
  device.cb = sizeof(device);
  for (DWORD i = 0U; EnumDisplayDevicesA(nullptr, i, &device, 0U) != 0; ++i) {
    const std::string expected = registry_version(device.DeviceKey);
    if ((_strnicmp(device.DeviceID, "PCI\\VEN_", 8U) != 0) ||
        expected.empty()) {
      continue;
    }
    ++adapters;
    // "PCI\VEN_10DE&DEV_13C0&SUBSYS_...": the maker at 8, the model at 17.
    const auto vendor = static_cast<std::uint32_t>(
        std::strtoul(device.DeviceID + 8, nullptr, 16));
    const auto model = static_cast<std::uint32_t>(
        std::strtoul(device.DeviceID + 17, nullptr, 16));
    const std::uint64_t version =
        engine::core::platform_gpu_driver_version(vendor, model);
    char text[64] = {};
    std::snprintf(text, sizeof(text), "%u.%u.%u.%u",
                  static_cast<unsigned>((version >> 48U) & 0xFFFFU),
                  static_cast<unsigned>((version >> 32U) & 0xFFFFU),
                  static_cast<unsigned>((version >> 16U) & 0xFFFFU),
                  static_cast<unsigned>(version & 0xFFFFU));
    std::printf("%s: driver %s, %s in the registry\n", device.DeviceString,
                text, expected.c_str());
    g_tests.check(expected == text,
                  "an adapter's driver has the version the registry has");
  }
  if (adapters == 0) {
    std::printf("no PCI display adapter with a driver to compare with\n");
  }
}

#else

void check_present_adapters() {}

#endif

/// EXPECTATION: an adapter nobody makes has no version.
void check_absent_adapter() noexcept {
  g_tests.check(engine::core::platform_gpu_driver_version(0xFFFFU, 0xFFFFU) ==
                    0U,
                "an adapter that is not there has version 0");
  g_tests.check(engine::core::platform_gpu_driver_version(0U, 0U) == 0U,
                "no adapter has version 0");
}

} // namespace

int main() {
  check_present_adapters();
  check_absent_adapter();
  return g_tests.finish("platform_gpu_driver_test");
}
