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

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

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

(B3b, 2026-12-06, removed these C functions, `el_effect_set_opaque_cutoff` and
the deprecated forwarders among them; the same fields are reached through the
generic surface - see section 11.)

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

- **A host renderer (then `RendererLayer::CUSTOM`; since C2, section 15, an id from the registry) no longer compiled** until its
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

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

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

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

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
  `GetPrimaryGeometry()` (removed again by E1, section 21: use
  `GetShape` / `ResolveShape` / `GetShapeOf`), `GetDrawnNeonRectCount()`,
  `IsAnyNeonEnabled()`.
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
  `rects[0]`. The deprecated shims kept working then (removed in section 11) (`el_effect_set_optimized_renderer_enabled`
  edits the layer's `enable` and `resolutionScale`).
- `neon-scale-check` and the other tools were moved to the new shape in the
  same change; they no longer build against a checkout older than it.

## 10. The animation target (several-rects step 5)

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

Additive and drop-in: nothing an existing host calls changed arity or meaning.
A C++ host that subclasses `Animation` is unaffected too; `GetNeonTarget()` is a
new non-virtual getter and `SetNeonTarget()` a new virtual one with a default
of 0.

- **C ABI: unchanged.** It still addresses `rects[0]` only (section 9). Step 5
  first added a rect count, a target index on the effect handle, a per-rect
  enable and `el_animation_set/get_neon_target`; they were taken out again on
  2026-12-05 to finish the C++ feature first, so a C host sees exactly the
  surface of section 9. A C++ host sizes the group and picks rects through
  `NeonConfig::rects` itself.
- **Animations.** `Animation::SetNeonTarget(i)` / `GetNeonTarget()`, default 0:
  the preset animations and `FieldBoundAnimation` write
  `cfg.neon.rects[i]` and nothing else, through `Config::GetNeonRect(i)`; a
  target past the count writes nothing (and starts working when the group
  grows). Change it while STOPPED: a RESTORE baseline is captured from the rect
  targeted at that time. `AnimationGroup::SetNeonTarget` forwards to the
  children it holds, so a host can target a preset group (Shimmer, Aurora)
  without reaching into it; children added later or set afterwards keep their
  own, so a group can drive one rect per child. The flare, spotlight and droplets
  animations ignore it.
- The layer-wide scale is unchanged: `NeonConfig::resolutionScale` applies to
  every rect (section 9).

## 11. The C ABI is the generic field surface (B3b)

The C ABI was removed on 2026-12-20 (section 23), so a host has nothing to do here.
This section mapped its 187 per-field functions to the generic `el_field_*` calls
that replaced them. A host staying on `e366b58`, the last commit with the C ABI, can
read it with `git show 4704f3a4:docs/guides/upgrade-notes.md`.

## 12. Animations bind by field id and compose per channel (B5b, B5c)

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

> **Superseded in part by section 13 (B6):** arcs and segments are bound and
> required by id, the preserved fields are gone and the recipes take ids.

Before B5 every kind of animatable value had its own enum and its own method, a
hand-kept mirror of the field table (`AnimatableField`, `SegmentField`,
`ArcField`, `SpotlightField`, `ColorStopField`, and `AddField`,
`AddSegmentField`, `AddArcField`, `AddStopField`, `AddArcStopField`,
`AddSpotlightField`, `AddPreservedSegmentField`, `AddPreservedSegmentStopField`).
The table already says what a leaf is and where it sits, so there is one binding
now, and the C ABI has one call to match. There is no backward compatibility
shim. The presets changed in B5c: section 12.3.

### 12.1 C++

`FieldBoundAnimation::Bind(FieldId field, FieldIndex index, int component,
ModulatorPtr, ComposeMode mode = OVERRIDE)` returns whether the binding was
accepted (a refusal is logged at ERROR and binds nothing). Shorthands:
`Bind(field, modulator, mode)` and `Bind(field, index, modulator, mode)`. The
one-binding constructor takes a `FieldId`. `GetBindings()` replaces the eight
`Get*Bindings()` views; `GetBindingCount()` and `ClearBindings()` stay.

| Before | After |
| --- | --- |
| `AddField(AnimatableField::NEON_X, m)` | `Bind(FieldId::NEON_RECT_X, m)` for `INTENSITY`, `LINE_WIDTH`, `GLOW_RADIUS`, `BLOOM_STRENGTH`, `FILAMENT_FALLOFF`, `GLOW_SIDE_SOFTNESS`, `HUE_ROTATION_RATE` |
| `AddField(AnimatableField::LENS_FLARE_X, m)` | `Bind(FieldId::LENS_FLARE_X, m)` (same names) |
| `AddSegmentField(i, SegmentField::P, m)` | `Bind(FieldId::NEON_RECT_SEGMENT_P, FieldIndex{0, i, 0}, m)` for `POSITION`, `LENGTH`, `BOOST` |
| `AddArcField(i, ArcField::P, m)` | `Bind(FieldId::NEON_RECT_ARC_P, FieldIndex{0, i, 0}, m)` for `START`, `LENGTH`, `INTENSITY` |
| `AddStopField(s, k, ColorStopField::POSITION, m)` | `Bind(FieldId::NEON_RECT_SEGMENT_STOP_POSITION, FieldIndex{0, s, k}, m)` |
| `AddStopField(s, k, ColorStopField::R / G / B / A, m)` | `Bind(FieldId::NEON_RECT_SEGMENT_STOP_COLOR, FieldIndex{0, s, k}, 0 / 1 / 2 / 3, m)` |
| `AddArcStopField(a, k, ...)` | the same with `NEON_RECT_ARC_STOP_POSITION` / `_COLOR` |
| `AddPreservedSegmentField(id, ...)` / `AddPreservedSegmentStopField(id, k, ...)` | `NEON_RECT_PRESERVED_POSITION / _LENGTH / _BOOST` and `_STOP_POSITION / _STOP_COLOR`, `FieldIndex{0, id, k}`: `item` is still the stable ID |
| `AddSpotlightField(i, SpotlightField::POSITION_X / _Y, m)` | `Bind(FieldId::SPOTLIGHT_LAMP_POSITION, FieldIndex{0, i, 0}, 0 / 1, m)` |
| `SpotlightField::TINT_R / _G / _B` | `SPOTLIGHT_LAMP_TINT`, component 0 / 1 / 2 |
| `SpotlightField::ANGLE`, `BEAM_ANGLE`, `THROW_LENGTH`, `APERTURE_WIDTH`, `SOFTNESS`, `INTENSITY`, `BLOOM`, `BLOOM_RADIUS`, `COLOR_TEMP`, `SPREAD_FALLOFF` | `SPOTLIGHT_LAMP_` + the same name |

What is new, and what a host can observe:

- Any FLOAT leaf is bindable, so things that could not be animated before can
  be: the base colour stops, `neon.resolutionScale`, the lens flare's other
  scalars. A bool, int, uint, enum or read-only leaf, a component the leaf does
  not have and a null modulator are refused at `Bind` (before, a null modulator
  was stored and skipped).
- The rect is still the animation's `GetNeonTarget()`, never `index.rect`.
- **Missing elements** log once per binding as before, but a rect that is not
  there is silent only for a neon scalar (as before); a missing arc, segment,
  stop or lamp logs.
- **`RESTORE`** now saves and restores one float per OVERRIDE binding, at the
  binding's own channel. It used to copy back the whole `segmentBoosts` /
  `arcs` / `preservedSegmentBoosts` / `lamps` vector, which also undid an edit
  made to an unbound field of that vector, or a resize, since `CaptureBaseline`.
  A host that relied on that sees the edit survive now. A RESTORE of an ADD or
  MULTIPLY binding restores nothing: it stops contributing. (Since I93 this
  per-binding restore is the STANDALONE path only - `Animation::Apply(cfg)` /
  `el_animation_apply` onto a persistent config, once per stop; under an
  `AnimationManager` a stopped RESTORE writes nothing. See the I93 note below.)
- **`ComposeMode`** (`OVERRIDE`, `ADD`, `MULTIPLY`) is the new part. Under an
  `AnimationManager` an OVERRIDE binding and a direct write (the preset
  subclasses) apply in attach order, the last writer wins, exactly as before.
  ADD and MULTIPLY are collected and applied after the last animation as
  `value = (v + sum of ADD) * product of MULTIPLY`, `v` being the channel after
  every direct and OVERRIDE write. Why: "last wins" is an order, so attach order
  is the right rule for it; a sum and a product are not, so they do not depend
  on it, and two ADD wobbles on one lamp's angle add up instead of one erasing
  the other. The terms are summed in ascending order of value, so not even
  float rounding depends on the attach order. Applied outside a manager
  (`Animation::Apply(Config&)`, `el_animation_apply`) ADD and MULTIPLY apply at
  once, in binding order, to the value found.

### 12.2 C

`el_animation_from_modulator`, `el_animation_add_field`,
`el_animation_add_segment_field`, `el_animation_add_preserved_segment_field`,
`el_animation_add_preserved_segment_stop_field`, `el_animation_add_arc_field`,
`el_animation_add_spotlight_field`, `el_animation_add_arc_stop_field` and
`el_animation_add_segment_stop_field` are gone, with the enums
`el_config_field_e` (`EL_FIELD_NEON_*`, `EL_FIELD_LENS_FLARE_*`),
`el_segment_field_e`, `el_arc_field_e`, `el_spotlight_field_e` and
`el_color_stop_field_e`. One call replaces them, over the generic surface:

```c
el_animation_handle_t anim = el_animation_create_field_bound();
el_field_index_t arc1 = {0, 1, 0};                 /* rect, item, stop */
el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_LENGTH, &arc1, 0, mod, EL_COMPOSE_OVERRIDE);
el_animation_bind(anim, EL_CFG_NEON_RECT_INTENSITY, NULL, 0, wobble, EL_COMPOSE_ADD);
```

`field` is an `el_field_e` (the numbers `el_effect_set_f32` takes), `index` is
NULL for a field in no collection, `component` is 0 for a float and the vector
component otherwise, and `el_compose_mode_e` (`EL_COMPOSE_OVERRIDE`, `_ADD`,
`_MULTIPLY`) mirrors `ComposeMode`. Refusals come from the descriptor, like the
typed field calls: `EL_ERROR_INVALID_PARAMETER` for an unknown field, a NULL
index on a collection field, a negative index or a bad mode;
`EL_ERROR_NOT_SUPPORTED` for rect other than 0 or a read-only field;
`EL_ERROR_TYPE_MISMATCH` for a bool, int, uint or enum field;
`EL_ERROR_OUT_OF_RANGE` for a component the field does not have. A refused call
binds nothing. The one-binding shortcut is two calls now
(`el_animation_create_field_bound`, `el_animation_bind`). The exported `el_*`
symbols were then 89 (97 - 9 + 1; 88 since B6). The old enumerators map as in 12.1; the preserved
fields take the entry's id as `index->item`.

### 12.3 The presets are recipes (B5c)

`animation/neon-animations.h` is gone. Each of its 17 classes is a function in
`animation/animation-recipes.h` with the same parameters and defaults, and each
renders the same frames bit for bit. They return a
`std::shared_ptr<FieldBoundAnimation>` (convertible to `AnimationPtr`), so
`std::make_shared<IntensityPulse>(a, b, c)` becomes `MakeIntensityPulse(a, b, c)`
and nothing else about attaching, playing or targeting changes.

| Class | Recipe |
| --- | --- |
| `IntensityPulse`, `IntensityStrobe`, `IntensityFadeIn`, `IntensityFadeOut` | `MakeIntensityPulse`, `MakeIntensityStrobe`, `MakeIntensityFadeIn`, `MakeIntensityFadeOut` |
| `GlowRadiusBreath`, `BloomPulse` | `MakeGlowRadiusBreath`, `MakeBloomPulse` |
| `HueRotationReverse`, `HueRotationEaseReverse` | `MakeHueRotationReverse`, `MakeHueRotationEaseReverse` |
| `SegmentTravel`, `SegmentBounce` | `MakeSegmentTravel`, `MakeSegmentBounce` (`index` is a `size_t`, as before) |
| `OutlineTracer`, `OutlineCollapse`, `ArcWipe` | `MakeOutlineTracer`, `MakeOutlineCollapse`, `MakeArcWipe` |
| `IntensityCurve`, `GlowRadiusCurve`, `BloomStrengthCurve`, `HueRotationRateCurve` | `Make*Curve(mod)` (loops) and `Make*Curve(mod, duration)` (one-shot) |

What a host that subclassed or `dynamic_cast` them sees: there are no classes to
subclass or cast to; the recipe's result is a `FieldBoundAnimation`, so extra
channels can be bound to it (`MakeIntensityPulse()->Bind(...)`, and
`el_animation_bind` on a preset handle now succeeds where it was refused as "not
field-bound"). A subclass of `Animation` of the host's own must take the new
`ApplyAt(Config &, double, ChannelComposer *)` signature (pass nothing on: the
composer matters only to a `FieldBoundAnimation`) and call a child's
`Apply(cfg, nullptr)` when it blends through a Config of its own;
`Apply(cfg)` is the nullptr form. `SetDuration` still retimes a preset. The
three structural behaviours that were hard-coded in the classes - growing
`segmentBoosts` to `index + 1` with the animation's own length and boost,
needing one arc, restoring the whole vector under RESTORE - are the general
`FieldBoundAnimation::RequireElements` now. Two edge differences: RESTORE of a
preset nobody called `CaptureBaseline` on writes nothing (it used to write 0.0
or an empty vector), and a rect past the group is silent for the arc and
segment writes too.

Three more edges: (a) `MakeSegmentTravel` / `MakeSegmentBounce` with an `index`
>= `MAX_SEGMENT_BOOSTS` now write nothing (the old class grew the vector without
limit); (b) `Animation::Apply(Config &)` is no longer virtual, so a host subclass
overriding the old one-argument signature without `override` silently stops
being called - override `ApplyAt(cfg, elapsed, composer)` instead; (c) a stopped
RESTORE animation wrote its capture-time snapshot every frame until detached
(finding I93 in `docs/records/review-findings.md`, FIXED 2026-12-08: inside an
effect - an overlay rebuilt from the base every frame - a stopped RESTORE now
writes nothing, so the base and host edits show through, and `CaptureBaseline`
is needed only for `el_animation_apply` / `Animation::Apply` on a persistent
config, where the stop restores once and a later edit survives).
 The C ABI is unchanged (89 exports at B5c, 88 since B6; `el_animation_create`
and every `el_animation_create_*` keep their signatures).

## 13. One pool of lights, addressed by id (B6)

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

NOT drop-in (C++ and C). Why: the "preserved" segment pool of sections 11 and 12
existed only because index-addressed writers clobbered each other (a resize to 0
or an index-based animation of the transient list overwrote an entry another
caller cared about; F6 of `docs/design/architecture-redesign-plan.md`). With a
stable id on every `Arc` and `SegmentBoost` one pool is enough, so the second
one, its exports and its fields are gone.

| Before | Now |
| --- | --- |
| `el_effect_acquire_preserved_segment(fx, &id)` | `el_effect_resize(EL_COLLECTION_SEGMENTS, ..., n + 1)`; the new light's id is `EL_CFG_NEON_RECT_SEGMENT_ID` at slot n |
| `el_effect_release_preserved_segment(fx, id)` | `el_effect_find_by_id(fx, EL_COLLECTION_SEGMENTS, parent, id, &slot)`, then `el_effect_erase(fx, EL_COLLECTION_SEGMENTS, parent, slot)` (the others keep their ids) |
| `el_effect_find_preserved_segment(fx, id, &item)` | `el_effect_find_by_id(...)` (a miss is `EL_ERROR_OUT_OF_RANGE`) |
| `EL_CFG_NEON_RECT_PRESERVED_*`, `EL_COLLECTION_PRESERVED_SEGMENTS / _STOPS` | `EL_CFG_NEON_RECT_SEGMENT_*` and `EL_COLLECTION_SEGMENTS / _SEGMENT_STOPS`; `EL_CFG_NEON_RECT_ARC_ID` and `_SEGMENT_ID` are the read-only ids |
| `NeonRectConfig::preservedSegmentBoosts`, `PreservedSegment`, `SegmentUtils::*`, `MAX_SEGMENT_BOOSTS_CAP` | `segmentBoosts` (each `SegmentBoost::id`), `LightIds::*` in `util/light-ids.h` |

- **Collection numbers shift.** `FieldCollection` / `el_collection_e` are
  renumbered contiguously: NONE 0, NEON_RECTS 1, ARCS 2, SEGMENTS 3, RECT_STOPS 4,
  ARC_STOPS 5, SEGMENT_STOPS 6, LAMPS 7. Rebuild against the header; a host that
  stored the numbers must remap them. The field table lost 7 leaves (110 -> 103);
  `el_effect_erase` and `el_effect_find_by_id` are new, and the exports are 88.
- **Ids.** 0 means anonymous and is never matched. A new id is one past the
  highest live id, never above `INT32_MAX` (past that, the lowest free). So an id
  freed at the top is REUSED: a binding or a held id outlives its light and
  retargets the next light added - drop it when the light is erased. Uniqueness is
  not enforced: a copied light carries its id (`LightIds::HasUniqueIds`). A
  generic grow assigns ids; a hand-built list uses `LightIds::AssignMissingIds`.
- **Animations address lights by id.** `Bind`'s `FieldIndex::item` for ARCS,
  SEGMENTS and the stop lists under them is the light's id, not its slot (a lamp's
  is still its slot); the same in `el_animation_bind`. `RequireElements` refuses
  ARCS and SEGMENTS: use `RequireLight(collection, id, seed)`, which appends one
  light under that id (and restores the whole list under RESTORE).
- **Recipes take ids.** `MakeSegmentTravel / Bounce(duration, length, boost, id)`:
  the old `index` is now `id = index + 1`, and the recipe adds only that light (the
  old one grew slots 0..index, so a recipe on index 2 lit three). The arc recipes
  gain a trailing `arcId = 1` (`MakeOutlineTracer`, `MakeOutlineCollapse`,
  `MakeArcWipe`); a rect without an arc of that id gets a NEW one - address the
  host's own arc by its id. Id 0 is refused (logged) and drives nothing.
- **The shader cap is on `segmentBoosts` alone**, in list order (the preserved
  pool used to come first); only the first `MAX_SEGMENT_BOOSTS` reach the shader.
- **An id is part of equality.** An id-only change re-runs the LUT bakes (CPU
  only, nothing drawn differently).

## 14. Renderers take a `FrameContext`, and the effect can draw into a sub-rectangle (C1)

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

For a host that wrote its own `BaseRenderer`, or that draws the effect into part of
a larger target.

- **A custom `BaseRenderer` changes signature.** `Update`, `RenderOffscreen` and
  `Render` take `const FrameContext &ctx` (`renderer/frame-context.h`: `targetFbo`,
  `viewportOrigin`, `viewportSize`, `deltaTime` as a float, `clockTime` as a
  double) instead of `(dt, time, const Config &)` / `(w, h, time, const Config &)`.
  Settings reach a renderer ONLY through `OnConfigChanged`: keep a copy of what you
  read, never expect a config per frame. In `Update` the target fields are zero (no
  target exists yet). A pass that retargets restores with `RestoreTarget(ctx)`
  (`gl/framebuffer.h`), which binds `ctx.targetFbo` and sets the viewport
  `(origin, size)`; `RenderTargetState` is gone, and so is asking GL which FBO is
  bound (the effect asks once per frame).
- **`Render(w, h)` now sets the viewport.** It binds nothing new (the FBO that is
  bound), sets the viewport `(0, 0, w, h)` and leaves it there. A host that drew with
  a viewport origin other than 0 and relied on the effect following it must call
  `Render(fbo, origin, size)` (C: `el_effect_render_to(effect, fbo, originX, originY,
  w, h)`) - the effect binds `fbo`, sets `(origin, size)` and draws into that
  rectangle. A host scissor stays the host's; the effect installs none of its own.
  `el_effect_render` keeps its signature, and the new export brings the count to 89.
  `el_effect_render_to` refuses a NULL or uninitialised effect (`EL_ERROR_INVALID_HANDLE`),
  a non-positive size and a negative origin (`EL_ERROR_INVALID_PARAMETER`).
- **A shader that reads `gl_FragCoord` while drawing the caller's target subtracts
  `uViewportOrigin`** (the library's five do). A host shader added to the layer stack
  has the same rule; a pass that draws its own buffer takes none.
- **The shared buffer is unchanged.** It is still the neon's reduced buffer over the
  whole viewport at the resolution scale, in grid texels with its origin at 0 - a
  reader maps `gl_FragCoord.xy - uViewportOrigin` over `GetViewport()`.
- **Pixels.** At origin 0 every frame is byte-identical to before. In a sub-rectangle
  the region equals the origin-0 frame byte for byte at an even-aligned origin; at an
  odd origin a few layers that draw through an interpolated uv (the scaled blits, the
  spotlight, the neon's cut and ring) may differ by ONE level on some pixels, from the
  GPU's interpolation rounding in window coordinates. Nothing outside the rectangle is
  touched. `neon-scale-check host` is the gate.

## 15. Renderers have registry ids (C2)

For a host that wrote its own `BaseRenderer`, or that reads the layer order in C++.
A C host is unaffected: no export changed (89), and `el_renderer_flags_e` is the same
values.

- **`RendererLayer::CUSTOM` is gone, and `RendererLayer` moved** from
  `base-renderer.h` to `renderer/renderer-id.h` (still included by `base-renderer.h`);
  it names only the five built-ins.
- **`BaseRenderer::GetLayer()` is now `GetRendererId()`**, returning a `RendererId`.
  A built-in returns `ToId(RendererLayer::X)`. A host renderer returns an id it got from
  `RendererRegistry::Instance()`: `Register("name", factory)` (the effect can then create
  it with `AddRenderer(id)`) or `AllocateId("name")` (a renderer you build yourself and
  add by pointer). Ids are `0x80000000 | n`, so they never equal a layer flag.
- **Register once per process.** Names and ids are never forgotten; registering the same
  name again returns `RendererId::NONE`. A host with several effects registers once and
  reuses the id (`Find(name)` first).
- **One renderer per id per effect.** `AddRenderer(ptr)` refuses (logged, nothing
  added, no exception or return value) a renderer whose id is `NONE`, unregistered or
  already in the stack - a probe that forgot `AllocateId` fails loudly in the log.
  Two probes in one effect need two ids.
- **The layer calls now cover customs.** `GetLayerOrder` returns every registered
  renderer's id and `SetLayerOrder` takes one permutation of them; customs no longer
  "keep their slot". `GetDefaultLayerOrder()` returns by value; `CreateRenderer` is gone
  (`AddRenderer(id)` replaces it). `AddRenderer(RendererLayer)` still compiles.
- **Constructing a built-in needs a GL context** (it always did: the members create
  vertex arrays), which `AddRenderer(id)` of a built-in inherits.


## 16. The colour cross-fade runs on the effect's clock (C3)

For any host whose effect's clock can be paused, seeked or reset, and for a host
that wrote its own renderer. The C ABI is unchanged (89 exports).

- **A cross-fade pauses with the clock.** It used to be advanced by each renderer
  on the host's raw frame step, so it ran on while `el_effect_clock_pause` /
  `Clock::Pause` held everything else. A fade in flight now freezes and resumes
  where it stopped; a colour-stop (or blend space, or ring size) edit made WHILE
  paused shows at once, without a fade, so an edit is never invisible. The
  pixels of paused fade frames are the only frames that change.
- **A finished fade does not come back.** Moving the clock back (Stop, Reset,
  `SetTime`) shows the current colours; the fade is cleared once it lands.
- **`NeonRectConfig::colorTransition` is new and belongs to the effect.** It is
  the fade as data (the ring faded from, a `double` start time, the duration, a
  chase flag), stamped into the ACTIVE config each refresh and stripped from
  anything passed to `SetConfig`, so `GetConfig()` never holds one and
  `SetConfig(GetActiveConfig())` is not an edit. A host never writes it; it is
  not in the field table, the C ABI, the demo panel or the presets dump. It
  takes part in `NeonRectConfig::operator==`, so the active config changes on
  the frame a fade starts and the frame it lands.
- **`FrameContext::deltaTime` is now `wallDeltaTime`.** A renderer of your own
  that drew anything from it should read `clockTime` instead (and integrate a
  rate with a `PhaseAccumulator`); `wallDeltaTime` keeps running while the clock
  is paused, for work that should, such as freeing an idle buffer.
- **`GradientRingLUT::Bake` / `Tick` are gone**: `Show(stops, space, size,
  transition, clockTime)` evaluates the fade and uploads only when the bytes
  change. The debug strip no longer keeps a fade of its own, so it always shows
  the same ring as the glow, re-shown mid-fade included.

## 17. Logging can be filtered and routed; errors can be read (C4)

C++ only: the C ABI is unchanged (89 exports) apart from logging less.

- **A Release build prints no DEBUG lines.** `EDGE_LIGHTING_LOG_LEVEL` (a CMake
  cache option: AUTO, DEBUG, INFO, WARN, ERROR) compiles out every level below it;
  AUTO is DEBUG in a Debug build and INFO otherwise. INFO and above print exactly
  as before, to `std::cout`, so a host that parsed stdout still can.
- **`Util::SetLogLevel(level)`** filters at run time (default DEBUG; ERROR is
  never filtered).
- **`Util::SetLogSink(fn, userData)`** sends every line to the host INSTEAD of
  stdout; call `Util::DefaultLogSink` from it to keep stdout too, and
  `SetLogSink(nullptr)` to restore. The sink is process-global: clear it before
  `userData` is freed, since globals destroyed at exit still log. It is called
  under a mutex, so it must not wait on another thread that logs; a line logged
  from inside it is dropped.
- **`Util::GetLastError()`** returns the last ERROR line logged on the calling
  thread (up to 1024 characters), whether or not it was printed. It is not
  cleared by a later success: read it right after the call that failed.
- **`EdgeLightingEffect::GetFailedLayers()`** lists the renderers whose
  `Initialize` failed (they are not in the stack). A shader that fails on its
  first frame is not listed: look for the error line or `GetLastError()`.
- **`log-util.h` no longer includes `<iostream>` or `<thread>`.** A file that
  relied on getting them through it includes them itself.
- **A C host logs less.** `el_animation_update` / `el_animation_apply` no longer
  print a line per call, and the getters' echoes are compiled out on every
  platform (they were live on Linux / Tizen). There is no C log control yet.
- A host linking BOTH the static library and `libedge-lighting-c.dylib` has two
  copies of the log state; a sink set on one does not see the other's lines.

## 18. The effect owns the GL fixed-function state and gives the host's back (D4)

Until D4 the library assumed the host's state (cull off, a full colour mask,
`GL_FUNC_ADD`, depth and stencil off) and left blend on `SRC_ALPHA,
ONE_MINUS_SRC_ALPHA` after `Render`. Now every draw applies its whole state
through a cache (`PipelineState`, `GLState`), and `EdgeLightingEffect::Render`
captures the host's state at the start and restores it at the end. What a
host sees change:

- **Any host state renders the same frame.** A stray cull face, colour mask,
  `GL_MAX`, depth or stencil test no longer breaks a layer.
- **The host's blend state comes back after `Render`**, not the library's
  leftover `SRC_ALPHA` blend. A host that drew after the effect relying on
  that leftover now has to set its own blend (neither demo did).
- **Depth and stencil no longer mask the effect.** A host that enabled a
  stencil or depth test to clip the effect used to have it honoured by every
  draw (the library never touched those tests, and the opaque fill fell back
  from its clear to a quad to keep it); every draw now applies them off. Clip with the scissor, which composites honour, or
  draw the effect into a target of your own and composite that.
- **`SetRestoreHostState(false)`** (C++ only) skips the ~16 state queries of
  the capture. The host must then set its own state every frame: a frame may
  leave the scissor off.
- **`GLUtils::NoScissorScope`, `NoCullScope` and `CompositeStateScope` are
  gone** (`util/gl-utils.h`). The effect does what they did.
- **A renderer of your own** (`RendererRegistry` id, bit 31) is handed the
  host's captured state before each call, not what the previous layer left,
  and may change any state: the library re-applies everything after it. It
  takes the cache like a built-in: `GLStateScope state = EnterGLState(ctx);`
  at the top of `RenderOffscreen` and `Render`, then `state.Get().Apply(...)`.
- **A renderer driven without an effect** captures and restores the host's
  state around each `RenderOffscreen` / `Render` call on its own.
- The C ABI is unchanged (89 exports); `el_effect_render` and
  `el_effect_render_to` restore the host's state like the C++ call.

## 19. The effect survives a lost GL context (D6)

Until D6 a lost context was unrecoverable: every wrapper held names from the
dead context, and destroying the effect afterwards called `glDelete` on them
- in whatever context was current, where the same numbers may name live
objects. Now (C++ only):

- **Report the loss, then the restore.** Call `effect.OnContextLost()` as soon
  as the context is gone, make the new context current, then
  `effect.OnContextRestored()`. The frames after it match a fresh effect with
  the same config and clock time. It returns false and lists
  `GetFailedLayers()` if a layer could not be rebuilt; that layer is removed
  from the order.
- **Order matters.** Call `OnContextLost()` before creating any GL object in
  the new context: the loss is a process-wide generation, and an object made
  before it is declared stale and leaked (forgotten, never deleted).
- **While lost the effect is inert.** `Update` and `Render` return at once and
  the clock does not run. `SetConfig`, `Attach`, `Detach` and `SetLayerOrder`
  work and are applied at the restore; `Initialize` and `AddRenderer` are
  refused (logged, nothing added). Destroying the effect makes no GL call.
- **Several effects.** Tell every one. One that is not told rebuilds itself
  at its next `Update`, `Render`, `SetConfig` or `AddRenderer` once a context
  is current. The static library and `libedge-lighting-c.dylib` each keep
  their own generation.
- **A renderer of your own** gets `OnContextLost()` (default: nothing) and
  `OnContextRestored()` (default: `Initialize()`). If your `Initialize` returns
  early on an "already initialised" flag, clear that flag in `OnContextLost`.
  GL names you hold yourself, outside the library's wrappers, are yours to
  drop there without deleting them.
- A `VertexArray` whose buffer holds no data now skips its draw (logged once)
  instead of drawing.
- The C ABI is unchanged (89 exports): a C host cannot report a loss yet.

## 20. Public, GL kit and internal headers; the host owns glad (E2)

> The GL kit's own root and CMake target went on 2026-12-24: see section 24.

Until E2 the whole of `lib/include/` was public and both libraries handed out
glad: the static library through its `PUBLIC` link, the C dylib by exporting
glad's ~4000 symbols (4508 exports in all, 89 of them the C ABI). Now:

- **The host owns glad.** Neither library contains or links it. Link your own
  glad (a glad1 build for GL 3.3 core, or a compatible one) and call
  `gladLoadGLLoader` before the first library call that draws. The library's
  GL calls go through glad's pointers, which resolve to your copy.
- **C hosts too.** `libedge-lighting-c.dylib` looks glad's symbols up in the
  host process when it loads and fails to load without them
  (`symbol not found in flat namespace '_glad_gl...'`). Link glad into the
  executable (on ELF export it, `-rdynamic`); a P/Invoke host loads a glad
  library first. A glad kept in an `RTLD_LOCAL` plugin is not found. The C
  ABI itself is unchanged (89 exports), and the dylib exports nothing else.
- **Public headers include no GL.** `lib/include/` - the effect, `Config`,
  fields, animations, `BaseRenderer` - can be included beside
  `<OpenGL/gl3.h>` or your own glad, in any order. Include names are
  unchanged.
- **The GL wrappers are an opt-in target.** `ShaderProgram`, `VertexArray`,
  `Framebuffer`, `Texture2D`, `UniformBuffer`, `GLState` / `PipelineState`,
  capture and stb-image moved to `lib/gl-kit/include/`: link
  `edge-lighting::gl-kit` (and your glad) to use them. `GLStateScope` /
  `EnterGLState` need `gl/gl-state-scope.h`.
- **The concrete renderers are internal.** `NeonRenderer`, `LensFlareRenderer`,
  `SpotlightRenderer`, `DropletsRenderer` and `DebugRenderer` are no longer
  includable: add them with `AddRenderer(RendererId)` /
  `AddRenderer(RendererLayer)` and configure them through `Config`.
- **Reading the neon's shared buffer** goes through
  `buffer/shared-buffer-view.h`: `Find` returns
  `std::shared_ptr<const SharedBufferView>` (`IsReady`, `GetTextureId`,
  `GetViewport`, ...); bind `GetTextureId()` with your GL or the kit's
  `BindSharedBuffer(view, unit)`. A host renderer can no longer PRODUCE a
  shared buffer (`SharedBuffer` is internal).
- **The capacities are constants, not macros.** `MAX_ARCS`,
  `MAX_SEGMENT_BOOSTS`, `SPOT_MAX_LAMPS` and `NEON_MAX_LOOP_SAMPLES` are
  `EdgeLighting::` constants in `config/capacities.h`; `SPOT_BLOOM_WINDOW_OUTER`
  is `EdgeLighting::Limits::SPOT_BLOOM_SUPPORT`. The tuning headers are
  internal.
- **CMake.** Link `edge-lighting` (core) and, for the wrappers,
  `edge-lighting::gl-kit`, plus your glad. (`edge-lighting-internal`, for the library's own tools and
  tests, is gone since: section 26.)

## 21. Shapes own geometry (E1)

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

Until E1 each neon rect held its own outline, and the droplets, the lens flare,
the spotlight clip and the debug box all followed "the first rect's" geometry
and side - so no layer could follow anything but rect 0, and the library's
other layers read neon config. Now `Config::shapes` holds the outlines and
every layer names the shape it follows by id. Every frame of a config that has
one shape is byte-identical to before; a C++ host does not compile until it
moves its geometry (this is a source break, taken on purpose), and a C host
moves its field ids.

- **What a host writes.** `Config::shapes` is a `std::vector<Shape>` (default
  ONE shape of id 1, at most `MAX_SHAPES` = 8). A `Shape` is `id` (read-only),
  `geometry`, `enable`, `glowSide`, `glowSideSoftness`. A neon rect names its
  shape by `NeonRectConfig::shapeId`; `0` means the first shape and an id no
  shape carries falls back to it (logged once per change). Two rects may share
  one shape. **Two rects that glow on different sides of one outline now need
  two shapes** (copy the geometry): the side belongs to the outline because the
  droplets read it too.
- **Old to new, C++.**

  | Before | Now |
  |---|---|
  | `cfg.neon.rects[i].geometry` | `cfg.shapes[k].geometry`, `k` the shape the rect names |
  | `cfg.neon.rects[i].glowSide`, `.glowSideSoftness` | `cfg.shapes[k].glowSide`, `.glowSideSoftness` |
  | `cfg.GetPrimaryGeometry()` | removed: `cfg.GetShape(id)` (exact; never finds 0), `cfg.ResolveShape(id)` (0 or dangling = the first shape, empty list = a default shape), `cfg.GetShapeOf(rect)` |
  | (nothing) | `droplets.followShape`, `lensFlare.followShape`, `debug.shape` (the box), `debug.rect` (the strip's rect index), `spotlight.clipFollowsShape` + `clipShape` |

  A host that kept a one-rect config and wrote `cfg.neon.rects[0].geometry`
  now writes `cfg.shapes[0].geometry`; nothing else changes.
- **Old to new, field table and C ABI.** New `FieldId` / `EL_CFG_` values:
  `SHAPE_ID` 50 (read-only), `SHAPE_ENABLE` 51, `SHAPE_GEOMETRY_WIDTH` 52,
  `_HEIGHT` 53, `_POSITION` 54, `_CORNER_RADIUS` 55, `_WINDING` 56,
  `SHAPE_GLOW_SIDE` 57, `SHAPE_GLOW_SIDE_SOFTNESS` 58,
  `NEON_RECT_SHAPE_ID` 132, `DEBUG_SHAPE` 608, `DEBUG_RECT` 609,
  `DROPLETS_FOLLOW_SHAPE` 707, `LENS_FLARE_FOLLOW_SHAPE` 816,
  `SPOTLIGHT_CLIP_FOLLOWS_SHAPE` 902, `SPOTLIGHT_CLIP_SHAPE` 903. **Retired,
  never reused:** 100-104 (`EL_CFG_NEON_RECT_GEOMETRY_*`, now 52-56 with the
  shape in `index.item`), 121 and 122 (`..._GLOW_SIDE`, `..._GLOW_SIDE_SOFTNESS`,
  now 57 and 58). The old enumerators no longer exist, so a C host fails to
  compile rather than reading another field. The paths in `el_field_info` and
  the presets' dumps change the same way (`neon.rects[].geometry.width` is
  `shapes[].geometry.width`).
- **Addressing shapes from C.** A new collection, `FieldCollection::SHAPES` /
  `EL_COLLECTION_SHAPES` (8), is addressed by `index.item`, the SLOT (like a
  lamp), and is resizable and erasable through the existing generic calls
  (`el_effect_get_count`, `el_effect_resize`, `el_effect_erase`;
  `el_effect_find_by_id` maps a shape id to its slot, which is how to find the
  shape a rect's `EL_CFG_NEON_RECT_SHAPE_ID` names - 0 or a miss is slot 0).
  The "first rect only" rule still holds for `NEON_RECTS`; it does not apply to
  shapes. The C ABI still has 89 exports. A resize assigns ids to new shapes.
- **Erasing or shrinking repoints.** An erase, and a resize that drops the
  tail, set every reference to a dropped id (rect `shapeId`, both
  `followShape`, `debug.shape`, `clipShape`) back to 0. Erasing the FIRST shape
  therefore moves every 0-reference, and every dangling one, onto the NEW first
  shape: a host that wants a rect to stay on a particular shape sets its
  `shapeId` to that shape's id rather than relying on 0.
- **A disabled shape hides its followers.** `Shape::enable = false` hides every
  neon rect on it, the droplets, the flare and the debug box that follow it. The
  neon's effective switch is layer AND rect AND shape, which also decides the
  `OpaqueMode::ALL` owner and `IsAnyNeonEnabled()`. A spotlight clip that
  follows the shape (`clipFollowsShape`) is NOT hidden: lamps never suddenly
  unclip.
- **The spotlight clip can follow a shape** (opt in, default off): with
  `clipFollowsShape` on, the clip's position, size and corner radius are the
  shape `clipShape` names, and its `edgeSoftness` and `mode` stay its own.
  Moving the shape rebuilds the strips. Off, the clip is independent app
  coordinates as before.
- **Animations.** A binding to a shape field takes the SHAPE ID in
  `index.item` (`Bind(FieldId::SHAPE_GEOMETRY_WIDTH, {item = id}, ...)`; the C
  `el_animation_bind` the same). `item = 0` means the shape the animation's
  neon-target rect is drawn on, and writes nothing when that rect does not exist
  (the D10 rule); a negative id is refused at `Bind`; an id no shape has is a
  logged-once apply-time no-op. Two routes to one shape (item 0 and its id)
  are ONE channel, so ADD / MULTIPLY terms compose and are not applied twice.
  A RESTORE writes back through the channel it captured, so a `shapeId` that
  changed after the capture does not send one shape's value to another. No
  library recipe wrote rect geometry; a custom animation that does reads and
  writes the target rect's shape (`cfg.GetShapeOf(*rect)`), as the demo's
  `EdgeExpand` reads it.
- **One frame changes.** The debug colour strip and stop dots annotate
  `debug.rect` (default 0) and show only while THAT rect is drawn (layer, rect
  and shape on, not `opaqueOnly`). Before, any rect being on drew them, so a
  config with rect 0 off and rect 1 on drew the strip of rect 0 over nothing.
  Only that case moves; every other frame is byte-identical.
- **Layers outside the neon no longer read neon config.** `debug` is the one
  named exception (it needs a rect's colour stops, blend space and hue rate).
  A host's own renderer follows a shape through `Config::ResolveShape`, not a
  rect.

## 22. Bad input is replaced at the door (I111, I118)

> The C ABI this section mentions was removed on 2026-12-20: see section 23.

Three C++ behaviours change for a host that handed the library a NaN, an
infinity, a negative step or a zero duration. A host that never did sees no
difference: every valid config renders and records exactly as before.

- **`SetConfig` sanitises.** `SanitizeConfig(Config &)` (declared in
  `config/config-fields.h`, GL-free) walks every numeric, writable leaf of the
  field table, collections included: a NaN becomes the field's default (the
  default `Config`'s value, or the default element a resize seeds for a field in
  a collection), an infinity becomes the row's max or min, and any other value
  outside `[min, max]` is clamped to it. Bools, enums and the read-only ids are
  left alone. The effect applies it to every config it is given, so
  **`GetConfig()` returns the sanitised base, not the exact value written**; a
  clean config is not copied. The animated config is sanitised each frame too,
  so an ADD term or a modulator that overshoots a row is clamped in
  `GetActiveConfig()` and the base keeps its value. Each field logs one WARN per
  process. `NeedsSanitizing(const Config &)` asks without changing anything.
  Before, one NaN made every frame a config change and defeated every renderer
  skip.
- **A bad frame delta is 0.** `Clock::Update`, `EdgeLightingEffect::Update`,
  `AnimationManager::Update` and `Animation::Update` treat a NaN, an infinite or
  a negative step as 0 (one WARN per process, `SanitizeFrameDelta` in
  `animation/clock.h`). The wall delta the renderers read, the coverage table's
  idle timer and every animation see 0 too. Before, a NaN froze the clock for
  good and a negative step ran animations backwards. A per-animation negative
  `SetSpeed` still runs one backwards; only the host's frame step is guarded.
- **`Animation::SetDuration` returns `bool`.** It refuses (error logged, old
  value kept, `false`) a non-finite or negative duration, and - through the new
  `virtual bool AcceptsDuration(float) const` - a duration of 0 on every recipe
  (a `FieldBoundAnimation` with a duration-rebuild hook, which divides by it: an
  oscillator's frequency is `1 / duration`). A `FieldBoundAnimation` you built
  yourself, with no hook, still accepts 0. Ignoring the result compiles as
  before. `el_animation_set_duration` returns `EL_ERROR_INVALID_PARAMETER` when
  the animation refuses (no new export, no arity change).
- **An OVERRIDE binding drops a non-finite value**, as ADD and MULTIPLY already
  did (logged once per binding), instead of writing NaN into the config.
  `AlternatingSign` (the hue-reverse recipe) holds its first value for a half
  period of 0 or less and no longer casts an unbounded count to `int`.

## 23. The C ABI is removed (2026-12-20)

**What went.** The whole flat `extern "C"` surface: `lib/capi/`, the shared
library `libedge-lighting-c.dylib` (89 `el_*` exports), the `el_*` / `EL_CFG_*`
names, the C demo `demo-capi/`, `tools/capi-check` and every gate that existed
only for them (`capi-check`, `exports-dylib`, the `el_field_e` / enum parity
tests). Sections 0 to 22 above describe the C ABI where it was part of a change;
they stay as history, and each of those sections names this one.

**Why.** The owner deprecated the C ABI and decided to remove it rather than
keep a second surface in step with the first. The C++ library is the one
surface now: backward compatibility with C hosts was not a constraint, and no
replacement was added. Several rules that were written "so the C ABI can ..."
(one parameterised function per job, an enumerator mirror per `FieldId`, never
changing an export's arity) no longer apply; the field table still types and
bounds every leaf, and its `help`, `hint` and `enumNames` still feed the
demo's generic panel.

**What a C or FFI host does.** Nothing in this tree serves it any more. Either
write a C shim of its own over the C++ API (`EdgeLightingEffect`, `Config`, the
field table in `config/config-fields.h`, `FieldBoundAnimation`) and link it
against `libedge-lighting.a`, or stay on a commit before the removal: **`e366b58`
is the last commit that has the C ABI**, `lib/capi` and `demo-capi` included.
A host that stays there loses everything after that commit.

**What a C++ host does.** Almost nothing. The static library and the demo are
the artifacts that remain. Two helpers that existed for the C ABI's "first
rect only" rule went with it: `Config::GetPrimaryRect()` becomes
`GetNeonRect(0)` and `GetPrimaryRectOrDefault()` becomes
`GetNeonRectOrDefault(0)`, same results. The demo's shared panel sources moved
from `demo-common/src/` into `demo/src/`.

## 24. The GL kit is part of `lib/include` (2026-12-24)

**What moved.** The GL kit's root, `lib/gl-kit/include/`, is gone: its headers
are in `lib/include/gl/`. The `gl/...` include names are unchanged. The three
kit headers that sat under `util/` are now in `gl/` with it:

| Before | After |
| ------ | ----- |
| `util/capture-util.h` | `gl/capture-util.h` |
| `util/gl-utils.h` | `gl/gl-utils.h` |
| `util/stb-image.h` | `gl/stb-image.h` |

`util/` (log, geometry, light ids, constants) holds GL-free headers only.

**CMake.** The `edge-lighting-gl-kit` target and its `edge-lighting::gl-kit`
alias are removed. All they added was the kit's include path, which
`edge-lighting` now carries. A host that linked `edge-lighting::gl-kit` links
`edge-lighting` instead, and still links its own glad beside it.

**Why.** A separate root and target for 18 headers was one more include path
for every consumer and one more thing to explain. The rule it held still holds,
now inside one root: **everything under `lib/include/` outside `gl/` includes
no GL header**, so a host can include it beside `<OpenGL/gl3.h>` or its own
glad in any order. `gl/` includes glad's header, so a host that includes
anything from it uses glad and no other GL header. The gates check exactly
this. `public-headers-host` and `public-headers-closure` cover every header
outside `gl/`, and the closure check fails if one of them reaches into `gl/`.
`gl-kit-host` compiles everything, the kit included, on glad alone.

## 25. `core/` splits into `core/`, `config/` and `buffer/` (2026-12-24)

**What moved.** `core/` held three unrelated things: the effect, the whole
configuration and the shared buffers. Each now has its own folder. File names
are unchanged, but a host's include lines change:

| Before | After |
| ------ | ----- |
| `core/config.h` | `config/config.h` |
| `core/config-fields.h` | `config/config-fields.h` |
| `core/color-transition.h` | `config/color-transition.h` |
| `core/capacities.h` | `config/capacities.h` |
| `core/shared-buffer-registry.h` | `buffer/shared-buffer-registry.h` |
| `core/shared-buffer-view.h` | `buffer/shared-buffer-view.h` |

`core/edge-lighting.h` and `core/gl-context.h` stay where they were.

**Two headers split.** `config/config.h` is still the one include for the
configuration, but each part is now a header of its own:

- `config-types.h`: the shared types (winding, glow side, cutoff, the
  opaque / blend / clip modes, clip area, colour stop, segment boost, arc).
- `config-shape.h`.
- `config-neon.h`.
- `config-debug.h`.
- `config-droplets.h`.
- `config-lens-flare.h`.
- `config-spotlight.h`.

A host that includes `config.h` changes nothing for this split.

`AnimationGroup` left `animation/animation.h` for `animation/animation-group.h`:

- Code that names `AnimationGroup` adds that include.
- `animation.h` keeps the playback enums, `Animation` and `AnimationPtr`.

**Why.** The folder told nothing about a header: the effect, a config struct
and a GL buffer's view all sat in `core/`. `config.h` (1387 lines) and
`animation.h` (1008) were over the 800-line ceiling the code is written to.
`core-renderer-free` now holds all three folders to its rule: the effect,
the config and the buffers name no concrete renderer.


## 26. One header root (2026-12-25)

**What moved.** `lib/internal/` is gone. Its headers are under `lib/include/`
at the same relative paths, so no include line changes:
`renderer/neon/neon-renderer.h` is the same name it always was, now in the one
root. The `edge-lighting-internal` target is removed; link `edge-lighting`,
plus your own glad when you include a GL header.

**What a host sees.** The built-in layers' headers (`renderer/<layer>/`) are
now on a host's include path. They are not the API: add a layer with
`AddRenderer(RendererLayer)` and configure it through `Config`. Their classes
change without a note here.

**One GL header is gone.** `gl/texture.h` is part of `gl/texture-2d.h`; `Texture` is
unchanged. Include `gl/texture-2d.h` for either class.

**What still holds.** A host can include the API beside `<OpenGL/gl3.h>` or its
own glad, in any order. That was a property of the root; it is now a property
of the folder. Every header is GL-free except those in `gl/`, in
`renderer/<layer>/`, and `buffer/shared-buffer.h` and `buffer/scaled-target.h`.
`EDGE_LIGHTING_GL_HEADERS_REGEX` in `lib/CMakeLists.txt` is that list, and
`public-headers-host` and `public-headers-closure` hold every other header to it,
a new one included.

**Why.** Two roots with the same folder names in each (`buffer/`, `core/`,
`renderer/`, `util/`) meant looking in two places for every header, a second
target for tools and tests, and a rule about which root a new header goes in.
The owner chose one root over keeping the built-in layers off a host's path.

## 27. The target carries what a host needs (2026-12-25)

**Nothing to do** for a host that already builds. Three things can be deleted or
will change:

- **C++17 comes with the target.** A `CMAKE_CXX_STANDARD` set only for this library
  is no longer needed. A target at C++14 that links `edge-lighting` is raised to 17.
- **The compile-time log level comes with it too.** A host that defines
  `EDGE_LIGHTING_LOG_LEVEL` itself should set the CMake cache option of that name
  instead, or the two definitions collide.
- **Adding the repository root works, and adds the library alone.** It no longer sets
  the build type, builds the demo or defines `glad` and `glfw` targets; a host that
  used those two brings its own.

## 28. Bad input is refused where it used to crash or hang (2026-12-26)

**Nothing to do** for a host whose values are in range; the calls keep their names
and arguments. What changes:

- **`AnimationGroup::Add` returns `bool`**: false, logged, for a null child or one
  that already contains the group. A subclass of `Animation` that holds other
  animations should override the new `Reaches`, or `Add` cannot see through it.
- **`Animation::SetSpeed` returns false for a speed that is not finite** and keeps
  the old one. A negative speed still counts as 0.
- **A null input to `Multiplier`, `Adder` or `Remap`** is logged and counts as 1 in a
  product and 0 in the others.
- **The smallest `resolutionScale` is 0.125 for the neon and the lens flare**, as it
  was for the spotlight. A smaller one is clamped, so a host that set one draws
  sharper and at more cost than before.
- **Overlapping glows add again after a failed allocation**, at the next viewport
  size, scale or number of drawing rects, instead of only in a new context.
- **`NeonRenderer` driven without an effect** may be given a new config between
  `RenderOffscreen` and `Render`; `Render` then runs the offscreen phase again.

## 29. A host may set up before GL, and leave GL state set (2026-12-26)

**Nothing to do** for most hosts. What changes:

- **`AddRenderer`, `SetConfig` and `Update` work before `Initialize`**, with no GL
  loaded or no context current. They crashed, or left the neon without its colours.
- **A sampler object on texture units 0 to 12 is unbound by a frame** and not given
  back, like the texture bindings. A host that binds a sampler once at startup must
  bind it again after `Render`. A shared-buffer reader that wants its own sampler
  binds it after `BindSharedBuffer`.
- **Unpack and pack state no longer matter**, and are given back.
- **A failing buffer allocation is logged once**, not every frame. A host that counted
  error lines sees fewer; `GetLastError()` is set at the first one.
- **`AnimationGroup::Add` returns false for a child the group already has.** It was
  added twice and ran at double speed; a host that relied on that sets the speed.
- **The refusal of `SetConfig` inside `OnComplete` has a new message.** It is still
  refused: make the call after `Update` returns.
- **Droplets may move by one level on a handful of pixels** (3 bytes of
  44 million over 18 frames).

## 30. Positions outside one lap wrap (2026-12-26)

**Nothing to do** for a host whose positions are in [0, 1]. What changes:

- **An arc's `start` may be any value.** A negative one, or one past a lap, drew the
  arc partly or wholly dark. A host that wrapped it by hand may stop.
- **A base-ring colour stop outside [0, 1] wraps**, except that 1 stays the ring's end.
  It used to stretch the ramp toward it. The stops of an arc or a segment do not wrap,
  as before.
- **`Clock::SetTime`, `Animation::SetElapsed` and `Animation::SetProgress` return
  `bool`**: false, logged, for a time that is not finite (for `SetProgress`, a NaN),
  and the old one is kept. `SetProgress` also returns false, without a log, where the
  duration is 0. A negative elapsed and a progress outside [0, 1] are still pulled in.

## 31. An animation belongs to one effect (2026-12-26)

**Nothing to do** for a host that attaches each animation to one effect. What changes:

- **`EdgeLightingEffect::Attach` and `AnimationManager::Attach` return `bool`.** One
  that is attached to another effect is refused, with an error: it was advanced by
  both and ran at double speed. Detach it there first, or give each effect its own (a
  copy of an animation is attached to nothing). Destroying an effect detaches all.
- **`AnimationManager` can no longer be copied.**
- **On GLSL ES, every program sets `precision highp sampler2D`.** Nothing changes on
  desktop. Check the glow and the frame time on your device: the tables were read at
  whatever `lowp` means there.

## 32. An HSV blend across red, and three small fixes (2026-12-27)

**Nothing to do.** What changes:

- **An HSV gradient that crosses red no longer has a magenta texel in it.** RGB and HSL
  gradients draw as before.
- **`MakeArcWipe` takes positions any number of laps apart.** With `endPos` more than a
  lap behind `startPos` it drew nothing.
- **`AnimationGroup::Reset` writes each child once.** An `ADD` or `MULTIPLY` child was
  applied twice.
- **`SetConfig` turns a NaN colour in a rect's stop into white**, as it does in an arc's
  or a segment's. It became the default ring's red.

## 33. Animated values out of range, and a copied shape's id (2026-12-28)

**Nothing to do.** What changes:

- **An animated `intensity` or `bloomStrength` below 0 draws as 0.** It used to blow the
  glow up. `GetActiveConfig()` still shows the value the animation wrote.
- **An HSL blend clamps its stops' colours to [0, 1].** An animated channel over 1 gave a
  grey or broken gradient. RGB and HSV blends are as before.
- **A shape reference that names no shape goes to the first shape even when `SetConfig`
  gives a copied shape that id.** It moved onto the copy.
- **A `SetDurationRebuild` hook may call `ClearBindings()` or replace itself.**
- **A lamp's cone is drawn at most about 100,000 px long** where its `throwLength` is
  animated past that. A larger throw could hang `Render`.

## 34. A negative animated size, and a rect added to an empty group (2026-12-29)

**Nothing to do.** What changes:

- **An animated shape `width` or `height` below 0 is 0**, for every layer and in
  `GetActiveConfig()`. With a partly lit ring it gave very slow frames and could hang
  the GPU.
- **A rect added after `neon.rects` was empty starts from the phase the last `rects[0]`
  stopped at.** The empty group kept turning it at 0.5 rev/s, so even a rect with
  `hueRotationRate` 0 came back with its colours moved.

## 35. A closing arc, and the flare on a collapsed side (2026-12-29)

**Nothing to do.** What changes:

- **A lone arc closes the ring smoothly.** Its two ends blend over the last 14 px of gap,
  as two arcs' ends do. `MakeOutlineTracer` kept a dark notch until its last step, and
  `MakeOutlineCollapse` opened with one. An arc that leaves a wider gap draws as before.
- **The flare's sun stays on the line that is left when one side of its path collapses**
  (a negative `perimeterOffset`, or a shape animated to 0 wide or high). It jumped to the
  shape's centre; it still goes there when both sides collapse.

## 36. Colour changes keep the glow's fields (2027-01-01)

**Nothing to do.** What changes:

- **Editing `colorStops`, or a `colorTransitionDuration` fade, is cheaper** while every stop
  is opaque. Its frames may differ from before by 1 level of 255; the first frame after the
  colours hold is shaded directly, as before.
- **The first colour change of a rect with no rotating hue builds the field programs**, a few
  milliseconds once, as the first intensity change already did.
