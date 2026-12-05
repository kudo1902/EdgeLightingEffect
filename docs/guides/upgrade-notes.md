# Upgrade notes: moving a host from `main`

What a host has to know when it moves from `main` (`1b5cf94`) to this line of
work - the edge ring and the single neon path, the opaque fill's own cutoffs,
the `double` clock and the shared buffer, and the fixes of the 2026-10-20
reviews.
Six of the changes are silent - the host still compiles and links, and the
picture moves - so read section 0 first (the default resolution scale is now
0.5), the next two before upgrading anything that uses an opaque fill or a
cutoff softness, and section 5 before upgrading anything that lights only part
of the ring. Three are not silent: a host's own renderer stops compiling until
it takes the clock's time as a `double` (section 6), and so do a host's own
`Animation` and `Modulator` subclasses, and anything that used the removed
contour tracer or `PathUtils` (section 7).

## 0. `NeonConfig::resolutionScale` defaults to 0.5, and 1.0 takes the same path

The neon has ONE path now (I57). The direct path - `resolutionScale` 1.0
drawing the glow straight onto the target with no buffer, blit or edge ring -
is gone, and the default dropped from 1.0 to 0.5.

- A host that never set the scale now renders at 0.5: the glow shaded into a
  half-resolution buffer and blitted back, a ring round the edge at full
  resolution. Within 2/255 of the 1.0 render on every scene in
  [`neon-resolution-scale-comparison.html`](../pages/neon-resolution-scale-comparison.html),
  and cheaper on frames whose config animates (an intensity pulse, an arc wipe,
  a travelling segment). To keep full resolution, set 1.0 explicitly.
- A host that sets 1.0 gets the same passes with a full-size buffer: within 1
  level of what the direct path drew (a rounding step on up to 17% of
  channels, from the extra 8-bit buffer), and holding the reduced buffer at
  full size over the glow's region (up to 8.3 MB for a full-screen rect at
  1920 x 1080).
- The C ABI follows: `el_effect_get_neon_resolution_scale` on a fresh effect
  reads 0.5.

The sentence below about byte-identity at scale 1.0 describes the branch
before this change.

At `resolutionScale` 1.0, as long as no opaque fill was bounded by the glow's
cutoffs, every cutoff softness is 0 and the ring is lit all the way round (one
arc over the whole of it, no segments), the output is byte-identical to `main`.
Seven scenes were compared pixel for pixel on Mesa llvmpipe: the default, both
one-sided glows (one with a 6 px side softness), a square rect, a hairline, an
inside cutoff at softness 0, and an outside opaque fill with no cutoffs.

## 1. The opaque fill has its own cutoffs, and they default to OFF

**Before:** an `OpaqueMode::INSIDE`, `OUTSIDE` or `BOTH` fill was bounded by the
GLOW's cutoffs, `NeonConfig::insideCutoff` / `outsideCutoff`, with one feather
of its own, `NeonConfig::opaqueSoftness`, centred on each boundary.

**Now:** the fill has its own pair, `NeonConfig::opaqueInsideCutoff` /
`opaqueOutsideCutoff`, each with its own softness, and the glow's cutoffs no
longer reach it. Both default to disabled, so a host that relied on the glow's
cutoffs to bound its fill sees it grow:

| mode | with both fill cutoffs disabled |
| ---- | ------------------------------- |
| `INSIDE` | fills the whole rect |
| `OUTSIDE` | runs to the viewport edge |
| `BOTH` | fills the whole viewport |

Measured at scale 1.0 with `BOTH` and glow cutoffs `{15, 4}` / `{25, 4}`: up to
80/255 off `main` over a black backdrop. Over real content the whole screen
turns `opaqueColor`.

To keep the old shape, copy the glow's bounds into the fill's, moving each
size in by half the old feather (see section 2 for why):

```cpp
auto fillCutoff = [&](const Cutoff &glow) {
    return Cutoff{glow.enable, std::max(glow.size - 0.5f * oldOpaqueSoftness, 0.0f), oldOpaqueSoftness};
};
cfg.neon.opaqueInsideCutoff = fillCutoff(cfg.neon.insideCutoff);
cfg.neon.opaqueOutsideCutoff = fillCutoff(cfg.neon.outsideCutoff);
```

```c
el_effect_set_opaque_cutoff(fx, EL_CUTOFF_SIDE_INSIDE, inEnable, fmaxf(inSize - 0.5f * soft, 0.0f), soft);
el_effect_set_opaque_cutoff(fx, EL_CUTOFF_SIDE_OUTSIDE, outEnable, fmaxf(outSize - 0.5f * soft, 0.0f), soft);
```

`NeonConfig::opaqueSoftness` is gone from the C++ config, so C++ hosts get a
compile error at the old field. C hosts keep
`el_effect_set_opaque_softness` / `el_effect_get_opaque_softness`, now
deprecated forwarders in `el-deprecated.h`. They set the feather on both fill
cutoffs and read back the wider of the two, but they do NOT restore the
bounds. The fill's bounds come only from `el_effect_set_opaque_cutoff`.

## 2. `Cutoff::softness` now runs outward from `size`

**Before:** the feather was centred on `size`: full strength at
`size - softness/2`, gone at `size + softness/2`.

**Now:** the feather starts at `size`: full strength there, gone at
`size + softness`. This holds for the glow's cutoffs and the fill's alike, and
at every resolution scale.

Softness 0 is unchanged (its 50% point is still `size`). Any other softness
moves the edge out by `softness/2`. Measured at scale 1.0, `outsideCutoff`
`{20, 8}` differs from `main` by up to 63/255. For the old look, subtract half
the softness from the size:

```cpp
c.size = std::max(c.size - 0.5f * c.softness, 0.0f);
```

## 3. Below scale 1.0 the neon looks different, costs differently, and holds more memory

- **Quality.** A thin ring around the edge is re-shaded at full resolution, so
  the line and every edge near it now look as they do at 1.0. On the comparison
  page's scenes the result is within 2/255 of 1.0 down to scale 0.125, and the
  cut and cutoffs no longer blur. See
  [`neon-resolution-scale-comparison.html`](../pages/neon-resolution-scale-comparison.html).
  Small rects are the exception: a 20 x 17 rect reads 18 / 53 / 93 levels off
  at 0.5 / 0.25 / 0.125, no better than before the ring. Keep small rects at
  1.0.
- **Cost.** The gather - the sample loop, most of the cost - now runs once,
  in its own pass, at a resolution set by how smooth its result is (typically
  about an eighth of the viewport's), and the glow is shaded from it. On Mesa
  llvmpipe the default scene renders about 13.5x faster at 0.5 than at 1.0 and
  about 19x faster at 0.25; `main`'s reduced path, timed on the same machine,
  managed 3.6x and 11.5x.
  The ring, the composite and the extra pass are a fixed cost, so a layer
  already cheap at 1.0 (a tight cutoff band) can run slower below it, and a
  rect small enough to gather at the scale itself (under about 450 px of
  perimeter at 0.5) gains nothing from the split. See
  [`neon-resolution-scale-plan.md`](../design/neon-resolution-scale-plan.md) section 13
  and `neon-resolution-scale-perf-comparison.md`.
- **Memory.** One RGBA8 buffer at the reduced scale, as on `main`, but covering
  only the part of the frame the glow reaches (never more than the viewport at
  that scale), plus a small RGBA16F gather buffer over the same area at the
  gather's scale (two attachments with segments). At 1920 x 1080 and 0.5: 2.15
  MB for a full-screen rect (`main`: 2.1 MB), 1.8 MB for a 900 x 540 one. At
  0.25: 0.6 MB and 0.54 MB. A driver that cannot render to RGBA16F (GLES 3.0
  without `EXT_color_buffer_half_float`) gets RGBA8 instead, logged once, and
  reads up to 3/255 off 1.0 rather than 2.

## 4. Neon shaders are compiled on first draw

`Initialize` now compiles only the emission pre-pass and the opaque fill. The
neon's own programs are built on the first frame: the gather, the shading
twice - once for the reduced buffer and once for the edge ring, so no program
draws two targets in a frame - and the blit; the glow coverage table's bake on
the first frame that needs it (section 5), and the fields' programs on the
first frame of a config they can serve.

- A host creates its effect faster. On Mesa llvmpipe, init plus the first
  frame at 0.25 dropped from ~50 ms to ~40 ms.
- A neon shader that fails to compile no longer fails `Initialize`, so the
  renderer is no longer dropped from the effect. The error is logged once, on
  the first frame. The frame then draws the opaque fill and no glow, and the
  compile is not retried.

## 5. The glow on a partly lit ring looks different

When arcs light only part of the ring, or segments shine on it, each piece of
the outline's halo and bloom is now scaled by that piece's own coverage, read
from a table baked once per config change, instead of by one coverage
averaged around the pixel (V19 and V20 in
[`review-findings.md`](../records/review-findings.md)). What a host will see:

- **No faint outline along an unlit stretch.** The averaged coverage let a dark
  stretch keep some of the lit part's light, a thin line at a narrow
  `glowRadius` and a bright one at a high `intensity`. It is gone.
- **Darker past each arc end**, by up to 60-80 levels right beside it on a
  narrow halo: the halo now ends with the arc, as its own falloff says.
- **Brighter where a lit edge's bloom reaches a dark region**, by up to 17-27
  levels on a small rect with a strong bloom: that light is no longer dimmed
  by the dark piece's coverage.
- **A fully lit ring is unchanged**, bit for bit.

It costs one more offscreen pass and a 1.0 MB RGBA16F table (0.5 MB in RGBA8
on a driver that cannot render to half float) - since I59 sized to the rect and
the halo width, 0.25-0.69 MB for a default glow, 1.0 MB only for a thin glow on
a large rect. V20's version of it - one
table per perimeter, 2 MB - cost ~1.1x on a partly lit ring and ~1.04x on a
fully lit one at 1.0 (~1.2x and ~1.08x at 0.5) on an M2 Pro; V21's, one table
per piece, measures 1.00-1.01x of that at 1.0 and 4-7% faster below it, on an
AMD Radeon Pro 5300M. The pass runs only when the config changes, and not at
all on a ring lit uniformly (one full arc, no segments), which never reads it;
its program is compiled on the first frame that needs it rather than in
`Initialize`, which on the AMD drops from ~8.7 ms to ~4.5 ms. Under an
animation of the arcs or segments it runs every frame: on the AMD, 0.14 ms a
frame in all with one arc animating and 0.27 ms with three arcs and two
segments (0.17 and 0.55 ms before V21), everything a config change costs
included - still worth measuring on a slower GPU before shipping an animated
segment. See V20 and V21 for the measurements.

## 6. The clock is a `double`, and a host's own renderer must take `double time`

`Clock::GetTime` / `SetTime` and the `time` parameter of `BaseRenderer::Update`,
`RenderOffscreen` and `Render` are `double` now (they were `float`). A float
clock stepped by 1/60 s ran slow after half a day of uptime (10 s of frames
moved it 9.375 s) and stopped altogether past 2^19 s (~6.07 days), freezing
the hue rotation, the droplets and the flare's rays.

- **A host renderer (`RendererLayer::CUSTOM`) no longer compiles** until its
  overrides take `double time` - with `override` the compiler says so; without
  it the class is abstract. That is the only source break, and it is C++ only:
  the C ABI has no clock-time function, and no exported signature changed.
- Host code that reads `GetClock().GetTime()` into a `float` still compiles and
  loses the precision again. Keep it in a `double`, and do not hand a shader an
  absolute time: reduce it on the CPU to the phase the shader needs, as every
  library layer now does. For a rate a config or an animation can change, that
  is a `PhaseAccumulator` (`Advance(time, rate, period)` or
  `AdvanceCyclePhase(time, cyclesPerSecond)`, in `animation/clock.h`), which
  integrates the rate - see section 7; `GetCyclePhase` / `WrapPeriod` are the
  constant-rate forms.
- Pixels: none at time 0 (every `neon-scale-check` page image is byte-identical).
  While time runs, the phases are rounded on the CPU instead of the GPU: up to
  2 levels on 0.015% of pixels over the first two seconds of a scene with the
  hue, the droplets and the flare's rays all moving (Apple M2 Pro). The droplets
  hash their rows modulo `DROPLET_HASH_ROWS` so their wrapped time has no seam;
  that is an identity until late in the first ~2.8 h period at speed 1, after
  which the drops are a different (equally random) draw from before.

## 7. The 2026-10-20 review fixes

Three full-tree reviews on 2026-10-20 (`docs/records/review-findings.md`, the
thirty-fourth to thirty-sixth passes) changed the following. The C++ items
marked **source break** stop a host compiling until it follows them.

- **Source break - `Animation` and `Modulator` take `double` time.**
  `Animation::ApplyAt(Config &, double)`, `GetElapsed` / `SetElapsed` and
  `Modulator::Evaluate(double)` were `float`: an animation with a duration of 0
  (`FieldBoundAnimation`'s default) is never wrapped, so its float elapsed time
  ran slow after a day and froze past ~6 days, the clock's bug one layer up
  (I78). A host subclass changes its override's parameter type; with
  `override` the compiler names it. The C ABI keeps `float` and converts.
- **Source break - the contour tracer and `PathUtils` are gone.**
  `util/contour-tracer.h` (`TraceOutermostContour`) and `util/path-utils.h`
  were left over from the removed stroke system and used by nothing in the
  tree.
- **Rate-driven phases are integrated, not `time * rate` (V30).** The neon's and
  the debug strip's hue, the flare's ray spin and the droplets' fall are now
  each a `PhaseAccumulator`. Under a moving rate - a hue-rate animation, a rate
  slider - `time * rate` raced by an amount that grew with the uptime (the
  `HueRotationEaseReverse` preset moved the hue 0.44 turn a frame a minute in);
  now the phase moves at the rate it is given. Pixels: none while a rate holds
  (byte-identical page images). What changes: a rate set to 0 holds the phase
  where it stopped instead of returning it to 0, and a renderer registered
  mid-session starts from `rate * time` while the others have integrated the
  rate's history.
- **HSV and HSL blends toward white, grey or black keep the other stop's hue
  (V33).** They used to take the achromatic stop's hue as 0 (red) and sweep
  toward it - blue -> white peaked at pink. A gradient with such a stop in a
  hue space looks different; RGB gradients, the default, do not move.
- **A colour change made mid-fade is chased, not restarted (V34).** With
  `colorTransitionDuration` above 0, a stop edited every frame now trails it
  closely (the ring ends a one-second drag 9% short instead of 77%); a change
  made from rest still fades with the smoothstep it always had.
- **C ABI: refusals that used to be crashes or silent corruption.**
  - Calls that need an initialised effect return `EL_ERROR_INVALID_HANDLE`
    before `el_effect_init*` instead of dereferencing a null pointer (I79).
  - Every entry point taking a float refuses NaN and infinity with
    `EL_ERROR_INVALID_PARAMETER` (`nullptr` from a factory), and the preset
    animation factories refuse a duration of 0 or less;
    `el_animation_set_duration`, `el_modulator_sequence_append` and
    `el_modulator_create_ease` refuse a negative one (I80).
  - `el_animation_destroy` clears the handle's two C callbacks first, so an
    animation destroyed while attached no longer calls into freed `userData`
    (I89).
- **Smaller behaviour changes.**
  - Animation callbacks (`OnComplete`, `OnStateChanged`) may attach and
    detach animations on the effect or a group while it is updating; this was
    a use-after-free (I77).
  - The droplets' band geometry is rebuilt when `glowSide` changes; it kept the
    old side's strips until something else moved the rect (V31).
  - `CaptureUtil::ReadFramebuffer` / `ReadTexture2D` work under a multisampled
    window, and read into client memory even with a host's pixel-pack buffer
    bound (I85).
  - `SegmentUtils::AcquireSegment` never hands out an id that wraps to 0.
  - The neon's shared buffer ends where pass 1b ends on hue and intensity
    frames too (I76): a reader that does not apply the cut and the cutoffs
    itself no longer sees a line of glow appear past them while the hue
    rotates. No frame pixel moves.
  - The lens flare is dithered (V32, fixed 2026-10-21): every pixel it lights
    moves by up to a level, so a flare frame is no longer comparable bit for
    bit with one from before; two dithered builds still are. Below
    `resolutionScale` 1.0 its buffer is half float, twice the memory (4.1 MB
    at 1080p and 0.5), with an RGBA8 fallback that is logged once.
  - The flare's thin sparkle needles, between its rays, are no longer cut down
    the middle (V36, fixed 2026-10-21): each takes the mean length of the two
    rays beside it. At most about a level, on under 1% of the frame; the main
    rays do not move.
- **Known, still open** (see `review-findings.md`): calling `el_effect_init*`
  a second time drops the attached animations and resets the clock (I91); an
  animation attached to two effects runs at their combined speed (I92); and a
  modulator sequence must not contain itself (I90).

## 8. Nothing else a host can see moved

The pass schedule now runs every offscreen pass before it touches the caller's
framebuffer. This changes no pixel, but saves a store and reload of the target
on tile-based GPUs when an opaque fill is on. The blit and the edge ring now
cover only where the glow can be lit. This changes at most 1/255 on a few dozen
pixels from rounding, and saves up to 97% of the composite's fragments on a
cutoff band. See [`neon-resolution-scale-plan.md`](../design/neon-resolution-scale-plan.md)
section 12.

## 9. `NeonConfig` is a group of per-rect configs (several-rects step 2b)

NOT drop-in for a C++ host that writes the config structs: it stops
compiling until it follows the new shape. A host that only uses the C ABI is
unaffected - no signature, no export and no behaviour changed.

| Before | Now |
| ------ | --- |
| `config.neon.<field>` (every per-rect field: `intensity`, `arcs`, `colorStops`, cutoffs, fill, ...) | `config.neon.rects[0].<field>` |
| `config.geometry` | `config.neon.rects[0].geometry` |
| `NeonConfig` (the per-rect struct) | `NeonRectConfig`; `NeonConfig` is now the group |
| `config.neon.enable` | `config.neon.enable` (the LAYER switch, same meaning) plus `config.neon.rects[i].enable` (this rect's own, default true) |
| `config.neon.resolutionScale` | unchanged path, now the layer's by type |
| `NeonConfig::MAX_ARCS_CAP` and the other statics | `NeonRectConfig::MAX_ARCS_CAP`, ... |

- A default-constructed `Config` has exactly one rect with today's defaults
  and renders byte-identically to before.
- `Config::geometry`, `Config::extraNeons` and `NeonRect` (the first several-
  rects build, never released) are removed. Helpers: `Config::GetPrimaryRect()`
  (the first rect or `nullptr`), `GetPrimaryRectOrDefault()`,
  `GetPrimaryGeometry()`, `GetDrawnNeonRectCount()`, `IsAnyNeonEnabled()`.
- An EMPTY `rects` is legal and means "no neon drawn" (D10). Code that
  indexes `rects[0]` on a config it did not build must check `rects.empty()`.
  The library is safe on it: the other layers read a default geometry,
  animations write nothing, a C rect setter returns `EL_ERROR_INVALID_HANDLE`
  (documented in `el-effect.h`) and a C getter returns a default rect's value.
- `Animation` and `FieldBoundAnimation` subclasses that touch the neon of a
  `Config` should go through `cfg.GetNeonRect(GetNeonTarget())` (section 10) the way the built-in ones
  do, and do nothing when it is null.
- C ABI: `el_effect_set/get_neon_renderer_enabled` address the layer switch;
  every other neon or geometry setter, getter and `el_effect_read_*` addresses
  the targeted rect (section 10; default 0, so it is `rects[0]` for a host that
  never sets a target). The deprecated shims keep working (`el_effect_set_optimized_renderer_enabled`
  edits the layer's `enable` and `resolutionScale`).
- `neon-scale-check` and the other tools were moved to the new shape in the
  same change; they no longer build against a checkout older than it.

## 10. Neon count, target and the animation target (several-rects step 5)

Additive and drop-in: nothing an existing host calls changed arity or meaning,
and a host that never touches the count or a target behaves exactly as in
section 9 (one rect, target 0). A C++ host that subclasses `Animation` is
unaffected too; `GetNeonTarget()` is a new non-virtual getter and
`SetNeonTarget()` a new virtual one with a default of 0.

- **C ABI, one addressing parameter instead of a parallel `_at` family.** New:
  `el_effect_set/get_neon_count`, `el_effect_set/get_neon_target`,
  `el_effect_set/get_neon_rect_enabled`, `el_animation_set/get_neon_target`, and
  `EL_MAX_NEON_RECTS` (4, the C++ `MAX_NEON_RECTS`; parity is a `static_assert`).
  Every EXISTING neon and geometry setter, getter and read now addresses the
  rect the effect's target names, default 0. The cost of that choice is a piece
  of state on the effect handle: a host that shares one handle between code that
  sets the target and code that does not must set the target back (a `get`
  first). The layer-wide calls (`el_effect_*_neon_renderer_enabled`,
  `..._neon_resolution_scale`) ignore the target.
- **Count.** 0 to `EL_MAX_NEON_RECTS`; anything else is
  `EL_ERROR_INVALID_PARAMETER` and changes nothing. Growing appends
  default-constructed rects (enabled, the one-rect neon's defaults - not a copy
  of rect 0); shrinking drops the highest indices, and what they held is gone.
  0 is legal and draws no neon (D10).
- **Target.** Any index in `[0, EL_MAX_NEON_RECTS)`, including one past the
  current count, so a host may pick the target before it grows the group. It is
  host-side state: the effect never sees it, `el_effect_capture` leaves it alone
  (it re-syncs the staging config, count included, and the target is not
  part of it) and shrinking the count leaves it where it is - at or past the new
  count it addresses no rect, so a setter returns `EL_ERROR_INVALID_HANDLE` (and
  changes nothing) and a getter reads a default rect, until the count grows
  again. That is D10's rule for an empty group applied to a missing rect.
- **A rect's own switch** (D9) has a setter now; the layer's is still
  `el_effect_set_neon_renderer_enabled`. The glow is drawn while the layer's is
  on and some rect's is.
- **Animations.** `Animation::SetNeonTarget(i)` / `GetNeonTarget()`, default 0:
  the preset animations and `FieldBoundAnimation` write
  `cfg.neon.rects[i]` and nothing else, through `Config::GetNeonRect(i)`; a
  target past the count writes nothing (and starts working when the group
  grows). Change it while STOPPED: a RESTORE baseline is captured from the rect
  targeted at that time. `AnimationGroup::SetNeonTarget` forwards to the
  children it holds, because a C host cannot reach the children of a preset
  group (Shimmer, Aurora); children added later or set afterwards keep their
  own, so a group can drive one rect per child. The flare, spotlight and droplets
  animations ignore it. C: `el_animation_set/get_neon_target`.
- The layer-wide scale is unchanged: `NeonConfig::resolutionScale` applies to
  every rect (section 9).
