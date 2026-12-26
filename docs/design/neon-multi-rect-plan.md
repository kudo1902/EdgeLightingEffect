# Several neon rects in one effect: implementation plan

> Since E1 (2026-12-20) a rect no longer owns its geometry or `glowSide`, and the other layers no longer follow rect 0: both live on a `Shape` in `Config::shapes`, `GetPrimaryGeometry()` is removed, and layers name the shape they follow. This document is kept as written; see [`architecture-redesign-plan.md`](architecture-redesign-plan.md) (E1) and [upgrade notes section 21](../guides/upgrade-notes.md#21-shapes-own-geometry-e1).

Status: **steps 0 to 5 built, 2026-12-03 to 2026-12-05.** Step 6 was dropped for the
summed glows of [`neon-batch-plan.md`](neon-batch-plan.md), which also raised the cap of
four rects this plan sets. What was built, and why, is in [`neon-multi-rect-implementation.md`](neon-multi-rect-implementation.md).
Written on top of `dce6d45` (`main`). The numbers in section 3 are computed from the tone map's
formula, not rendered; every other figure is quoted from the documents and
headers it names. Each step in section 6 says what it has to measure before it
counts as done.

The ask: 2 to 4 rects on screen at once, each with its own neon - its own
geometry, colours, arcs, segments and animations - and **their glows overlap**.
The neon's shared buffer (`SharedBufferId::NEON`) must hold **all of them
combined**, so a reader never has to know how many rects there are.

## 1. Where the library assumes one rect today

| place | what it assumes |
| ----- | --------------- |
| `Config::geometry` + `Config::neon` | one of each; every dirty flag, skip key and `LazyBake` in `NeonRenderer` is keyed on that pair |
| `NeonRenderer`'s members (`lib/include/renderer/neon/neon-renderer.h`) | the tables, buffers, meshes, skip keys, hue phase and `FrameState` all describe one rect |
| `mScaled`, the reduced buffer | covers the whole viewport because it IS the shared buffer - 4.1 MB at 1080p and 0.5 in RGBA16F, 16.6 MB at 4K |
| the blit / edge-ring partition | proven (`neon-scale-check partition`) for one rect's blit against that rect's ring |
| droplets, lens flare, debug | read `config.geometry`: the droplets' band, the flare's sun on the perimeter, the wireframe and the strip |
| `FieldBoundAnimation`, the `neon-animations.h` presets | write `cfg.neon` / `cfg.geometry` |
| the C ABI | ~38 `el_effect_set_*` entry points address the one neon and its geometry |

## 2. The shape: one renderer, one instance per rect

**Not** one `EdgeLightingEffect` per rect. That works with no library change,
but every effect builds its own copy of every program (each a 70-125 ms
first-draw stall on the drivers measured), holds its own viewport-sized
reduced buffer, and runs its offscreen phase after the previous effect's
composite - which splits the caller's run on a tiler, the thing the two-phase
`Render` exists to prevent. The Apple driver also keeps ~0.82 MB per
destroyed effect.

Instead `NeonRenderer` splits in two:

- **`NeonRenderer`** keeps what does not depend on a rect: the eleven programs
  and `mFailedPrograms`, `mFullscreenVertexArray`, `mBypass`, the shared-buffer
  registration, `mInitialized`, and the frame loop.
- **`NeonInstance`** (new, `neon-instance.{h,cpp}`) holds everything else, one
  per rect: `mHuePhase`, `mIntensityMoving`, `mLightBlocks`,
  `mLoopSamplesBlock`, the three LUTs, every mesh and `Annulus`, both
  `ShadeLimits`, `mGlowInnerReach`, `mGlowEmission`, `mEmission`,
  `mGlowCover`, `mGather`, `mGlowField`, `mRingField`, `mOffscreen`, its own
  reduced buffer and its own `FrameState`. The passes become its methods and
  take the programs by reference.

A frame is then:

1. `RenderOffscreen`: for each enabled instance, its passes 0-1c as today, into
   its own reduced buffer. Then, with more than one enabled instance, the
   **combine pass** (section 4) into the shared buffer.
2. `Render`: for each enabled instance, **back to front**: its fill, its
   blit, its ring - onto the caller's framebuffer, premultiplied over.

Each instance's blit and ring tile **its own** glow, so overlap never touches
the partition: the frame is N complete glows composited in order. That is
also what makes the strongest test in section 7 possible.

Most of the 6.9k lines between `neon-renderer.cpp` (4984) and its header
(1875) move into the instance; the split is also the moment to break both up
by role, along the groups the header already has.

## 3. How overlapping glows blend

Every neon write is premultiplied with alpha = its brightest channel, so the
hot core occludes what is behind it and reads as a solid tube
(`neon.frag:63-72`). Composited over in order, glow B therefore occludes
glow A too. Computed with `neonToneMap` (Reinhard on the peak channel,
`TONE_MAP_SHOULDER` 0.6, `GAMMA_EXPONENT` 0.85), A underneath and B on top,
emission in linear units before the tone map:

| A, B | ideal: `tonemap(A + B)` | over (today's blend) | screen |
| ---- | ----------------------- | -------------------- | ------ |
| same hue, tails 0.05 + 0.05 | 0.19 | 0.21 | 0.21 |
| same hue, mids 0.5 + 0.5 | 0.67 | 0.76 | 0.76 |
| red mid + green mid | (0.51, 0.51) | **(0.25, 0.51)** | (0.51, 0.51) |
| red tail 0.3 under green core 3 | (0.12, 0.86) | (0.06, 0.86) | (0.39, 0.86) |

- Same hue: over and screen agree exactly.
- Different hues: over halves the lower glow where they cross - a dark notch
  under a rotating gradient, which almost always puts two hues at a crossing.
- Screen cannot be used between instances alone with fixed-function blending
  on the caller's framebuffer: the second glow would screen against the
  background as well, and a red core over a mid-grey background comes out
  (0.93, 0.5, 0.5) instead of (0.93, 0.07, 0.07) - the solid tube is lost.
- The ideal is out of reach: each instance multiplies its cut and cutoffs in
  AFTER its own tone map, and each ring shades only its own rect at full
  resolution.

**This plan builds over in z-order** (call it option 1). Its alternative,
option 2 - every instance's blit and ring screened into a full-resolution
intermediate, then one over onto the caller's framebuffer - adds light
between rects and keeps the solid tube against the background, at the cost
of a buffer over the union of the glow boxes (up to 8 MB at 1080p in RGBA8)
and one more pass, and it forces every fill under every glow. It sits on top
of option 1 without touching the instances, so it is decision D1, taken after
the crossings have been seen on the device.

The opaque fill follows the z-order under option 1: instance B's fill covers
instance A's glow, as stacked panels would. `OpaqueMode::ALL` is the
exception that cannot follow it - it clears the whole viewport - so it is
kept to the backmost rect (D8).

## 4. The shared buffer: every rect combined

`SharedBufferId::NEON` keeps its contract word for word - the neon as the
frame shows it at the resolution scale, premultiplied, tone-mapped,
undithered, over the whole viewport, with no fill and without the one-sided
cut or the cutoffs - and that now means every enabled rect.

**It cannot be the buffer the blits read.** If every instance's pass 1b wrote
one buffer:

- the cut and the cutoffs are per instance and applied at full resolution in
  the blit; once two rects share a texel, A's blit cannot cut A without
  cutting B, and cutting at the reduced pitch instead brings back the
  staircase `glow-side-comparison.md` removed;
- each ring replaces the blit near its own line, so B's glow inside A's ring
  would have to be the shared texel with A taken out - a division by
  `1 - A`, which blows up exactly where the ring is.

So each instance keeps its own reduced buffer for its own blit, and the
shared buffer is built from them:

- **One enabled instance: no combine.** That instance's reduced buffer is the
  shared buffer, viewport-wide, exactly as today - byte-identical, no new
  pass, no new memory.
- **Two or more: the combine pass.** A new program (`neon-combine.frag`)
  draws each instance's write window (the window its `BeginWrite` drew) into
  a separate viewport-wide shared buffer, back to front, premultiplied over -
  the same blend the frame uses, so the buffer shows what the frame shows. It
  reads with `texelFetch`, 1:1, since every instance shades on the same
  viewport grid (section 5). Its cost is a reduced-resolution copy over the
  glow areas.
- **The guard band.** Each instance's buffer keeps only `BLIT_SIDE_GUARD_PX` /
  `BLIT_CUTOFF_GUARD_PX` of glow past its cut, so the combined image is the
  frame's glow plus a few pixels per rect - the deal a reader gets today.
- **Skip.** The combine runs only when an instance's buffer version moved, the
  set or order of enabled instances changed, or the viewport did. A still
  frame skips every instance's pass 1b already, so it skips the combine too.
  It gets a `NeonBypass` bit so `sequence` can see it.
- **Clear.** `BeginWrite` clears one window plus the last write's. The
  combine hands it the bounding box of the instances' windows - one
  `ivec4`, no API change.
- **Switching between one and several.** Going from one enabled instance to
  two re-registers the slot (`Unregister` the instance's buffer, `Register` the
  combined one), and back. Readers call `Find` in every `Render`, so they pick
  the new buffer up on the next frame; the switch costs one allocation and is
  logged once.
- If option 2 (D1) is ever built, the combine switches to screen with it, and
  its alpha, `1 - prod(1 - a_i)`, sits slightly above the max-channel alpha a
  single rect writes; the contract would say so.

## 5. Memory: the instances' buffers shrink to their regions

Once the shared buffer is a separate image, an instance's own reduced buffer
no longer has to cover the viewport. With two or more enabled instances each
one is sized to its glow region, rounded to `REGION_ALLOC_STEP`, as it was
before the shared buffer.

**The region is a window of whole texels of the viewport's reduced grid**:
its origin snapped to `floor(viewport * scale)`'s lattice, the way
`GetFieldRegion` / `GetSubWindow` already place the glow field on it. So every
texel centre lands where it does in the viewport-wide buffer, pass 1b writes
the same values, the blit reads them through an offset uv, and the combine
copies them 1:1. That is what makes byte-identity a reachable criterion for
this step rather than "within a level".

| 4 rects, 1080p, scale 0.5, RGBA16F | reduced buffers |
| ---------------------------------- | --------------- |
| every instance viewport-wide, plus the combined buffer (step 3) | 5 x 3.96 = 19.8 MB |
| regions + one combined viewport buffer (step 4, measured) | 3.96 MB + 7.11 MB = 11.1 MB |

(3.96 MiB is the viewport-wide buffer: 960 x 540 x 8 bytes; the plan's 4.1 MB
is the same in decimal megabytes.) At 4K multiply the viewport-wide one by four:
5 x 15.8 = 79.1 MB against 15.8 + 19.4 = 35.2 MB. The regions are the glow
windows of the step-4 gate's rects, snapped to 32 texels, so they are set by how
much of the screen the rects' glow covers; a rect whose glow fills the screen
(the production band) gains nothing and pays the combined buffer on top. The
RGB10_A2 work on `reduce_buffer_size` (I109) halves both. The per-instance
tables (emission, glow cover, gather, the two fields) come on top, unchanged by
step 4: the whole neon's texture memory for 1-4 rects is in the step 4 section
of [`neon-multi-rect-implementation.md`](neon-multi-rect-implementation.md).

## 6. Steps

Each step lands on its own and is gated on the checks it names.

### Step 0 - baseline

Record, on the current tree, for the twelve `check` scenes and the `cover`
set: the frames, the shared buffer, `time` in `still` / `hue` / `intensity` /
`lights`, and the neon's GL memory (the probe recipe in the 2026-10-22 memory
review). Every later step compares against these.

### Step 1 - extract `NeonInstance`, one rect, byte-identical

Purely mechanical: the per-rect members of section 2 move into `NeonInstance`,
`NeonRenderer` holds one by value, the passes move with them and take the
programs by reference. No config change.

Gate: `check`, `partition`, `sequence`, `shared-buffer`, `clock` pass;
`generate --set cover` and every page image byte-identical to step 0; `time`
within noise in all four modes.

### Step 2 - the config and N instances on the frame

- **As first built** (superseded by step 2b below): `Config` gained
  `std::vector<NeonRect> extraNeons` (`NeonRect { RectGeometry geometry;
  NeonConfig neon; }`) with accessors `GetNeonCount()`, `GetNeonGeometry(i)`,
  `GetNeon(i)`, instance 0 staying `geometry` + `neon`. `MAX_NEON_RECTS` (4)
  caps the count; the renderer clamps and logs past it.
- `NeonRenderer` keeps a vector of instances, one per entry, created and
  released as the count changes. Identity is the index (D5).
- **Change detection per instance.** `OnConfigChanged` hands instance `i` its
  own pair and compares it against its own last pair; the global inputs
  (`debug.opaqueOnly`, the viewport) go to all. An animation of instance 1
  must NOT clear instance 0's `mOffscreen.reusable` or its fields' schedules -
  the I47 rule ("gate on your own fields only") one level down.
- `NeonConfig::resolutionScale` becomes the layer's, read from instance 0;
  the extras' value is ignored and documented so (D2), because the combine and
  the region snapping need one grid.
- `NeonConfig::enable` is per instance; the layer releases its buffers when
  every instance is disabled, and `DebugRenderer`'s glow test reads "any
  rect enabled" (D9).
- `OpaqueMode::ALL` on any rect but the backmost enabled one falls back to
  `NONE` in config validation, logged (D8).
- The frame: section 2's loop, option 1. In this step every instance keeps a
  viewport-wide buffer and the shared buffer stays instance 0's - correct for
  one rect, knowingly incomplete for several until step 3.

Gate: everything in step 1 still byte-identical with no extras; the new
`instances` check (section 7) byte-identical; `sequence` extended (section 7)
passes.

### Step 2b - `NeonConfig` becomes a group of per-rect configs

An owner decision taken after step 2: the additive `extraNeons` shape is
replaced by a group, so that rect 0 is not special in the type.

```cpp
typedef struct NeonRectConfig { RectGeometry geometry; bool enable = true; /* every per-rect field */ } NeonRectConfig;
typedef struct NeonConfig { bool enable; float resolutionScale = 0.5f; std::vector<NeonRectConfig> rects{1}; } NeonConfig;
```

- `Config::geometry`, `Config::extraNeons` and `NeonRect` are removed.
  `MAX_NEON_RECTS` (4) caps `rects.size()`. `Config::GetPrimaryRect()`,
  `GetPrimaryRectOrDefault()`, `GetPrimaryGeometry()` (the other layers, D4),
  `GetDrawnNeonRectCount()` and `IsAnyNeonEnabled()` replace the step-2 helpers.
- D2 and D9 are resolved by the types: the scale is the layer's and `enable`
  is two fields (the layer's and each rect's). D10 is new: an empty `rects` is
  legal and draws nothing.
- Animations and the C ABI address `rects[0]` until step 5 adds a target; the
  layer switch is `NeonConfig::enable`.

Gate: step 2's, with the default one-rect config byte-identical to the
baseline.

### Step 3 - the combined shared buffer

The combine pass, its program, its skip and `NeonBypass` bit, the re-registration
on 1 <-> N, all of section 4.

Gate: `shared-buffer` on multi-rect scenes (section 7); with one rect the
shared buffer byte-identical to step 0 and no combine draw recorded by
`PassRecorder`; on a still multi-rect frame, no combine draw either.

### Step 4 - region-sized instance buffers

Section 5. Only with two or more enabled instances; one instance keeps the
viewport-wide buffer it shares.

Gate: frames and combined buffer byte-identical to step 3; memory measured
for 1-4 rects at 1080p and 4K; `time` per mode for 1-4 rects against N single
rects.

As built, the frames could not be byte-identical with two or more rects
drawing: the blit's bilinear read of a window-sized texture rounds one level
differently from the grid-sized one's. The owner accepted (2026-12-05) at most 1
level on those frames, with each rect's own reduced buffer checked texel for
texel instead (within two half-float ulps: the viewport shift in pass 1c); see
"Where it is not byte-identical" in the implementation document.

### Step 5 - animations, the C ABI, the demos, the docs

- **Animations** gain a neon target: `Animation::SetNeonTarget(i)`, default 0.
  Since step 2b they write `cfg.neon.rects[0]` (no-op when empty), so the
  target is the index they write: `neon-animations.h` and
  `FieldBoundAnimation` take it from one place (`GetPrimaryRect()`), and
  `AnimationManager::Apply` need not swap anything.
- **C ABI**, additive only (never a changed arity):
  `el_effect_set_neon_count` / `el_effect_get_neon_count`,
  `el_effect_set_neon_target(handle, index)` - every existing neon and
  geometry setter, getter and `el_effect_read_*` (rect 0 since step 2b; the
  layer enable and scale are the group's and ignore the target) addresses the
  targeted rect, default 0 - and `el_animation_set_neon_target`. One addressing
  parameter instead of a parallel `_at` family of ~38 functions, per the
  ABI's own rule; the cost is a piece of state on the handle (D3).
  **Built, then taken out on 2026-12-05** at the owner's request, to finish
  the C++ feature before committing to a C surface: the C ABI addresses
  `rects[0]` again, as after step 2b, and `demo-capi` and `capi-check` went
  with it. `git show 06ac150` is the build; D3 stands for when it returns.
- **Demos**: the C++ demo's `DebugUI` gets an instance picker and count;
  `demo-capi` the same through the ABI.
- **Docs**: `config-reference.md`, `upgrade-notes.md` (the per-instance
  `enable` and the layer-wide scale), `cpp-design.html`, `implementation.md`,
  `CLAUDE.md`'s architecture section, and this plan's status line.

### Step 6 (deferred, D1) - screen between rects

Only if the crossings in step 2 show the notch on the target device:
section 3's option 2, and the combine switched to match.

## 7. Verification

- **`instances` (new `neon-scale-check` mode) - the reference test.** N rects
  drawn by one renderer against the same N rects drawn by N separate
  single-rect `NeonRenderer`s, each `RenderOffscreen` + `Render` in turn onto
  one target. Under option 1 every instance is a complete glow composited
  over in order, so the two must be **byte-identical** - frame and, from
  step 3, the combined buffer against the N single buffers combined on the
  CPU (over, in double, compared within half-float rounding).
- **`sequence`** gains per-instance moves (one rect animating while the others
  hold), adding / removing / reordering instances, and toggling one
  instance's `enable`. The bypassed-vs-exact comparison stays byte-identical;
  and `PassRecorder` asserts that a frame where only instance 1 moved draws no
  pass 1a / 1b of instance 0.
- **`shared-buffer`** runs on multi-rect scenes: a probe reader must be handed
  a ready buffer, its light on every rect's line must not fall short of the
  frame's, and a still frame must not move its version.
- **`partition`** is unchanged: the tiling is per instance.
- **Timing**: `time --mode still|hue|intensity|lights` at 1-4 rects. The
  expectation is about N times one rect's GPU cost, plus the combine; anything
  well above it is a finding.

## 8. Risks to measure, not assume

- **One program drawing several FBOs in one frame.** `mShadeShader` will draw
  N instance buffers per frame, unblended. Build AB of the resolution-scale
  plan (one program drawing an offscreen buffer unblended AND the caller's
  framebuffer blended) measured 93-624x slower on the AMD macOS driver. N
  targets in the SAME state is a different case and is expected to be fine,
  but it is the first thing to time on the AMD 5300M in step 2. Fallback: an
  object per instance for the offscreen programs, paying their compile on the
  instance's first frame.
- **Uniform cache churn.** `ShaderProgram` skips an upload when the bytes
  match the last one; instances alternating on one program defeat that, so
  every uniform uploads on every instance's draw. CPU cost; measure it in
  `intensity` mode, which is CPU-bound on the AMD.
- **Correlated dither.** The output dither (`neonDither`) depends only on the
  pixel, so two rects' blits add the same noise where they overlap: up to a
  full level there instead of half. Look for it in step 2; an offset per
  instance in the noise would decorrelate it.
- **Per-draw driver allocations.** On the M2 the per-frame `alloc` lines are
  the GL driver's, per draw; N instances multiply them. Count them in
  `layer-check`.

## 9. Open decisions

| | decision | proposed |
| - | -------- | -------- |
| D1 | blend between overlapping glows | over in z-order now; screen into an intermediate (option 2) only if the device shows the notch |
| D2 | resolution scale | layer-wide. **Resolved by type in step 2b:** `NeonConfig::resolutionScale`, a field of the group, not of a rect |
| D3 | C ABI addressing | a target index on the handle (`el_effect_set_neon_target`); the alternative, an index on every call, is a parallel family. Built in step 5 and removed again on 2026-12-05 (C++ first); the choice stands for when it returns |
| D4 | the other layers | droplets, flare, debug strip and markers follow instance 0; the wireframe could draw every rect's box (small, optional) |
| D5 | instance identity | the index - removing instance 1 of 3 re-keys instance 2, which costs it one rebuild frame; stable ids only if that shows up |
| D6 | maximum | `MAX_NEON_RECTS` = 4 |
| D7 | fills | per instance, in z-order: a front rect's fill hides the glows behind it |
| D8 | `OpaqueMode::ALL` on a rect other than the backmost | honoured only on the backmost enabled rect; anywhere else it falls back to `NONE` and is logged once per change. Its fill is a `glClearBufferfv` over the whole viewport (`renderFillPass`), so on a front rect it would wipe every glow and fill drawn behind it. Config validation does the fallback, so the active config shows what is drawn |
| D9 | what `enable` means | **Resolved by type in step 2b:** `NeonRectConfig::enable` is the rect's switch (default true) and `NeonConfig::enable` is the layer's, today's meaning. The layer counts as on while it is set and any rect is (`Config::IsAnyNeonEnabled`), which is what releases its buffers and what `DebugRenderer`'s "glow visible" test reads. `el_effect_set_neon_renderer_enabled` maps to the layer switch; a per-rect enable has no C setter until step 5's target index |
| D10 | an empty `rects` | legal, means "no neon drawn" (instance 0 stays alive, disabled, because it owns the registered shared buffer). The default config has one rect. Every consumer is safe on it: renderers read a default rect, animations no-op, a C rect setter returns `EL_ERROR_INVALID_HANDLE` and a getter reads a default rect |

## 10. What the change does to the features that exist

With one rect every feature below is untouched - that is the
byte-identity gate of steps 1 and 2. This is what happens once a host adds a
second rect; it comes from every reader of `config.neon` / `config.geometry`
outside `NeonRenderer` (26 files).

**Per rect, and otherwise unchanged:** the emission table, the gather, pass
1b, the edge ring and the blit (their tiling stays per rect); the hue and
intensity fields and their `LazyBake` (no compile on a new rect's first
frame, one bake); the glow coverage table and its idle release; the glow
inner reach; the hue phase. GPU cost grows about N times.

**Needs care:**

- **Skip keys.** `OnConfigChanged` clears the reuse on any change to
  `config.neon` or `config.geometry` today (a rect's own fields since step 2b); split per rect, a change to rect 1
  must not clear rect 0's (step 2's change detection, tested by `sequence`).
- **`resolutionScale`** is the layer's (D2, a field of the group).
- **The fill** follows the z-order (D7), and `ALL` needs D8.
- **`enable`** needs D9.
- **The output dither** doubles in amplitude where two rects' blits overlap
  (section 8).
- **Crossings** under over (section 3).
- **The shared buffer** keeps its contract and its format; its object changes
  between one rect and several (section 4), which a reader that calls `Find`
  every `Render` - as `DebugRenderer` does - never notices. A reader keeping
  the `shared_ptr` across frames would hold a released, not-ready buffer:
  safe, and blank.

**The other layers follow rect 0** (D4, via `Config::GetPrimaryGeometry()`): the droplets' band
(`droplets-renderer.cpp`), the flare's sun (`GetSunFragPosition`), the debug
strip, markers and wireframe. The spotlight reads none of it; a host that
sets its `clipArea` to the rect still has one area.

**Animations, the C ABI, the demos and the tools** keep addressing rect 0
until step 5: the presets and `FieldBoundAnimation` through the target swap,
the 113 neon and geometry accesses in `el-effect.cpp` and the 6 in
`el-deprecated.cpp` through the target index, `debug-ui.cpp` (72) and the
hotkeys in `main.cpp` through a rect picker, mirrored by hand in `demo-capi`.
Every existing `neon-scale-check` mode keeps testing one rect;
`neon-guide-figures` is unaffected.

**Cost per extra rect:** its region-sized reduced buffer, its emission table,
gather buffer and coverage table (about 0.25-1 MB), its fields while they are
used; plus, once there are two, the one viewport-wide combined buffer (4.1 MB
at 1080p and 0.5). CPU: uniform uploads stop being skipped (section 8).
