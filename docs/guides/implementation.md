# Implementation

The short version of how this library is put together and how a frame runs.
For depth, see [`neon-onboarding-guide.md`](neon-onboarding-guide.md) (the
neon from first principles, every pass and config field),
[`effect-reference.md`](effect-reference.md) (per-parameter behaviour), and
[`neon-renderer-reference.html`](../pages/neon-renderer-reference.html)
(every uniform, constant and derivation in the shader). The long version of
this page, with diagrams of ownership, the frame and the neon's skip keys, is
[`cpp-design.html`](../pages/cpp-design.html). When any of them disagrees with the
headers under `lib/include/`, the headers win.

## 1. What gets built

`cmake -S . -B build -G Ninja && cmake --build build` produces four artifacts:

| Artifact | What it is |
|---|---|
| `build/lib/libedge-lighting.a` | The C++ static library. The real implementation. |
| `build/lib/libedge-lighting-c.dylib` | Flat `extern "C"` wrapper for FFI / P-Invoke. |
| `build/demo/edge-lighting-demo` | ImGui demo against the C++ library. |
| `build/demo-capi/edge-lighting-capi-demo` | The same UI against only the C ABI. |

macOS arm64 only in practice: `external/lib/` ships macOS GLFW binaries and the
imported location is hardcoded to `libglfw.3.dylib`. The `PLATFORM_WINDOWS` /
`PLATFORM_LINUX` branches in the root `CMakeLists.txt` are unfinished
scaffolding.

## 2. The one structural idea

`EdgeLighting::EdgeLightingEffect` ([`core/edge-lighting.h`](../../lib/include/core/edge-lighting.h))
is an **orchestrator**. It owns no drawing code. It owns state and a list of
renderer plugins, and forwards to them:

```
Config (base) ─┐
               ├─► active Config ─► for each renderer: Update / Render
animations ────┘
```

Concretely it holds:

- a **base** `Config` - the shapes (`Config::shapes`, the outlines every layer follows by id, E1) plus one sub-config per renderer. What
  `SetConfig` writes and `GetConfig` reads.
- an **active** `Config` - base with animation overlays composited on top. What
  renderers actually see, readable via `GetActiveConfig()`.
- a `Clock` (play/pause time accumulator).
- an `AnimationManager` (by `unique_ptr`).
- a `vector<shared_ptr<BaseRenderer>>`, registered by the host.

Renderers are independent visual layers with no scene graph and no depth
sorting. They composite by blending, list order is stacking order, and any
subset can be enabled.

## 3. Per-frame control flow

Two calls per frame, from the host:

**`Update(dt)`** - [`edge-lighting.cpp:38`](../../lib/src/core/edge-lighting.cpp)

1. Tick the clock, advance every attached animation by the clock delta.
2. Rebuild the active config (`refreshActiveConfig()`).
3. If the active config actually changed, call `OnConfigChanged(active)` on
   every renderer.
4. Call `Update(ctx)` on every renderer, `ctx` being a `FrameContext`
   (`renderer/frame-context.h`: delta time, clock time, and a target that is zero
   here, since `Update` has none).

`clockTime` is a `double` (`Clock`, and `FrameContext::clockTime`):
an effect may run for days, and a float clock stops moving at 60 fps past 2^19
s (~6.07 days). No shader is handed it. Each renderer reduces it on the CPU, in
double, to the bounded phase its shader reads: the neon's `uHuePhase`, the
flare's `uRotation`, the droplets' wrapped `uDropTime`. Each is a
`PhaseAccumulator` (`animation/clock.h`) - the config's rate INTEGRATED over the
clock, not multiplied by it, so a rate that changes moves the phase at that
rate; while a rate holds it equals `GetCyclePhase` / `WrapPeriod` exactly. `neon-scale-check clock` checks the frames at a
10-day start time against the same frames from 0.

**`Render(w, h)`** - in two phases, each over every renderer in registration
order: `RenderOffscreen(w, h, clockTime, active)` - every layer's offscreen
work (the neon's passes 0-1r; below scale 1.0 the lens flare's and the
spotlight's draws into their scaled buffers) - then
`Render(w, h, clockTime, active)` - every layer's composite onto the caller's
framebuffer. So the caller's target is drawn in one unbroken run, and a layer
reading another's shared buffer (`SharedBufferRegistry` / `SharedBuffer`, the
neon's reduced buffer) sees this frame's wherever it sits in the order.

The step-3 condition matters and is easy to misread: `SetConfig` returns early
when the base is unchanged, and `refreshActiveConfig` returns early when the
composited result is unchanged. So `OnConfigChanged` is **not** a per-frame
callback. An idle effect never fires it; an effect with a running animation
fires it on nearly every frame. Renderers can therefore treat the call as
meaningful, but must still gate their own rebuilds (§5).

## 4. The renderer contract

Subclass `BaseRenderer` ([`renderer/base-renderer.h`](../../lib/include/renderer/base-renderer.h)),
four virtuals:

| Method | When | Job |
|---|---|---|
| `Initialize()` | once | Compile shaders, allocate GL objects. Returning false makes the orchestrator drop the renderer. |
| `OnConfigChanged(cfg)` | on change | Re-bake whatever the changed fields feed. Dirty-gated internally. |
| `Update(dt, t, cfg)` | every frame | Time-based state that is not drawing (e.g. the neon's colour cross-fade). |
| `Render(w, h, t, cfg)` | every frame | Bind and draw. |

Five renderers ship, registered by the demo in this order - which is also the
compositing order, since they blend onto one another in the order they draw:

| # | Renderer | Layer |
|---|---|---|
| 1 | `NeonRenderer` | The neon stroke: an emission pre-pass, the opaque fill, the gather, and - below `resolutionScale` 1.0 - a scaled buffer plus its blit, with a full-resolution ring re-shaded around the edge. |
| 2 | `DropletsRenderer` | Rain-on-glass in a band hugging the perimeter. Screen-space gravity, self-lit, no framebuffer capture. Always full-res. |
| 3 | `LensFlareRenderer` | Sun plus hex-aperture flare as one fullscreen premultiplied pass. The sun rides the perimeter, and - below `resolutionScale` 1.0 - a scaled buffer plus its blit. |
| 4 | `SpotlightRenderer` | Freely placed and aimed cones of light, as one screened pass over solved per-lamp strips. The odd one out: not a perimeter effect, reads only `Config::spotlight`, and - below `resolutionScale` 1.0 - a scaled buffer plus its blit. See [`spotlight-renderer.md`](spotlight-renderer.md). |
| 5 | `DebugRenderer` | The LUT strip, colour-stop markers and the 1px bounding box. **Last on purpose** - it annotates what the layers under it drew, so its overlays have to sit above all of them. Always full-res. |

`DebugRenderer` being last is the one position in that list that is load-bearing
rather than incidental, and the C ABI's `el_effect_init_with_renderers`
registers it last too. The bit `DebugRenderer` holds in `el_renderer_flags_e` is
the top one for the same reason: a content layer added later takes the next
dense bit and never renumbers it.

That list is only the DEFAULT order, though: layers composite by blending, so a
layer lands on whatever was drawn before it, and a host can choose differently.
The core owns the order: every renderer has a `RendererId`
(`BaseRenderer::GetRendererId`), registered in `RendererRegistry`, and
`EdgeLightingEffect` builds and reorders by id - `AddRenderer(RendererId)`,
`GetLayerOrder`, `SetLayerOrder`, `GetDefaultLayerOrder` - with
`SetRendererOrder` underneath for pointers. A built-in's id is its
`RendererLayer` bit; a host's own renderer registers once and gets an id with
bit 31 set, and the layer calls treat every registered renderer, customs
included, as one permutation. The effect names no concrete renderer: the five
are listed in `lib/src/renderer/builtin-renderers.cpp`. The C
ABI's flag bits are the same values as the built-in ids, so its calls only forward:
`el_effect_init_with_renderer_order` registers the listed layers, bottom first;
`el_effect_set_renderer_order` reorders an initialised effect with no re-init;
`el_effect_get_renderer_count` / `el_effect_get_renderer_at` read it back. The
motivating case is the spotlight: below the neon, the neon composites over the
cones by its own coverage instead of the cones adding onto the neon.

**There are no forked renderer pairs left.** Both layers that had one now carry
the half-res path as a resolution scale on a single renderer: `NeonConfig::
resolutionScale` and `LensFlareConfig::resolutionScale`, where the flare's 1.0 draws
straight onto the target and anything lower renders into a scaled buffer and
blits back; the neon has one path at every scale (default 0.5; 1.0 is a
full-size buffer), re-shading a thin ring around the edge at full
resolution, from the same `neon.frag` compiled as a second program. One
`.cpp` each and one copy of every shader stage, no pair to keep in step and no
way to double-draw. (The neon's gather is a pass of its own, `neon-gather.frag`,
the only place its loop lives; `neon.frag` reads what that pass stored.) See
`docs/design/neon-unification-plan.md`, which also records how both merges were verified.

To add a renderer: subclass `BaseRenderer`, add a sub-config struct to `Config`
with `operator==` and its `FieldDescriptor` rows (`config-fields.cpp`, a `FieldId`),
register it in [`demo/src/main.cpp`](../../demo/src/main.cpp), and add its name to
`demo-common/src/layer-order-panel.cpp`. There is no ImGui section to write: both
demos draw every field from the table (section 12).

## 5. Change detection

`Config` and every sub-struct define `operator==` / `operator!=` over all their
fields. Two mechanisms depend on it:

- the orchestrator's active-config comparison, which decides whether
  `OnConfigChanged` fires at all;
- each renderer's internal dirty flags, which decide which rebuilds run.

`NeonRenderer::OnConfigChanged` ([`neon-renderer.cpp:354`](../../lib/src/renderer/neon-renderer.cpp))
is the pattern: snapshot dirtiness against `mCurrentConfig` before overwriting
it, then run only the rebuilds whose inputs moved - perimeter samples, draw-quad
geometry, gradient LUT, segment atlas, arc atlas.

**Adding a field without adding it to `operator==` silently breaks rebuilds.**
That is the single most common way to introduce a bug here.

## 6. How the neon shader works, in a paragraph

No geometry is built for the glow. One quad is drawn, oversized to cover
everywhere light can land, and the fragment shader answers two questions per
pixel:

- **`d`** - exact signed distance to the rounded-rect outline, from a six-line
  analytic SDF (`sdRoundBox`). Negative inside, positive outside. Drives
  brightness via three stacked layers: filament (generalized Gaussian, gain
  12), halo (closed-form `1/d^2`), bloom (closed-form `1/d`). Corners need no
  special case because every distance contour is itself a rounded rectangle.
- **`t`** - position around the perimeter in `[0, 1)`, recovered geometrically
  by finding the nearest outline point and identifying which of the eight
  pieces (four edges, four corner arcs) it landed on. Drives colour and arc /
  segment gating. Matches `GeometryUtils::GetPointOnRectangle` exactly so
  CPU-authored positions line up with what the shader draws.

Multiply the two, tone map hue-preservingly, apply gamma, emit premultiplied
alpha (coverage = brightest channel) so the effect composites over arbitrary
content rather than only adding light.

Before that quad runs, the neon renderer executes an **emission pre-pass**.
The gather's per-sample work - the arc winner-take-all, the segment bells, the
LUT fetches - is a pure function of `(si, uHuePhase, config)` and does not vary per
fragment, so it is baked into an `N x 2` RGBA16F table
(`neon-emission.frag`) that the gather then reads with `texelFetch` - and
only on the frames one of its inputs moved, since nothing else writes it.
Per-fragment cost is `O(samples)` rather than `O(samples * (arcs + segments))`.
The invariant that keeps the split honest: **a pure function of
`(si, uHuePhase, config)` belongs in the pre-pass; anything that reads `vPos`
belongs in the main shader.**

A second pre-pass bakes the **glow coverage table** (`neon-glow-cover.frag`):
for each of the outline's eight pieces - four straights, four corner arcs -
how lit that piece is as the halo and the bloom see it from a fragment, its own
coverage over its own extent weighted by each layer's kernel, in closed form
for the arcs and numerically for the segments' bells. The halo and bloom are a
sum over those pieces, and each piece's share is scaled by its own read of
that table (one linear fetch), not by one coverage gathered around the
fragment: the gathered one let an unlit stretch keep a faint line of light
along it and dimmed lit edges' light reaching a dark one (V19 and V20 in
[`review-findings.md`](../records/review-findings.md)), and a table per perimeter rather
than per piece spilled light round each corner (V21). Where each piece's
coverage sits in the table is in `neon-pieces.glsl`, which both the bake and
`neon.frag` include. The table depends on the arcs, the segments, the rect's
shape and the glow radius only, so it is re-baked on a config change and never
on time. Its width follows the rect and the halo width (`GetGlowCoverWidth`,
256-1024 columns), and its layout is stored with it, so the bake and every
read agree on it (I59). The segments' bells, far wider than an arc's feather,
are baked into a narrow table of their own and copied into the main one by a
fill pass (`neon-glow-cover-fill.frag`, I60), so `neon.frag` still reads one
texel per piece.

The same split pays a second time, at every `resolutionScale`. The gather is
the only part of the shader that is both expensive and smooth across the
screen, so it runs alone, in a pass of its own (`neon-gather.frag`,
`gatherPerimeter`), on a grid set by its own smoothness (about two texels per
colour kernel - far coarser than the reduced buffer), and stores its four
results in a small buffer. `neon.frag` reads those results back with a
bilinear fetch and shades the glow twice, as two program objects: at
`resolutionScale` into the reduced buffer, and at full resolution in a thin
ring around the edge. The line and every edge near it are shaded at full
resolution, as with no scale at all. Everything outside the ring is the
reduced buffer, bilinear-blitted; at 1.0 that buffer is simply full size.
Frames that move nothing skip the offscreen passes, and frames where only the
hue or the intensity moves composite a baked hue-invariant field instead of
shading (Part 5.5 of [`neon-onboarding-guide.md`](neon-onboarding-guide.md)).

The full derivation, including the closed forms, is in
[`neon-renderer-reference.html`](../pages/neon-renderer-reference.html);
the pre-pass has its own design note in
[`emission-prepass.md`](../design/emission-prepass.md), and the edge ring in
[`neon-resolution-scale-plan.md`](../design/neon-resolution-scale-plan.md) (sections 7
and 13). For the whole pipeline walked once in order, pass by pass and field
by field, start with [`neon-onboarding-guide.md`](neon-onboarding-guide.md).

## 7. Shader and C++ interop

**Shaders are embedded at build time, not loaded at runtime.**
[`lib/shaders/generate-shaders.cmake`](../../lib/shaders/generate-shaders.cmake)
(plain CMake, run with `cmake -P` from a custom command in
[`lib/CMakeLists.txt`](../../lib/CMakeLists.txt)) reads each program named in
[`lib/shaders/shader-list.cmake`](../../lib/shaders/shader-list.cmake), resolves
its `#include` lines, and writes `build/lib/generated/shaders.h` with each source
as a `const char* const` raw string in `EdgeLighting::ShaderSource::*`. No
runtime file I/O, no shader directory to ship.

- The GLSL version line comes from `lib/CMakeLists.txt` (`330 core` on desktop,
  `300 es` on the mobile branches).
- `#include "renderer/neon-tuning.h"` pastes in
  [`renderer/neon-tuning.h`](../../lib/internal/renderer/neon-tuning.h)
  verbatim, so tuning constants are shared between shader and C++ and cannot
  drift. That is why the file is `#define`-based: GLSL ES 3.00 has no
  `constexpr` and rejects the `f` literal suffix, so plain macros are the only
  form valid in both languages. A `.glsl` chunk is included the same way
  (`#include "neon-common.glsl"`).
- Editing a shader, a chunk or a tuning header re-runs only that command (under
  Ninja it writes a depfile of every file it read): no re-configure.

**Adding a shader is one new file plus one line** in
`lib/shaders/shader-list.cmake`. The build fails, naming the file and line, on
an `#include` it cannot find.

Bulk data reaches the shader three ways:

- **UBOs** (std140): `LoopSamplesBlock` (128 perimeter points),
  `SegmentBlock`, `ArcBlock`. Per-frame values that the shader indexes.
  `ArcBlock`'s `.w` is a bitmask, not a bool: bit 0 is "has own colour
  stops", bits 1 and 2 record whether another arc abuts this one's tail /
  head, which is what picks each endpoint's feather direction. Packed by
  `PackArcFlags` in both renderers.
- **LUT textures**, all baked on the CPU as **RGBA8** - float textures are
  deliberately avoided for edge-device compatibility. Two shapes, and
  confusing them is silent:
  `uGradientLUT` is a 256x1 colour **ring** - `GL_REPEAT` on U (which makes
  hue rotation a single addition), baked with `ColorUtils::SampleRing`.
  `uSegmentLUT` and `uArcLUT` are 128-wide **span** atlases, one row per
  segment / per arc - `GL_CLAMP_TO_EDGE` on both axes, baked with
  `ColorUtils::SampleSpan`, which holds the end colours instead of wrapping.
- **The emission table** (`uEmission`) - the pre-pass's output (§6): `N x 2`,
  `GL_RGBA16F`, `GL_NEAREST`, read only with `texelFetch`. Falls back to
  `GL_RGBA8` where the driver refuses float colour rendering. Allocated once in
  `Initialize` rather than per frame - `N` is `NEON_MAX_LOOP_SAMPLES`, the
  sample-count CEILING, so the size never changes and `numSamples` only bounds
  how much of it the gather reads.

## 8. Animation

Three layers, low to high:

| Layer | File | What it is |
|---|---|---|
| `Modulator` | [`animation/modulator.h`](../../lib/include/animation/modulator.h) | Header-only pure functions `time -> float`. `Constant`, `Oscillator`, `Ease`, `Sequence`, `Multiplier`, `Adder`, `Remap`. No coupling to `Config`. |
| `Animation` | [`animation/animation.h`](../../lib/include/animation/animation.h) | Modulators plus play state, `PlaybackMode` (LOOP / ONE_SHOT) and `EndAction` (HOLD_CURRENT / HOLD_END / HOLD_START / RESTORE). Two-phase: `Update(dt)` advances, `Apply(cfg)` writes. `AnimationGroup` is itself an `Animation`. |
| `AnimationManager` | [`animation/animation-manager.h`](../../lib/include/animation/animation-manager.h) | The attach list. `Update` and `Apply` fan out in attach order. |

Ready-made presets are recipes in `animation/animation-recipes.h`
(`MakeIntensityPulse`, `MakeArcWipe`, `MakeSegmentTravel`, `MakeOutlineTracer`,
...): functions that return a configured `FieldBoundAnimation`, so a preset is
an ordinary animation. `FieldBoundAnimation`
instead binds modulators to channels of the field table at runtime, phase-locked
on one shared clock: `Bind(FieldId, FieldIndex, component, modulator,
ComposeMode)`, one call for any float leaf or vector component (a segment's
boost, an arc's start, a stop's green, a lamp's angle). Channels combine by
mode: `OVERRIDE` writes in attach order (the last wins), `ADD` and `MULTIPLY`
are collected by the manager and applied after every animation as
`(v + sum(ADD)) * product(MULTIPLY)`, so their attach order cannot matter. The manager hands its collector to
`Apply(cfg, composer)` explicitly; a nullptr composer applies them at once.
An animation that has to create what it drives (a segment, an arc) says so with
`RequireElements`, which grows the vector before its bindings write.

Each animation writes ONE neon rect, `Animation::GetNeonTarget()` (default 0),
reached through `Config::GetNeonRect(index)`; an animation whose rect does not
exist writes nothing.

Because the effect embeds the manager, hosts do not hand-composite: call
`effect.Attach(anim)` then `anim->Play()`, and each `Update` rebuilds the active
config. `EndAction::RESTORE` is the "revert to base" end action: because that
active config is rebuilt from the base every frame, a stopped RESTORE animation
inside an effect writes nothing and the base (host edits included) shows through;
`Detach` gives the same result. Applied standalone to a persistent config
(`Animation::Apply(cfg)`, `el_animation_apply`) it instead writes its
`CaptureBaseline` snapshot once per stop.

## 9. C ABI

`libedge-lighting-c` ([`lib/capi/`](../../lib/capi)) is a flat `extern "C"`
surface. `edge-lighting-capi.h` is the single public include, aggregating
`el-types.h`, `el-effect.h`, `el-field.h`, `el-animation.h`, `el-modulator.h`.

- Three opaque handle families - effect, animation, modulator - defined in
  `capi-internal.h`. Attaching an animation does not transfer ownership.
- Each effect handle carries a **staging `Config`**. Every field setter
  (`el_effect_set_bool|i32|f32|vec2|vec3|vec4`, `el_effect_resize`)
  mutates staging and *nothing else*; every getter reads staging
  back, *not* the animation-overlaid active config. Staging reaches the
  effect in `el_effect_update`, which is the only place that calls
  `SetConfig` - so a host that sets config and then calls only
  `el_effect_render` renders the previous frame's config. `el_effect_capture`
  re-syncs staging from the effect's base.
- No C++ exception crosses the boundary; everything maps to `el_result_e`.
- **Neon rects**: the C ABI addresses the first rect only (`rects[0]`); every
  per-rect field goes there (the shapes are not under this rule: `EL_COLLECTION_SHAPES`
  is addressed by `index.item` and is resizable) (a `rect` index other than 0 is
  `EL_ERROR_NOT_SUPPORTED`), and the group's fields (`EL_CFG_NEON_ENABLE`,
  `EL_CFG_NEON_RESOLUTION_SCALE`) address the group. A C host draws
  one rect. The rect count and target calls were taken out on 2026-12-05 until
  the C++ feature settles.
- **Generic field surface (the only way to read or write config).** `el-field.h`
  gives typed get / set of every `Config` leaf by `el_field_e` and an
  `el_field_index_t {rect, item, stop}`
  (`el_effect_set/get_bool|i32|f32|vec2|vec3|vec4`), `el_effect_get_count` /
  `el_effect_resize` for the collections, and `el_field_*` / `el_collection_info`
  introspection. It works on the staging config, needs no GL (so it runs before
  `el_effect_init*`), validates from the C++ field table's descriptors in one
  place, and addresses rect 0 only. The per-field functions it replaced
  (`el_effect_set_intensity`, `_set_arc`, `_set_color_stop_count`, ... and the
  `el-deprecated` shims) were removed in step B3b; `el-effect.h` keeps only the
  lifecycle, clock, layer order and animation attachment. `upgrade-notes.md` section 11 maps old
  to new.
- Enum ABI parity is enforced by a wall of `static_assert`s at the top of
  `capi-internal.h`. **Reordering or renumbering a mirrored C++ enum means
  adjusting those asserts** - append new values at the end.
- Symbols are hidden by default; only `EL_API`-marked `el_*` functions export.
- **Lifecycle.** `el_effect_create` makes a handle that owns only its staging
  `Config` - no GL state, no renderers - so a host can build it before a context
  exists. `el_effect_init` (the whole stack in the default order),
  `el_effect_init_with_renderers(mask)` or `el_effect_init_with_renderer_order`
  constructs the effect and its layers, and must run on the GL thread with a
  current context. `el_effect_destroy` tears it down.
- **Config goes through the generic field surface** (`el-field.h`): typed
  `el_effect_set_* / get_*` calls take an `el_field_e` and an
  `el_field_index_t`, and every refusal (type, finiteness, range, index) is
  decided from the field table's descriptor. There is no short-circuit for an
  unchanged write and no per-change `LOG_I` any more: a set stores what it is
  given, and only a refusal logs (ERROR for a caller mistake, WARN for a plain
  out-of-range value).
- **Arrays** (colour stops, segments, arcs, lamps, and each one's own stops)
  are sized with `el_effect_resize` and read with `el_effect_get_count`; the
  caps come from `el_collection_info`. Grow with `el_effect_resize(n + 1)` then
  set index `n`; remove `k` with `el_effect_erase` (arcs and segments keep
  their ids; other lists shift down). Arcs and segments carry a stable id
  (`EL_CFG_NEON_RECT_ARC_ID` / `_SEGMENT_ID`, read-only, assigned by the
  resize): keep it and map it back to a slot with `el_effect_find_by_id`;
  `el_animation_bind` takes the id as `index.item`. The separate preserved
  pool is gone (B6, `upgrade-notes.md` section 13).
- **Animations** come from `el_animation_create(EL_ANIM_*)` presets, the
  parametric `el_animation_create_*` factories, or
  `el_animation_create_field_bound()` plus `el_animation_bind` (a field id, an
  index, a component and a compose mode, the field table's own addressing) over
  modulator handles (`el_modulator_create_*`). Each carries its own play state,
  playhead, speed, duration, mode and end action, and completion /
  state-change callbacks with a `void *userData`. The effect's manager is
  reached through `el_effect_attach_animation` and its siblings; the clock
  through `el_effect_clock_play` / `_pause`.

`demo-capi/`'s include path deliberately excludes `lib/include/`, so it can only
compile against the flat ABI. That is the guard proving the ABI is sufficient
for a real UI-shaped host. Its field panels are not a fork: both demos draw them
from `demo-common/` (section 12).

## 10. GL resource handling

[`lib/gl-kit/include/gl/`](../../lib/gl-kit/include/gl) provides move-only RAII wrappers:
`ShaderProgram` (which resolves each uniform once, after link, into a typed
`Uniform<T>` handle that skips unchanged values; see CLAUDE.md, "Uniform handles"), `VertexArray`,
`Framebuffer`, `UniformBuffer`, `Texture` / `Texture2D`. `gl-header.h` is the
single include for `<glad/glad.h>`. Use these; do not call `glGen*` / `glDelete*`
directly in renderer code.

Two rules that are easy to get wrong:

- **A multi-pass renderer must return to the target it was handed**, not to
  `BindDefault()`: `RestoreTarget(ctx)` after the offscreen pass, which binds
  `ctx.targetFbo` and sets the viewport `(ctx.viewportOrigin, ctx.viewportSize)`.
  The effect queries the bound FBO once per frame; no renderer does. During a
  frame capture the "backbuffer" is a real FBO, and binding the default one sends
  the composite to the window while the capture comes back empty.
- **To grab pixels, use [`util/capture-util.h`](../../lib/gl-kit/include/util/capture-util.h)**
  (`OffscreenCapture` plus `CaptureUtil::Read*` / `WritePNG`), never
  `glReadPixels` on the window's default framebuffer: post-swap backbuffer
  contents are undefined and its size follows the platform's HiDPI backing
  scale. (`demo-capi/src/` is the exception - it cannot see `lib/include/`, so it
  has its own minimal helpers in `gl-mini.h`.)

## 11. Coordinate spaces, and the viewport origin

| Space | Origin | +X | +Y | Used by |
|---|---|---|---|---|
| **App** | viewport top-left | right | down | `RectGeometry::position`, `SpotLight::position`, mouse input |
| **Local** | rect centre | right | up | the SDF, `GetPointOnRectangle`, the loop samples, `vPos` |
| **GL window** | viewport bottom-left | right | up | the model translation, `gl_FragCoord` |
| **NDC** | viewport centre | right | up | `gl_Position` |

The app-to-GL flip is one line, `center.y = viewportH - position.y - halfH`, and
every renderer builds its MVP the same way, so rect-local vertices land where
the app placed the rect. (The spotlight keeps app coordinates in its VBO and
flips in its ortho instead.)

**The viewport need not start at (0, 0).** A host can draw the effect into a
sub-rectangle of a target: `EdgeLightingEffect::Render(fbo, origin, size)` (C:
`el_effect_render_to`) binds the FBO and sets the viewport, and the context carries
the origin to every renderer (`FrameContext::viewportOrigin`). The viewport
transform places and clips every draw, so only the shaders that read
`gl_FragCoord` - window coordinates - while drawing the CALLER'S target have to
undo the origin: the fill (`black-rect.frag`), the blit's cut (`neon-blit.frag`),
the output dither (`neonDither`, shared by the blit, the edge ring and the ring
field's composite), `droplets.frag`, and `lens-flare.frag` on its direct path. Each
subtracts the `uViewportOrigin` uniform, set from the context; a pass that draws its
own buffer reads `gl_FragCoord` against that buffer and takes none. The offscreen
caches stay keyed by size, never origin. The framebuffer and the viewport are both
restored from the context (section 10).

## 12. The demos

`demo/` opens two GLFW windows sharing one GL context: the render surface and a
floating debug panel (`DebugUI`). Each frame it snapshots the authored config
(`GetConfig`), lets `DebugUI::Build` mutate that copy and attach or drive
animations on the effect, writes it back with `SetConfig` (which reaches the
renderers through `OnConfigChanged` only when something changed), draws the
panel, then on the main context draws any backdrop, `Update(dt)` and
`Render(w, h)`. Sliders showing an animated field read `GetActiveConfig()`, so
the knob follows the live value, and pin to the base while being dragged. The
border colour picker (`border-color-picker.{h,cpp}`) samples an image's border
into colour stops placed on the rect's own perimeter parameterisation.

`demo-capi/` is the same UI against the C ABI alone: its include path omits
`lib/include/`, so an accidental `#include "core/..."` fails to build. Its
`gl-mini.h`, `background-quad.h` and `image-quad.h` are raw-GLAD ports of the
C++ demo's helpers, since the RAII wrappers live under `lib/gl-kit/include/gl/`.

**Both demos draw every `Config` field from the field table** (B4b).
`demo-common/src/` is compiled into each target and includes only ImGui and the
standard library, so it builds under `demo-capi`'s guard: `FieldPanel` walks a
`FieldBackend` in table order (a header per top-level path component, a node per
struct, each collection a list with Add / Remove last), takes labels from the
path, tooltips from `help` and widgets from type, range, `enumNames` and `hint`,
clamps every typed value to `[min, max]` before a set and writes only on an edit.
`demo/src/config-field-backend.cpp` backs it with the C++ table;
`demo-capi/src/capi-field-backend.cpp` with `el_field_info` and the generic
`el_effect_get_*` / `set_*` calls. A new `Config` field needs no demo change. What
stays hand-written is a compound tool: the rect-target selector, the shared layer
order and spotlight tools, the colour picker, animations, the background and the
hotkeys; the two `debug-ui.cpp` files are 595 and 468 lines where they were 1876
and 1780 (all of `demo/src`, `demo-capi/src` and `demo-common/src` is 7161
lines against 6735 before, the shared code included). The animation row, the
border colour picker and the background section are shared too
(`animation-row`, `color-picker-panel`, `background-panel` in `demo-common/src`,
each behind a small interface the demo implements: the animation handle, the
image decoder and GL upload, the stops' write-back). What is still forked is
only the code that talks to the effect (`main.cpp`, the adapters, the GL
helpers).

## 13. Where to change what

| Goal | Touch |
|---|---|
| Tune neon appearance | `neon-tuning.h` and `neon.frag` - one copy, every scale |
| Change the gather loop | `neon-gather.frag` (`gatherPerimeter`) - the loop and its encode; the decode in `neon.frag` changes with it |
| Change what the gather bakes | `neon-emission.frag` **and** `neon-gather.frag` - keep the pre-pass invariant (§6) |
| Add a config field | `config.h`, its row in `config-fields.cpp` (and a `FieldId`, the C ABI `el_field_e` mirror); the renderer that reads it. The demos draw it from the row |
| Add a shader | the file under `lib/shaders/` and one line in `lib/shaders/shader-list.cmake` |
| Add a renderer | `BaseRenderer` subclass, `Config` sub-struct and its table rows, `main.cpp` registration, `el_renderer_flags_e` bit, a name in `layer-order-panel.cpp` |
| Reorder a mirrored enum | the `static_assert` wall in `capi-internal.h` |
| Change how a field is drawn | `demo-common/src/field-panel.cpp` (both demos); a compound tool in `demo/src/debug-ui.cpp` **and** its `demo-capi/` counterpart |

Conventions (naming, bracing, the no-em-dash rule) are in
[`AGENTS.md`](../../AGENTS.md) and enforced by hand. There is no formatter config.
CPU unit tests build with `-DEDGE_LIGHTING_BUILD_TESTS=ON` and run with
`ctest --test-dir build --output-on-failure` (no GL context needed; see
[`tests/README.md`](../../tests/README.md)). GL behaviour is still covered only by
the optional [`tools/neon-scale-check`](../../tools/neon-scale-check/README.md), a
regression check for the neon's resolution scale (`-DEDGE_LIGHTING_BUILD_TOOLS=ON`).
