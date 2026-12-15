// Declares the texture unit map the forward and deferred programs share,
// so the programs' setup and the passes that bind them agree on every
// sampler register.

#pragma once

namespace engine::renderer {

// The whole forward/deferred set fits in 16 sampler registers (DXBC's
// hard cap, also WebGL2's floor). Units 0-4 are per-pass (forward material
// maps / deferred G-buffer + light table), 5 the deferred SSAO input, 6
// the deferred G-buffer's render layers, then the shared tail below. The
// cascade and spot shadow sets each collapse into one depth atlas, so four
// maps cost one register.
constexpr int kDeferredLayersUnit = 6;
constexpr int kShadowCascadeAtlasUnit = 7;
constexpr int kSpotShadowAtlasUnit = 8;
constexpr int kPointShadowUnitBase = 9; // 9-12: four cube slots
constexpr int kIblIrradianceUnit = 13;
constexpr int kIblPrefilteredUnit = 14;
constexpr int kIblBrdfLutUnit = 15;

} // namespace engine::renderer
