# 0024 — The renderer aims at Unreal's; a style is something authors build

**Date:** 2026-12-07. Owner decision. Supersedes points 1, 4 and 5 of
[0015](0015-commercial-anime-engine-on-six-platforms.md) where they make
the product an anime-game engine, and rewrites the goal, the second
slice and the parking lot of `docs/vision.md`.

## Context

0015 made the product an engine for anime-style games and judged the
rendering half by how well it renders that style. It also kept advanced
photorealistic rendering (lightmap baking, screen-space reflections,
volumetrics) in the parking lot, and put VRM import, a toon outline and
VRM spring bones into v1 scope.

The owner's view, 2026-12-07: Unreal, Unity and Godot all reach an anime
look through shaders, not through an anime renderer. A style is what
authors build on top of a capable pipeline, and
[0018](0018-authors-compose-shading.md) already gives them the means:
shading programs they compose. What the engine owes them is the pipeline
itself, as strong as Unreal's.

The pinned bgfx exposes compute, indirect and indirect-count draws,
image read and write, occlusion queries and conservative rasterisation
(`BGFX_CAPS_*` in its `defines.h`). It exposes no hardware ray tracing,
mesh shaders or bindless resources.

## Decision

1. **The product is a commercial 3D game engine.** The two co-equal
   halves stand: Unreal-level rendering and Unity- or Godot-level ease of
   use. The rendering half is judged against Unreal's current renderer,
   not against one art style.
2. **Styles are authored.** Anime, cel, painterly and every other look
   are shading programs and materials built with 0018's pieces. The
   engine adds no style-specific pass; the Toon preset stays a preset.
3. **Advanced rendering is v1 scope:** dynamic global illumination,
   screen-space and probe reflections, volumetric fog and an atmosphere,
   soft shadows from many lights, layered materials, decals, temporal
   anti-aliasing and upscaling, a full post stack, and GPU-driven
   culling. Baked lighting stays in scope as the fallback for the lower
   quality tiers. Nothing remains parked under "advanced photorealistic
   rendering".
4. **Anime-only items leave v1 scope:** VRM import, a toon outline pass
   and spring bones built to the VRM specification. Morph targets,
   secondary bone motion, IK and FBX import stay, as general character
   animation.
5. **Each technique is built on what the RenderDevice can express**
   (compute, indirect draws, image writes), with screen-space, probe and
   distance-field methods first. Hardware ray tracing waits on a backend
   that offers it; it never shapes the RenderDevice vocabulary before
   then.
6. **The second slice is "Renders like Unreal",** with the demo stated
   in `docs/vision.md`. Sequencing stays content before replatform.

## Consequences

- The tracker's second milestone is renamed, its acceptance issue is
  rewritten, the shading and character-animation epics are re-scoped,
  and the renderer gains epics for frame foundations, lighting and image
  quality.
- Deferred decals, closed as not planned, are reopened.
