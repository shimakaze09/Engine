# 0032 — Small triangles are rasterized by dispatches in two runs

**Date:** 2026-12-25. Decided by the agent under the owner's standing
instruction to settle technical design (recorded on #1094), from a probe
written before the renderer needs the answer.

**Status:** Proven by the probe, used by nothing yet: the renderer's own
rasterizer is stage 4 of #1395. `engine_integration_small_triangles_gpu` is
the probe, and keeps the technique working on Vulkan, Direct3D 11 and 12,
and Metal.

## Context

Virtualized geometry (#1395) draws clusters whose triangles are about a
pixel in size. A GPU's rasterizer sets up each triangle and shades pixels
four at a time, so at that size it mostly works for pixels nobody sees.
Nanite rasterizes such triangles in a compute shader and leaves the large
ones to the hardware. It writes a pixel's depth and the triangle that has
it in one 64-bit atomic maximum, so the nearest wins whichever thread comes
last. (From Arm's post on Nanite for Mali, seen in a search extract only.)

bgfx, as the engine pins it, has no such atomic:

- `bgfx_compute.sh` has 32-bit atomics only;
- its Vulkan backend turns 64-bit integers off when it creates the device;
- the engine cooks Direct3D 12 for shader model 6.0, and 64-bit atomics
  came with 6.6. Direct3D 11 has none.

Writing the depth and then the triangle, each with a 32-bit write, does not
work in one run: a thread that has won the depth can be overtaken before it
writes its triangle. On a software device with four threads, that version of
the probe drew two different pictures of one scene in one try of six.

There were four ways to go on:

1. **Give bgfx 64-bit atomics.** A local patch for each backend, a newer
   shader model for Direct3D 12, and still nothing for Direct3D 11.
2. **Put both in 32 bits.** 16 bits of depth flicker where two surfaces are
   close, and 16 bits do not name the triangles of a frame.
3. **Lock each pixel.** A thread waiting for a lock needs its owner to be
   scheduled, which no graphics API promises, so a device can hang.
4. **Rasterize twice.** The first run leaves each pixel its greatest depth.
   The second leaves it the triangle that has that depth.

## Decision

- **Small triangles are rasterized twice**, with 32-bit atomics on a
  `GpuWords` buffer. The bits of a positive float order as the float does,
  so an atomic maximum of the bits is one of the depths. The probe takes the
  greater depth as the nearer. The engine's own depth runs the other way (it
  clears to 1 and keeps the smaller), so stage 4 takes a minimum there, or
  stores 1 less the depth.
- **Both runs are one program**, told apart by a uniform. The second looks
  for the exact bits the first left, and two programs may round differently.
- **The runs are two dispatches of one pass.** The second needs every write
  of the first. bgfx puts a barrier between dispatches on Direct3D 12,
  Vulkan and OpenGL, and Metal's encoder and Direct3D 11 run them in order,
  so the engine adds nothing.
- **Where two triangles have the same depth, the greater index has the
  pixel**, so a picture does not depend on the order threads ran in.
- **Edges are integers in 1/256 of a pixel under Direct3D's top-left rule.**
  A pixel on a shared edge then has one owner, and a mesh may have some
  clusters drawn by a dispatch and some by the hardware with no crack
  between them, where the device's rasterizer has that rule and precision
  too, as Direct3D requires. The probe prints at how many pixels it has not.

## Evidence

The probe reads its pictures back and holds them against the same integer
arithmetic on the CPU. On 2026-12-25, on Linux with lavapipe through Vulkan:

- a surface of 14,112 triangles of about 4 pixels that share their edges has
  the reference's triangle at each of the 65,536 pixels, so nothing is
  missing and nothing is drawn twice; the hardware path draws the same
  picture;
- in a pile of 16,384 overlapping triangles, up to 19 deep, each covered
  pixel has the nearest one, and a second frame is the same.

CI runs it on lavapipe, on WARP through Direct3D 11 and 12, and on Metal.

## Consequences

- Stage 4 of #1395 needs no change to bgfx.
- A pixel takes two words, 8 bytes, as one 64-bit value would: 29.5 MB at
  1440p.
- A small triangle costs two runs. **Whether that beats the hardware's
  rasterizer on a real GPU is not known.** The probe prints what the
  device's timers say of 225,792 triangles drawn each way; lavapipe is a
  CPU, so its answer (25 ms by dispatches, 79 by its rasterizer) says
  nothing about one. The
  reference GPU is measured before stage 4 starts. If two runs lose there,
  small triangles stay with the hardware, or 64-bit atomics are looked at
  again for the backends that can have them.
- A device without compute, WebGL2 among them, draws every triangle with the
  hardware, which #1395 already asks for.
