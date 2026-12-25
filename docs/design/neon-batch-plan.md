# Phase F: more neon rects, and glows that add where they cross

Status: **C1 to C6 built, 2026-12-21 to 2026-12-23** (section 4, a "built" note
per step): up to four rects' glows add before one tone map, and `MAX_NEON_RECTS`
is 16. **C7, the measurements on other GPUs, needs the hardware.** Sections 1 and
2 describe the tree before it. Proposed 2026-12-20. Phase F of
[`architecture-redesign-plan.md`](architecture-redesign-plan.md) (finding F9:
"multi-rect is N copies of a single-rect pipeline"). That plan gives it one
paragraph and two triggers. This document turns it into steps, and first asks
whether the work is needed at all, because the full batch is the largest
rewrite the neon has had and the cheaper options cover each trigger on its
own.

## 1. Where things stand

Since [`neon-multi-rect-plan.md`](neon-multi-rect-plan.md) (steps 1-5, built;
measurements in [`neon-multi-rect-implementation.md`](neon-multi-rect-implementation.md))
a neon of N rects is N `NeonInstance`s sharing one `NeonPrograms`. Each
instance has its own emission table, glow coverage table, gather buffer,
reduced buffer (`mScaled`, a window of the viewport's reduced grid once two
rects draw), two fields, blit and edge ring. When two or more draw,
`neon-combine.frag` copies their windows into one viewport-wide buffer, the
shared buffer `SharedBufferId::NEON`. The frame composites each rect's glow
over the ones behind it, in z-order, fill included (D7).

What that costs, measured on an Apple M2 Pro at 1280 x 720, scale 0.5
(`instances --time`, step 4):

| rects | still | hue | intensity |
| ----- | ----- | --- | --------- |
| 1 | 0.016 ms | 0.123 ms | 0.066 ms |
| 4 | 0.074 ms | 0.410 ms | 0.195 ms |

Cost is about linear in N, about 0.1 ms per animated rect, much of it CPU (each
instance uploads its own uniforms). Texture memory at scale 0.5, 1080p: 4.16 MiB
for one rect, 13.09 MiB for four; at 4K, 16.1 and 38.6 MiB. Nothing has been
measured on the AMD Radeon Pro 5300M or on the target device with several
rects.

`MAX_NEON_RECTS` is 4 (`config/config.h`). Nothing in the code needs it to be 4:
it bounds `NeonRenderer`'s instances and `DebugRenderer::mHuePhases`.

## 2. The two triggers, and what each actually needs

**Trigger 1: more than four rects.** The per-instance design scales linearly
and has no hard limit. Raising the cap is a constant, a test of the clamp and a
measurement. What would stop it is cost on the device: at 0.1 ms and ~3 MiB
(1080p) per animated rect on an M2, eight rects is about 0.8 ms and 25 MiB, and
a mobile GPU is slower. So trigger 1 needs a batch only if the device's budget
says so at the rect count the product wants.

**Trigger 2: the notch where glows of different hues cross.** Over in z-order
halves the lower glow where two hues cross (a red mid under a green mid comes
out (0.25, 0.51) against the ideal (0.51, 0.51); the table is in section 3 of
the multi-rect plan). Under a rotating gradient almost every crossing has two
hues. Fixing it needs the glows ADDED before the tone map, or at least screened.
Two ways:

- The multi-rect plan's step 6, option 2: each rect's blit and ring screened
  into a full-resolution intermediate, then one over onto the target. Screen
  sits between over and the ideal (red tail 0.3 under a green core 3: over
  (0.06, 0.86), screen (0.39, 0.86), ideal (0.12, 0.86) - screen overshoots
  there). Costs a buffer over the union of the glow boxes (up to 8 MB at 1080p
  in RGBA8) and one pass, and forces every fill under every glow (D7 lost).
- The batch below, which sums emission in one fragment and tone-maps once: the
  ideal, exactly.

| option | fixes trigger 1 | fixes trigger 2 | size |
| ------ | --------------- | --------------- | ---- |
| A. raise `MAX_NEON_RECTS` | yes, at linear cost | no | days |
| B. screen intermediate (step 6) | no | mostly (screen, not the ideal; fills under glows) | a week or two |
| C. batched neon (F1) | yes, and memory and draws stop scaling with N | yes, the ideal sum | months, in stages |

**Recommendation.** Run step F0 first. Take the smallest option that covers
the trigger that holds: A for the count alone, C's stages 1-2 (byte-identical,
section 4) if A's cost fails the device budget, C in full if the notch is seen
on the device. B is not recommended. It costs a full-resolution buffer and the
fill order for an approximation of what C computes exactly, and C's stages do
not build on it.

## 3. Step F0 - decide on evidence

1. **The notch, offscreen.** A `neon-scale-check` scene of two rects crossing
   at different hues under a rotating hue, frames dumped at the crossing,
   beside the same frame with the two glows summed before the tone map. Build
   the summed reference from two single-rect renders through a tool-only
   switch that writes the pre-tone-map emission (half float). Measure the
   notch in levels; put the picture in `docs/images/`.
2. **The same on the target device**, since the multi-rect plan made the device
   the judge (D1). This needs a device, like audit batch 5.
3. **The count the product needs.** An owner's answer, not a measurement.
4. **Cost at that count**: `instances --time` and `--memory` with the cap
   raised in a scratch build, on the M2, the AMD 5300M (never measured with
   several rects), and the device if possible.

The outcome picks A, C1-C2 or C. Record it in the progress log, as each
D-phase decision was.

### 3.1 F0 results (2026-12-20, Apple M2 Pro)

Built: `neon-scale-check notch` and `instances --grid N` (tools only, commits
2a1eed6, 0d73815, 5b52978; `tools/neon-scale-check/README.md`). Items 2 (the
device) and 3 (the count) are still open.

**The reference is checked before it is used.** `notch` reads each rect's
shared buffer (RGBA16F, undithered, no cut: `neonToneMap(E)`), inverts the
tone map per texel, sums the emission and tone-maps it again. It validates
that against the library: two coincident rects summed must match one rect
drawn at twice the intensity, with bloom off (bloom's reach grows with
intensity, so 2x intensity is not 2x emission). The worst error was 0.17 of an
8-bit level, against a bound of 4 half-float steps plus 0.25 of a level. A
wrong inverse (gamma or shoulder) fails the check by 5-17x the bound.

**The notch is large, and it is not only at the crossings.** Shared buffer,
scale 0.5, 1280 x 720, two rects in a plus, |over - ideal| in 8-bit levels
over the texels both glows light above alpha 0.1:

| scene | max | 99th percentile | over darker than ideal, worst |
| ----- | --- | --------------- | ----------------------------- |
| same hue | 24 | 24 | 0 (over is brighter: a tone map of a sum is below the sum of tone maps) |
| red under green | 233 | 106 | 233 (red 0.04 where the ideal is 0.96) |
| rainbow, rotating, 4 frames | 122-204 | 33-68 | 21-204 |
| one-sided band with a cutoff | 183 | 132 | 183 |

Screen, option B, is off from the ideal by up to 146 levels too (it overshoots
where a core meets a tail), which confirms dropping B.

| today (over in z-order) | the summed ideal |
| ----------------------- | ---------------- |
| ![red under green, over](../images/neon-batch/red-green_f00_over.png) | ![red under green, ideal](../images/neon-batch/red-green_f00_ideal.png) |
| ![rainbow, over](../images/neon-batch/rainbow_f01_over.png) | ![rainbow, ideal](../images/neon-batch/rainbow_f01_ideal.png) |

What the pictures show that the table does not:

- **The front glow fogs the back line.** Over takes the front glow's alpha (its
  brightest channel) out of everything behind it, so the red line dims wherever
  the green rect's glow lies over it, not only at the four crossings. In the
  ideal the red line keeps its colour through the green glow. This is the
  defect the multi-rect plan called the notch, and it covers a large area.
- **At the cores the two looks differ by intent.** Over draws the front tube
  in front of the back one (the "solid tube" the multi-rect plan chose it for).
  The ideal merges the two cores into a bright star. Which is wanted is the
  owner's call (DF3), not a measurement.

**Cost past four rects.** In a scratch tree with `MAX_NEON_RECTS` raised to 16,
`instances --grid 16`: N cards splitting a 1280 x 720 frame (total card area
about constant, so the growth is the per-rect overhead), scale 0.5, ms, min of
5 runs of 300 frames:

| rects | still | hue | intensity | hue, CPU of the calls |
| ----- | ----- | --- | --------- | --------------------- |
| 1 | 0.038 | 0.124 | 0.068 | 0.117 |
| 4 | 0.106 | 0.589 | 0.276 | 0.577 |
| 8 | 0.126 | 1.103 | 0.466 | 1.091 |
| 12 | 0.173 | 2.005 | 0.701 | 1.988 |
| 16 | 0.211 | 2.779 | 0.972 | 2.761 |

Texture memory, MiB, same layout scaled to the viewport:

| rects | 1080p still | 1080p hue | 4K still | 4K hue |
| ----- | ----------- | --------- | -------- | ------ |
| 1 | 4.2 | 4.8 | 16.4 | 18.5 |
| 4 | 16.1 | 16.8 | 51.0 | 52.9 |
| 8 | 24.1 | 25.1 | 71.7 | 74.2 |
| 16 | 41.9 | 44.6 | 110.4 | 115.8 |

- Cost is linear, about 0.17 ms per rect under a rotating hue and 0.06 ms
  under an intensity animation. A still frame costs almost nothing.
- **The animated frames are CPU-bound**: the CPU time of the calls is within 1%
  of the frame time. A rotating hue at 16 rects is 2.8 ms of CPU on an M2 Pro,
  a sixth of a 60 Hz frame. On an embedded CPU several times slower, that is
  most of the frame. Stages C1-C2 (one block upload, one draw per pass) attack
  exactly this cost. Where the CPU goes per rect is unprofiled: a `sample` of
  the run caught the per-case shader compiles, not steady frames.
- Memory is about 2.5 MiB per rect at 1080p and 6 MiB at 4K. That would matter
  on a device with a tight GPU budget, not on a desktop.

**Decision (owner, 2026-12-20): the glows add (DF3).** That needs option C
through C3 whatever the rect count, so the device run (item 2) no longer
decides between options; it is still the measurement for C7. The count (item 3)
now only sets the cap in C6.

**What F0 said before the decision.** Trigger 2 holds on the desktop: the difference is not
a few levels, and it is visible as fog over every back line. Whether that is a
defect or the chosen look is DF3. Trigger 1 has no hard limit: 16 rects work
with today's design. The cost is CPU, and whether 2.8 ms (M2) is affordable
depends on the device and the count (items 2-4).

## 4. Option C - the batched neon

### 4.1 The idea

One gather, one shading pass and one ring, each over every rect, reading every
rect's data from per-rect slices of shared tables. A fragment sums the
pre-tone-map emission of each rect whose glow reaches it, then tone-maps once.
Where only one rect reaches, that is today's single-rect shading, so the
arithmetic, and the pixel, can be the same.

### 4.2 What becomes per-rect data

| today, per instance | batched |
| ------------------- | ------- |
| 24 shade uniforms (`neon-shade-uniforms.h`) | a `RectBlock` std140 array, one struct per rect |
| `ArcBlock`, `SegmentBlock` (`MAX_ARCS` = `MAX_SEGMENT_BOOSTS` = 8, ~300 B a rect) | one block each, per-rect ranges (offset + count in `RectBlock`) |
| `LoopSamplesBlock` (128 vec4, 2 KiB a rect) | 2 KiB x N is 16 KiB, the GLES 3.0 minimum block size, at 8 rects. Move the sample positions into the emission table (one more row per rect) or a texture |
| gradient ring, segment and arc LUTs | atlases, rows per rect |
| emission table (`N_SAMPLES x 2`) | one table, two rows per rect |
| glow coverage table (`GLOW_COVER_HEIGHT` rows, per-rect width) | one atlas, a band of rows per rect, each with its own stored layout and split (they already live with the table, I59) |
| gather buffer (a region per rect) | one atlas of the rects' gather regions |
| glow and ring fields | atlases of per-rect regions; the composite sums `col_i * Fa_i + seg_i * Fs_i` over the rects, then tone-maps. The factorisation holds because the sum is still linear in the hues before the one tone map |
| `mScaled` per rect, plus the combined buffer | one viewport-wide reduced buffer, which IS the shared buffer; the combine pass and its buffer go |

The sizes stay small: about 0.5 KiB of uniforms per rect besides the samples.
The binding is what changes. `neonShade` (1236 lines in `neon-shade.glsl`)
reads its uniforms as globals and must read `rects[i].x` instead, so it is
rewritten throughout, not touched in a few places.

### 4.3 The hard part: per-rect masks after one tone map

Each rect's one-sided cut, cutoffs and fill are COVERAGE applied after the tone
map, at full resolution, in the blit and the ring
([`glow-side-comparison.md`](glow-side-comparison.md) is why: masking the linear
emission instead brought back a staircase and changed the edge's look). With
one tone map over a sum there is no "after the tone map" per rect. This is why
the multi-rect plan gave every rect its own buffer (its section 4), and it is
the first thing option C must settle.

Candidates, for a fragment with rect masks `m_i` and summed emission `S`:

- **(a) masks on the linear emission:** `tonemap(sum m_i E_i)`. Simple and
  exact in overlaps, but not equal to `m * tonemap(E)` for one rect. Every
  one-sided or cut config moves, which is the change `glow-side-comparison.md`
  undid. Not recommended.
- **(b) positional weights (recommended for the spike):**
  `tonemap(S) * M`, with `M = sum m_i p_i / sum p_i`, where `p_i` is a cheap
  POSITIONAL estimate of rect i's glow at the fragment (its halo kernel at the
  fragment's SDF distance, times its intensity). It needs no per-rect texture,
  so the blit can compute it from `RectBlock` at full resolution as it computes
  the masks today. For one rect `M = m`: today's frame. Where only one rect's
  glow reaches, the same. Error only in overlaps where the rects' masks
  differ, and the gate measures it.
- **(c) per-rect channels:** the reduced buffer keeps the top two rects' share
  per texel beside `tonemap(S)`. Exact weights, more memory and a format
  question. The fallback if (b)'s overlap error is visible.

The fill keeps D7 (a front rect's fill hides the glow behind it) as one more
positional mask: rect i's `m_i` is multiplied by `1 - fill_j` for every rect j
in front of it that has a fill. `OpaqueMode::ALL` stays the backmost rect's
clear, drawn first.

The shared buffer's contract ("no cut, no cutoffs, no fill") is `tonemap(S)`
exactly, so it gets simpler: it is the reduced buffer, with no combine.

### 4.4 The other hard parts

- **The blit / ring partition.** Today each rect's blit and ring are disjoint
  meshes built from the same floats (`PushAnnulus`), checked by `partition`.
  The batch's ring is the UNION of the rects' annuli, which overlap, and
  triangle meshes do not union. Proposed: draw every rect's ring annulus, and
  discard a pixel that a LOWER-index rect's ring also covers. Draw the lit
  bands' boxes for the blit and discard a pixel inside any ring. Both decide
  with one analytic predicate on the same `gl_FragCoord`, so each pixel is
  drawn once. This is a new partition scheme, and `partition` must be
  rewritten for it before anything else in C3 is trusted.
- **Skips.** Today a change to rect 1 redraws nothing of rect 0's. A union pass
  redraws everything when any rect moves, which is the I47 shape of regression
  for N rects with one animating. Proposed: per-rect `PassKey`s as today, and
  the union pass redrawn only over the dirty rects' glow windows (scissor, one
  draw per window). `sequence`'s pass-recorder assertion ("a still rect 0
  under a moving rect 1 draws none of rect 0's passes") becomes "draws only
  rect 1's window".
- **The per-fragment loop.** A fragment loops over the rects whose glow box
  contains it (a box test from `RectBlock`), so cost grows with the overlap,
  not with N. A shader loop over `rects[i]` must not unroll, which is the same
  care the gather and the coverage bake already take.
- **One program, many targets.** The multi-rect plan's risk (one program
  drawing several FBOs a frame, measured 93-624x on the AMD driver when the
  blend state differed) mostly goes away: each pass draws one target once.
- **The output dither.** One pass dithers once, so the correlated dither of
  overlapping tails (3-3.8x the grain of one rect, step 2's finding) goes too.

### 4.5 Stages

Each stage ends green on every gate. Stages C1 and C2 change no pixel at all,
and are worth having for trigger 1 even if C3 never runs.

**C1 - rect data in blocks, one rect.** `RectBlock` replaces the 24 shade
uniforms. `neonShade` and the gather read `rects[0]`, and each instance still
draws its own passes, uploading its own slot. Byte-identical on every gate
(`check`, `sequence --digest`, presets 133/0, the cover set, `instances`).
`NeonShadeUniforms` becomes the block's field list, so the key and the upload
still cannot disagree. Risk: Tizen's block-size and register limits. Run the
shader-rules gate and a device compile.

*Built 2026-12-21 (96dd62c, 76ea31e, 53fc28e).* 21 of the 24 values are the
members of `NeonRect` (`neon-common.glsl`) and its C++ twin `NeonRectData`
(`renderer/neon/neon-rect-block.h`, `PackNeonRect` fills it from `NeonShadeUniforms`,
so an uploaded value is still a keyed value). `uMVP`, `uResolutionScale` and
`uBlitOwnsCut` stay plain uniforms: they belong to the pass, and C3's union
pass has one of each. The block is `RectBlock { NeonRect uRects[NEON_RECT_SLOTS]; }`
at binding 4, `NEON_RECT_SLOTS` 1 (`neon-tuning.h`). The shading reads it
through one accessor, `NEON_RECT`, with each old uniform name defined onto a
member, so `neon-shade.glsl` lost only its declarations and C3 changes one
place. The values are per (rect, pass), so each instance keeps three buffers:
glow (pass 1b and its field bake, which take identical values), ring (the ring
and its field bake, scale 1.0, the ring's limits) and gather (the shape at the
gather scale). Each is uploaded only when its bytes change. The blit, the field
composites, the fill and `UploadEdgeMaskUniforms` keep plain uniforms until C3.
A std140 struct that disagrees with the GLSL is silent garbage, so
`neon-scale-check uniforms` compares the driver's member offsets and the
block's size (112 bytes) with the C++ struct on every program that declares
it. A member swapped on either side fails it. `static_assert`s and
`tests/neon-rect-block-test.cpp` pin the layout on the CPU.

Byte-identical: `check`, the cover set (max 0), presets 133/0, `sequence
--digest`, `instances`, `notch`, `partition`, `mirrors`, `shared-buffer`,
`host`, `context-loss`, `state-calls`, the guide figures against the parent
build, ctest 641/641, Debug with `-Werror`. Timing on the M2 is unchanged
within noise (0.98-1.04): the CPU cost per rect that F0 found is not in the
uniform calls, so C1 did not remove it. Not done: a device compile, which is
C1's real risk (block size, registers), and the AMD run.

**Where the per-rect CPU goes (profiled 2026-12-21, before C2).** A `sample`
of `time --mode hue` on the M2: outside the shader compiles, nearly all the
frame's CPU time is inside `glDrawArrays`, in the driver's per-draw dispatch
(`gleDoDrawDispatchCoreGL3`, `gldUpdateDispatch`) and its
`GLDContextRec::beginRenderPass`, which starts a Metal render pass each time
the bound target changes. Each rect today draws its own emission table, gather
buffer and field into textures of its own, one rect after another, so it pays
for its own draws and its own render passes. C2 therefore splits in two
measured parts: first one render pass per pass KIND (the instances' offscreen
passes run pass by pass across the rects, each kind writing slices of one
atlas, the target bound once), then one draw per pass kind where the inputs
allow it. Sub-steps, each byte-identical and measured at 1, 4 and 16 rects:

- **C2a** - the offscreen frame runs pass-major across the instances, and the
  emission table is one atlas (two rows a rect) bound once for every rect's
  draw. Measures what one render pass instead of N saves.
- **C2b** - the gather buffers in one atlas.
- **C2c** - the glow coverage tables in one atlas.
- **C2d** - the two fields in atlases.
- One draw per pass kind (rather than one per rect into one target) needs the
  per-rect LUTs and light blocks indexed by rect. The gradient ring's width is
  per rect (`ringSize`), so its atlas cannot be byte-identical without a
  common width. Decided after C2a's measurement shows whether the draws or the
  render passes are the cost.

*C2a built 2026-12-21 (470a2ba, 48cf85d; the `render-passes` mode 950fb64,
5d313b4, 83b348f).* The instance's offscreen frame is split into
`PrepareOffscreen` (every decision and key, kept in a per-frame `mPlan`), one
stage per pass kind (emission, cover, gather, shade) and `FinishOffscreen`
(ring field bake, target restore, commits, `MarkReady`), and `NeonRenderer`
runs each stage on every instance before the next. The emission tables are two
rows each of one atlas bound once for the stage. Byte-identical on every gate
(re-run by the orchestrator: ctest, `check`, cover max 0, presets 133/0,
`instances`, `shared-buffer`, `host`; the implementer also `sequence --digest`
and the rest). Target binds on a hue frame, before / after: 23 / 17 at 4 rects,
83 / 53 at 16. **Time barely moved**: hue at 16 rects 2.655 -> 2.642 ms, the
slope per rect 0.169 -> 0.168 ms under hue, 0.061 -> 0.055 under intensity.
So render-pass switches are not the per-rect cost; the draws' own dispatch is.
That makes C2b-C2d as planned (atlases that only save render passes) not worth
their risk. What can cut the cost is fewer DRAWS: one draw per pass kind for
every rect, which needs the per-rect LUTs and light blocks indexed by rect, or
C3's union pass, which draws the shading once for all rects anyway.

**C2 - atlased tables, one draw per offscreen pass.** The LUTs, emission table,
coverage table, gather buffer and fields become atlases with a slice per rect,
each pass drawing every dirty slice in one draw (a rect index per vertex,
`flat`). Shading is still per instance. Byte-identical: the same arithmetic per
texel, on the same grids. `instances` checks each slice against a single-rect
effect texel for texel, as it checks each rect's buffer today. This is where
memory and draw counts stop scaling with N. Raise `MAX_NEON_RECTS` here if
trigger 1 is all there is.

**C3 - the union shading pass, the summed tone map, mask mode (b).** One pass
1b over the union of the glow quads, writing the one reduced buffer, which is
now the shared buffer. The combine and the per-rect `mScaled` go. One blit with
`M`. The ring stays per rect for this stage, composited with the same `M`. New
gate `batch-reference`: N rects against the summed pre-tone-map reference of
F0, with `M` from a CPU mirror. Bounds to set from the spike: a single rect and
disjoint rects byte-identical, overlaps within a stated level count. Today's
`instances` byte-identity to N single effects is retired for overlapping
scenes. That is the point of the change, and the owner signs it off with the
F0 pictures.

*C3 as designed 2026-12-22, after C2a.* The paragraph above assumes one pass
reads every rect's tables. Without the C2b-C2d atlases that program would bind
each rect's gather buffer (two), coverage table and three LUTs, about 24 texture
units at four rects against the 16 GLES 3.0 guarantees, and C2a showed the
atlases buy no time. So C3 sums the rects in the buffers they already have:

- **The switch.** Two or more rects drawing and `mScaled` in half float, the
  same count `regionBuffers` follows. One rect drawing takes today's path,
  untouched, so DF6 holds by construction. On the RGBA8 fallback a linear
  emission cannot be stored, so the layer keeps today's over-compositing there
  (logged once).
- **Linear windows.** With the switch on, each rect's pass 1b and pass 1c
  write its PRE-TONE-MAP emission `E_i` into its own region buffer (a flag on
  the two programs that skips `neonToneMap` and the alpha). The field's
  factorisation is untouched: `col * Fa + seg * Fs` is still what pass 1c
  forms, only no longer tone-mapped.
- **The resolve replaces the combine.** Every drawing rect's window is added
  (`GL_ONE, GL_ONE`, `texelFetch` 1:1, as the combine copies today) into a
  viewport-grid sum `S`, and one pass writes `T = tonemap(S)` with the grade's
  alpha into the combined buffer, which is the shared buffer. The contract (no
  cut, no cutoffs, no fill) is unchanged; the image is now the sum, not the
  over-composite. Same key and skip as the combine (`mCombineCache`).
- **Exact weights for the masks** (DF4, mode (c) with data already in memory,
  in place of (b)'s positional estimate). Where several rects light a pixel,
  the cut, cutoffs and front fills of each must still apply to its share. The
  blit writes `T * M`, `M = sum_k m_k e_k / sum_k e_k`, with `e_k` the peak
  channel of rect k's linear window read bilinearly at the pixel and `m_k`
  rect k's full-resolution masks (cut, cutoffs) times `1 - f_j` for every
  rect j in front of k with an opaque fill, `f_j` its fill coverage by the
  same expression `neon-fill.frag` draws. A pixel one rect lights has `M =
  m_k`, today's mask. Per-rect values come from a `RectBlock` with every rect
  in it (`NEON_RECT_SLOTS` = `MAX_NEON_RECTS`), the windows as separate
  samplers (no sampler array: that is a bare uniform array). The fills are
  drawn first, in rect order; then the glow.
- **One blit, per-rect rings, one partition by predicate.** With the switch on
  the blit is ONE draw over the box of every rect's lit band, keeping a pixel
  inside some rect's band and inside no rect's ring; rect i's ring is its
  annulus, discarding a pixel inside the ring of a rect before it. Both decide
  on the same floats and `gl_FragCoord`, so each pixel is drawn once
  (`partition` gains random multi-rect configs). The one-rect path keeps its
  meshes.
- **The ring adds the others at reduced resolution.** Rect i's ring shades its
  own `E_i` at full resolution and adds every other rect's linear window,
  bilinearly, then tone-maps, masks with the same `M` (its own `m_i` taken at
  full resolution), dithers. Its field composite does the same. The error left
  is where two rings cross: there the other rect's line comes from its
  reduced window, softer than a ring would draw it. C4 removes it.
- **Gates.** One rect: every gate byte-identical. Several: `batch-reference`
  (new) holds the shared buffer to F0's summed reference and the frame to a
  CPU mirror of `M`; disjoint rects within 1 level of N single effects (a
  linear value rounded to half float before its tone map moves a level now and
  then, so byte-identity is not available on this route); `instances` keeps
  each rect's linear window texel for texel against a single-rect effect's
  pass 1b with the flag on.

*C3 built 2026-12-22 (7517080, 3b0c5bb, d2e3713, 895b879, 3f4261c).* As the
note above designed it, with three changes the first build forced:

- **The masks are an expectation, not a ratio.** The designed weights `M = sum
  m_k e_k / sum e_k` scaled the tone-mapped total by LINEAR shares, so a rect
  cut away next to its line (m = 0, e large) still took most of the share and
  dimmed the other rect's light: a black outline along every cut and cutoff
  edge that crossed another glow (the band scene read (9,5,1) where cyan
  (19,108,130) belonged). A corrected ratio, `T(sum m E) * sum m t(e) / sum
  t(m e)`, removed it but dipped across a soft edge (t has an infinite slope at
  0): a dark column at a front fill's edge, 176 -> 108 -> 143. What shipped
  (`batchAdd` in `neon-batch.glsl`, mirrored in `batch-reference`) treats each
  mask as the chance its rect is there and writes the expected tone-mapped
  colour: `sum over subsets A of the partly masked rects of prod m (in A) *
  prod (1 - m) (out of A) * tonemap(sum of the fully-on rects' E + sum over A
  of E)`. One rect gives exactly `m * tonemap(E)`, a rect at 0 leaves the tone
  map, all on gives `tonemap(sum E)`, and it is monotone in every mask, so no
  edge can draw darker than either side. 2^(partly masked rects) tone maps,
  usually one or two.
- **The blit is cells, not one box.** One draw over the box of every lit band
  cost 3.6-4.4x on still frames (profiled by ablation: the blit, its per-pixel
  branches and fetches, not the tone map). The CPU cuts the bands into
  rectangles (`neon-batch-cells.h`, tested in `neon-batch-cells-test.cpp`):
  where no mask meets another rect's light, that rect's ordinary blit reads the
  summed shared buffer T; only the cells where one does run the formula, from
  the linear windows. The two orders (tone map before or after the bilinear
  fetch) differ by up to 2.6 levels at scale 0.35, which `batch-reference`
  allows at unmasked pixels only.
- **A derivative moved past a discard.** The compiler hoisted `fwidth` past a
  `discard` in the new composites and a ring's corner pixel read 4 px, softening
  its cut by up to 78 levels; the batch composites take a one-pixel width.

The frames, over-compositing (left) against the sum (right): a one-sided
orange band crossing a cyan rect, and a rainbow rect with an opaque fill in
front of another.

| over (before C3) | add (C3) |
| ---------------- | -------- |
| ![band, over](../images/neon-batch/c3-band-over.png) | ![band, add](../images/neon-batch/c3-band-add.png) |
| ![front fill, over](../images/neon-batch/c3-front-fill-over.png) | ![front fill, add](../images/neon-batch/c3-front-fill-add.png) |

Gates: one rect byte-identical on all of them (cover max 0, `check`,
`sequence --digest --extras 0` equal to its baseline, `host`, `uniforms`,
`context-loss`, guide figures, ...). Several rects: `batch-reference` (shared
buffer within 2.5 levels of F0's summed reference, frame within 2 of the CPU
mirror, disjoint rects within 1 of single effects, the band notch check - every
pixel the one-sided rect cuts to 0 within 2 of the other rect alone - and a
soft-edge check that each channel stays between its whole-rect in / out
extremes; both fail by 24-173 levels with the earlier formulas planted back);
`partition` with 1000 random multi-rect configs, 0 drawn twice, 0 lit missing;
`instances` compares each rect's linear window to a single effect's pass 1b;
the five two-rect presets and the default `sequence` digests move, as the blend
change means them to. Timing at 2-4 rects, scale 0.5, against the
over-compositing build: still 1.6-1.9x, hue 1.02-1.16x, intensity 1.26-1.4x
(0.088 / 0.245 / 0.161 ms at two rects). Open: more than four drawing rects fall
back to over-compositing (four window samplers); half-float blending is
unverified on the device; the 16-tone-map worst case (four crossing soft
edges) is untimed; where two rings cross, the other rect's line is its
reduced window (C4).

**C4 - the union ring and the new partition.** Section 4.4's predicate scheme.
`partition` is rewritten first and run on random multi-rect configs, then the
ring moves.

*C4 as designed 2026-12-22, after C3.* The paragraph above unions the rings
in one program, which would bind every rect's tables, the same texture-unit wall
C3 met. C3 already partitions the rings by predicate; what is left is the light.
At a pixel inside the rings of rects i and j (i < j, so i's ring draws it),
ring i shades its own `E_i` at full resolution but reads `E_j` from j's
REDUCED window, so j's line is soft for a ring's width at every crossing. C4
gives ring i the full-resolution `E_j` instead:

- **Crossing boxes.** On the CPU, intersect every pair of drawing rects' ring
  annuli (axis-aligned strips, so the intersections are rectangles, usually
  four small squares per crossing pair). For each box, its owner is the lowest
  rect whose ring covers it - the one whose ring draws those pixels.
- **Crossing tiles, offscreen.** In `RenderOffscreen`, for each box and each
  OTHER rect whose ring covers it, that rect's ring shading writes its linear
  `E_k` (the C3 `uLinearOut` form) at full resolution into a tile of one
  crossing atlas (RGBA16F, packed boxes, one sampler). A program object of its
  own (an offscreen target unblended next to the caller's blended one is build
  AB's 93-624x on the AMD driver). Rect k's tile is what its own ring would
  shade there: from its ring field's composite in linear form when its ring
  draws through the field, else from the ring program.
- **The ring reads tiles.** `batchAddWindows` takes a rect's light from its
  tile where a tile covers the pixel, from its window elsewhere; the mask
  expectation is unchanged and gets full-resolution `E_k` in crossings.
- **No skip.** The rings redraw every frame, so the tiles do too; they are
  small (crossing area only). The atlas is a `GLName` wrapper, sized with a
  step so a moving crossing does not reallocate every frame.
- **Gates.** One rect: unchanged, byte-identical. `batch-reference` gains a
  crossing check: crossing pixels of unmasked rects against `tonemap(sum E_k)`
  with each `E_k` from its own single-rect effect's ring at full resolution;
  the line of rect j through rect i's ring must be as sharp as elsewhere
  (measured across the line). `partition` unchanged (the ownership is C3's).

*C4 built 2026-12-23 (dfe1f4c, ef1b8a5).* As designed, with two changes: a
tile belongs to the rect whose light it holds, not to a box's owner (its `E_k`
is the same whichever lower ring reads it), so rect k's tiles are its ring
strips intersected with every lower rect's ring, merged within a strip so they
never overlap (`neon-batch-tiles.h`, CPU-tested; at most `NEON_BATCH_TILES` 48,
four rects' worst case; shelf-packed into one RGBA16F atlas sized in steps of
64 with hysteresis). `neon-batch-tile.frag` and `neon-batch-tile-field.frag`
(programs of their own) draw them in `RenderOffscreen`; the two batched ring
programs read rect k's light from its tile where one covers the pixel (sampler
unit 12, the list in `BatchBlock`), else its window. `NeonBypass::CROSSING_TILES`
turns them off for the gate's control. The crossing reference is each rect's
window at scale 1.0 (pass 1b's exact linear light); an inverted single-rect
buffer read 2.56 levels with tiles off at 1.0, so the error was the
reference's. Crossing pixels on `red-green`, `four` and a thin-line hue scene
at 1.0 / 0.5 / 0.35: within 1.16 levels of the full-resolution sum (bound 2;
29-160 with tiles off below 1.0), a 1 px line across a ring within 2 of its
profile beside it (55-58 off). One rect byte-identical on every gate; the five
two-rect presets and every default `sequence` digest but seq 9 and 14 move
(new baseline `seq-default-c4.log`). Cost at two crossing rects, scale 0.5:
still 0.095 -> 0.137 ms, hue 0.245 -> 0.300, intensity 0.155 -> 0.193 (four:
0.169 -> 0.261 still); a still frame had no offscreen pass before and now draws
the tiles. That was this note's "no skip", and it was wrong: the tiles are an
offscreen atlas, not the caller's target, so they can persist and be keyed like
any pass - the first thing C5 does (built, see C5's note).

| reduced window (C3) | crossing tile (C4) |
| ------------------- | ------------------ |
| ![crossing, C3](../images/neon-batch/c4-crossing-off.png) | ![crossing, C4](../images/neon-batch/c4-crossing-tiles.png) |

Scale 0.35, the `four` scene, magnified: the yellow line's soft stub inside the
green rect's ring is gone.

**C5 - skips over dirty windows.** Per-rect keys on the union passes,
scissored redraw, the `sequence` assertion above, and `NeonBypass` bits for
each new skip.

*C5 built 2026-12-23 (7bc6e5f, fc695d1).* Two skips, both exact (every
`forced` / `exact` / `normal` sequence digest equal to C4's):

- **The crossing tiles are keyed** (`NeonInstance::makeTileKey`, one `PassCache`
  per rect's set of tiles): the atlas stamp, each tile's box and atlas offset,
  the rect centre, the viewport, whether the ring field draws it, the gather's
  stamp and uv map, and either the ring field's layout, stamp, gain and segment
  flag or the ring's whole `makeShadeUniforms` with the LUT, block and coverage
  versions. The atlas is cleared whole only when every tile redraws. Placement
  still depends on the whole tile set (`NeonBatchTiles::Pack` is unchanged), so
  one rect's tiles changing can move, and redraw, another's.
- **The resolve redraws only what moved.** The renderer keeps the summed
  buffer and the shared buffer between frames and records each rect's buffer
  id, version and window. On a miss it takes the old and new window of every
  rect that changed, appeared or left, merges overlapping boxes, and in each
  clears and re-sums EVERY rect's window, then re-tone-maps; with no box
  neither buffer's version moves. Whole on a viewport or grid change, when
  either buffer was written by anything else (the over-composite combine, a
  release, a reallocation, a context loss), and under the `COMBINE` or `CLEAR`
  bypass (`SharedBuffer::BeginUpdate` / `ClearTexels`).

New bits `NeonBypass::TILE_REUSE` and `RESOLVE_WINDOWS`, in `EXACT` and `ALL`.
`sequence` asserts, with extras on: a frame where nothing moved draws no
offscreen pass, tiles included; under a moving rect 1 every resolve draw stays
inside its old and new windows (`PassRecorder` now records the clip
rectangle); a still rect's tiles do not redraw while another rect animates.
All three failed on the C4 code (3 tiles drawn on a held frame; 8 of 8 and 20
of 20 frames) and two planted bugs were caught (115 and 68 failing frames).
Timing, M2 Pro: the crossing stack's still frame at 0.5 is 0.128 -> 0.105 ms
at two rects, 0.261 -> 0.234 at four (CPU 0.112 -> 0.030 and 0.226 -> 0.067);
one rect of four animating, scale 1.0: hue 0.477 -> 0.353, intensity 0.443 ->
0.314. Every rect animating and `--grid 4` are unchanged.

**C6 - the cap, the tools, the docs.** `MAX_NEON_RECTS` to the F0 count (the
block budget allows about 32 rects, the loop does not). `DebugRenderer`'s
per-rect array, `animation-target`, the demo's rect picker. `CLAUDE.md`'s neon
section is rewritten, since most of it describes per-instance passes.
`NeonInstance` either goes or shrinks to the per-rect CPU state (keys,
`LazyBake`s, layouts).

*C6 built 2026-12-23 (a29742a, 2254d36, 1def351).* The owner chose 16
rects and accepted that "the 5th and later rects over-composite instead of
summing". Until then more than four drawing rects sent the WHOLE layer back to
over-compositing, so adding a fifth rect changed how the first four looked. Now
the backmost four drawing rects sum exactly as C3-C5 built it (2-4 rects:
every sequence digest equal to C4's) and each later rect draws the pre-C3 way:
its own tone-mapped buffer, fill, blit and ring, premultiplied over, in rect
order, its cut and cutoffs on its own light. The blit keeps reading the pure
sum; the shared buffer past four is `mWithOver`, the sum with the later
buffers over it (keyed, a held frame draws nothing; not windowed, it redraws
the union on any change; about 4 MiB at 1080p, 16 at 4K). `MAX_NEON_RECTS`
16 sizes the emission atlas (32 rows), the debug renderer's per-rect hue
phases, the field table's resize cap, `render-passes`, `instances --grid`,
`animation-target` and the demo's picker. `NeonInstance` is not shrunk.

Gates: `instances --many-only` at 5, 8 and 16 rects against the four summed
rects in one effect with a single-rect effect per later rect drawn over it:
worst 1 level over 768 frames (its intensity cases bake fields afresh, since a
rect that has just joined the sum has another `LazyBake` history than the
reference, and the tolerance grows by 5e-4 per rect composited over);
`partition` over 5-16 rects (the four's predicate partition, each later rect
tiling its own blit and ring); `shared-buffer` across the 4 -> 5 step and up to
16; `sequence --extras 15`. One rect byte-identical on every gate.

![eight rects: four summed, four over](../images/neon-batch/c6-eight-rects.png)

Eight rects at scale 0.5: red, green, blue and yellow sum (where red's right
edge lies on blue's left the two lines add to violet); magenta, cyan, orange
and white draw over them, so their glow dims the lines below as every rect did
before C3.

GPU texture memory (grid, scale 0.5, MiB, still / hue): 4 rects 20.0 / 20.8 at
1080p, 66.8 / 68.7 at 4K; 8 rects 32.0 / 33.0 and 103.3 / 105.8; 16 rects 49.8
/ 52.5 and 142.0 / 147.4. Timing at 1280x720, M2 Pro, every rect animating,
one effect against N effects in turn: 16 rects still 0.231 / 0.214 ms, hue
2.740 / 2.698, intensity 0.754 / 1.014; one of 16 animating (a summed rect),
hue 0.459 / 0.344, intensity 0.354 / 0.244. Untimed: a case where only a later
rect animates.

*NeonInstance shrunk 2026-12-23 (1d99640..92067ec, 13 commits), the C6 item
left over.* A pure refactor: `NeonRectState` holds one rect's state and its
const queries (the `make*Key` builders, `makeShadeUniforms`), `NeonInstance`
derives from it and keeps the lifecycle, config change, CPU inputs, geometry
and the three frame entry points, and every pass and upload is a free function
in `NeonPasses` taking the state. The state's members are public so the free
functions can reach them - the one trade-off. `neon-instance.h` 2184 -> 459
lines and `neon-instance.cpp` 3762 -> 637, across 18 files none over 655
(`neon-rect-targets.h` 620); `neon-renderer.cpp` is still 1088. Byte-identical:
presets, `sequence --extras 15`, `state-calls`, `render-passes` and
`instances --many-only` equal to captures at 4161c87, every default sequence
digest equal to C4's, cover max 0; timing unchanged.

**C7 - other GPUs.** The AMD 5300M (timer queries are ratios there, about 3.85x
wall clock) and the device: `time --mode still|hue|intensity|lights` at 1, 4
and the F0 count, against the C2 tree.

## 5. Gates

Every existing gate keeps its meaning for ONE rect: `check`, `sequence
--digest` against `seq-default.log`, presets 133/0 (`--legacy-paths`), the
cover set at max 0, `host`, `uniforms`, `context-loss` (each new atlas is a
`GLName` wrapper, so a stale name is forgotten, not deleted), `mirrors`
(`GetGlowInnerReach`, `GetCornerSkip` and the coverage masks per rect).
Several rects:

| gate | C1-C2 | C3-C5 |
| ---- | ----- | ----- |
| `instances` | byte-identical frames and per-rect buffers / slices | disjoint rects byte-identical; overlapping scenes move to `batch-reference` |
| `batch-reference` (new) | - | the summed reference, mask mode (b) checked against its CPU mirror |
| `partition` | per rect, unchanged | the union predicate, random multi-rect configs |
| `shared-buffer` | unchanged | the reduced buffer is the shared buffer; probe readers on multi-rect scenes |
| `sequence` | unchanged | per-rect dirty windows: a still rect's window is not redrawn |

## 6. Decisions for the owner

| | decision | proposed |
| - | -------- | -------- |
| DF1 | which option, after F0 | the smallest that covers the trigger that holds (section 2) |
| DF2 | the rect count to support | the product's number, from F0 |
| DF3 | blend between rects (C3) | **Decided 2026-12-20 (owner): the glows add** - the ideal sum before one tone map, over and screen retired. Seen on F0's pictures: no fog over the back lines, and crossing lines merge into one bright spot rather than one tube passing in front |
| DF4 | masks in overlaps | **Built 2026-12-22:** each mask the chance its rect is there, the expected tone-mapped colour over the partly masked rects (section 4.5, C3's built note), from the rects' linear windows |
| DF5 | fills | keep D7 through positional fill masks; `ALL` stays the backmost rect's |
| DF6 | one-rect frames | byte-identical through every stage |
| DF7 | skip granularity | per-rect dirty windows on the union passes (C5), not a full-union redraw |
| DF8 | stop after C2? | yes, if F0 shows only trigger 1 |

## 7. Risks to measure, not assume

- **`neonShade` reading a struct array** can cost registers and compile time on
  the device. C1 is the measurement, before anything depends on it.
- **The union pass's overlap loop** on a layout of many rects in a row (a grid
  of buttons) where every fragment sees two or three rects: time it at the F0
  count.
- **Atlas sizes:** the coverage atlas is up to 1024 x 128 per rect, so a column
  of 8 slices is 1024 x 1024 (8 MiB RGBA16F); the field atlases follow the
  rects' windows. Check the GLES maximum texture size on the device; past it,
  a second atlas page.
- **Mask mode (b)'s overlap error** where a one-sided rect crosses a two-sided
  one: the case to picture in the spike.
