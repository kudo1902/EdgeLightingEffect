# neon-scale-check

The harness behind
[`docs/pages/neon-resolution-scale-comparison.html`](../../docs/pages/neon-resolution-scale-comparison.html),
and the regression check for `NeonConfig::resolutionScale`. It renders the
neon layer offscreen for twelve fixed scenes at six scales, measures every
reduced scale against the same scene's 1.0 render, and either reports pass /
fail (`check`) or writes the data and images the comparison page shows
(`generate`).

It is a tool, not part of the library or the demos, and it is off in the
default build. It exists because the repo has no test target, and the edge
ring's guarantees - scale 1.0 unchanged, every scale within a couple of levels
of it, a moving line that stays on its edge - had no other check. Twice it
lived only in a session scratch directory and was lost, and the second rebuild
had to recover the scenes from the old page's pixels; see
[`docs/design/neon-resolution-scale-plan.md`](../../docs/design/neon-resolution-scale-plan.md),
decision 4.

## Build

In-tree, against the library this checkout builds:

```bash
cmake -S . -B build -G Ninja -DEDGE_LIGHTING_BUILD_TOOLS=ON
cmake --build build --target neon-scale-check
```

Every mode's source is always compiled: a library symbol a mode needs that was
renamed or moved is a compile error, not a mode that quietly vanishes (I113).

**Comparing two commits.** Build each commit's own tool in a worktree of its own,
then compare what the two wrote (`generate --set cover` and `diff`, `presets
generate` and `presets diff`, the `--digest` modes, `time` in rounds):

```bash
git worktree add /tmp/el-before <commit>
cmake -S /tmp/el-before -B /tmp/el-before/build -G Ninja -DEDGE_LIGHTING_BUILD_TOOLS=ON
cmake --build /tmp/el-before/build -j 4 --target neon-scale-check
```

Why each its own: until 2026-12-25 the tool could also be built standalone against
another checkout's library (`-DEL_ROOT=...`). That took probes of the old headers, a
table of renamed ones, a second version of `tools/common/config-shapes.h` and 60
`#if`s, all of which every header move had to keep in step, and it was
found broken more than once. What it cost to remove: today's checks no longer run against older code. For
a commit from before this tool existed, `f9fcd914` is the last commit whose tool
builds standalone.

## `check`

```bash
./build/tools/neon-scale-check/neon-scale-check check
```

Every image the tool measures is the STEADY frame - the second after the
config is set, each over a fresh clear - because at scale 1.0 the neon draws
the first frame after a config change directly and its hue-invariant field
takes over from the next (I46 in `docs/records/review-findings.md`).

Prints one row per scene and exits 1 if anything is out of bounds (marked `!`):

| what | bound | measured (Apple M2 Pro, the page's machine since 2026-10-06) |
| ---- | ----- | -------------------------------- |
| scale 1.0 against the committed `docs/images/neon-resolution-scale/<scene>_s1000.png` | max 2 | 0 |
| each reduced scale against its own 1.0 render, max error | 3 | 1-2 |
| `small_rect` at 0.25 / 0.125 (20 x 12 buffer texels at 0.125) | 5 / 12 | 3 / 10 |
| the moving hairline's worst centroid error, every scale | 0.1 px | 0.02-0.07 |

The committed images were regenerated on the Apple M2 Pro on 2026-10-06, from
the tree with the hue-invariant field at 1.0 (I46), so the 1.0 column reads 0
there; until then they were an AMD Radeon Pro 5300M's, and the M2 read 2 on
`hairline` and `card_outside` - no headroom left for a 1/255 change at 1.0. A
GPU other than the M2 should expect 1-2 on that column. The hairline's
0.069 px (at 0.35) is the split gather's: the ring reads its colour and
coverage from a grid about 8 px apart rather than 2-4 px apart; re-measure on
the GPU before tightening that bound.

Each bound is the measured value plus one level for GPU-to-GPU variance (the
first version of the page was rendered on an Apple M2 Pro, and its 1.0 images
match this machine's within 1-2 levels). It also passes on Mesa's llvmpipe
software rasteriser, which is how it can run on a Linux box with no GPU: the 1.0
column drifts at most 2 there, and every reduced scale stays inside its bound. Built against the pre-plan library
(`542dad4`) the check fails on 54 values, with the hairline wandering
+/-0.53 px at 0.25 - which is what it is for.

A failure on the 1.0 column means the scale-1.0 output changed. If that
was intended, regenerate the page (below) so the committed images describe it.
A failure on a reduced scale means the scaled path lost quality the edge ring
had; `--images-dir DIR` points the 1.0 comparison elsewhere.

## `partition`

```bash
./build/tools/neon-scale-check/neon-scale-check partition [--configs N] [--seed S]
```

Below scale 1.0 the frame is composited by two passes over areas that must
tile: the blit (pass 2b) draws everything that can be lit outside a ring
around the outline, and the edge ring (pass 2c) draws the ring. Both blend
premultiplied-over, so a pixel drawn by both composites twice (a bright seam)
and a pixel drawn by neither shows the background (a dark crack). `check` sees
that only on its twelve scenes; this tests it across N random configs, 1000 by
default.

Each config draws at a random frame size (an odd one included), with a random
rect size, fractional position (partly off screen too), corner radius and
winding, line, glow reach, glow side, both cutoffs and resolution scale - a
random one in [0.05, 0.99] except that every tenth config is pinned to exactly
0.5 (the default) and the one after it to exactly 1.0, which that range never
hits (I128; 1000 configs had 0 at either, now 100 and 100). The random scale is
still drawn and thrown away on a pinned config, so every other field of every
config is the one a seed always named. The
command watches the frame through `PassRecorder`
([`tools/common/pass-recorder.h`](../common/pass-recorder.h)), replays the
blit's and the ring's own triangles - their vertex arrays and recorded `uMVP`,
through the library's `quad.vert` - additively into a coverage target, and
fails on:

- any pixel covered more than once;
- any uncovered pixel with the ring within two pixels on one side and the blit
  on the other. An uncovered strip with the ring on both sides is legitimate:
  the ring's hole, left undrawn where nothing past an inside cutoff can be lit.

It prints the first five failing configs in full and exits 1. A seed names the
same configs on every platform (the random floats come from `mt19937`'s raw
bits, not `std::uniform_real_distribution`), so a failure reproduces anywhere
with the same `--seed` and `--configs`. It also fails when the ring was never
drawn, since then nothing was tested: a library without the edge ring, or a
shader uniform renamed under `PassRecorder`, which names passes by them.

Measured on the Apple M2 Pro: seeds 1, 2 and 3 pass, 3000 configs and about a
billion covered pixels with no overlap and no gap, about 9 s per 1000 configs.
Against a scratch build that moved the ring's edges by 1 px, it failed 156 of
200 configs both ways (the rest put the moved edge off screen). A ring that
still tiles but is too narrow for the line passes here - that is a quality
failure, and `check` catches it.

What it rests on: the two vertex arrays are emitted from the same floats
(`NeonInputs::SetupRingGeometry`), drawn through one full-res transform `Render` builds for
both, by programs that share `quad.vert`'s `invariant gl_Position`. Every edge
is axis-aligned and the transform has no rotation, so collinear edges agree
exactly even where they meet at T-junctions. Run this after touching any of
those, and on every GPU the scaled path ships to: the last of them is a
property of the rasteriser, which only running on it can confirm.

With two or more rects drawing on half float (C3 of the batch plan) the frame
is split two ways: the CPU cuts the blit into rectangles (`neon-batch-cells.h`:
every pixel in some rect's lit band and in no rect's ring, each once, drawn by
a rect's ordinary blit of the shared buffer where no mask is at play or the rect
is alone, else by `neon-batch-blit.frag`), and each rect's ring keeps, by a
predicate in the shader (`neon-batch.glsl`) on `gl_FragCoord`, its own
annulus less the rings before it. So a second pass of N configs, 2 to
four overlapping random rects (no fill), draws the real frame into
a target with a stencil buffer that counts the draws per pixel
(`PassRecorder::SetStencilCount`), and fails on a pixel drawn twice, or on a
pixel some rect's own single-rect effect leaves lit (alpha above 0) that the
group does not draw. The single effects go through the vertex arrays above, so
the two sides share no predicate. The converse is not required and only
reported: a single ring discards past its cut, where a summed ring still writes
the other rects' light there (0 where there is none). "Lit", not "drawn",
because the outermost column of a single blit's box can be rasterised where the
shader's box test leaves it out, and it is transparent there. It also fails if
no config drew a resolve (nothing summed was tested). Measured, seed 1: 1000
configs, 701 M px, 0 drawn twice, 0 lit missing. Planted defects: the blit not
excluding the rings draws 8.9 M px twice in 50 configs; the blit testing only
rect 0's band leaves 14.7 M lit px missing.

A third pass (a fifth as many configs) takes 5 to `MAX_NEON_RECTS` rects. Past
four the later rects draw over the summed frame by design, each with its own
rect's meshes, so the partition is defined for what is left after taking each
later rect's own single-rect draws from the stencil count: 0 or 1 per pixel (1
on every pixel one of the four lights alone), and never below 0 (a later rect
not drawing where it draws alone).

## `batch-reference`

```bash
./build/tools/neon-scale-check/neon-scale-check batch-reference [--png DIR]
```

Several rects whose glows ADD before one tone map (C3 of the batch plan). Six
scenes of 2 to 4 rects (`red-green`; `band`, a one-sided OUTSIDE rect with a
cutoff crossing a two-sided one; `four`, the `instances` rects; `front-fill`, an
opaque fill on the front rect; `all-inside`, `ALL` behind a one-sided INSIDE
rect; `disjoint`), at scales 1.0, 0.5 and 0.35, still, hue and intensity, 9
frames each. Levels are of 255:

- **shared**: the neon's shared buffer against `tonemap(sum E_i)`, built by
  inverting each rect's own single-rect buffer (`summed-reference.h`, as
  `notch`). Bound 2.5; measured max 2.1, p99 under 0.16 - the inverse amplifies
  the half-float rounding of bright texels.
- **blit** / **ring** (frame pixels outside / inside every ring; rings are
  compared at scale 1.0 only, where a window holds the full-resolution light):
  the frame against a CPU mirror that reads each rect's linear window back and
  recomputes `neon-batch.glsl`'s formula from the config - fills, cuts,
  cutoffs: each rect with a fractional mask `m` is there with probability `m`,
  and the pixel is the expected `tonemap(sum E)` over every such subset. Where
  no mask is at play the blit may instead read the shared buffer (tone-mapped
  before the bilinear fetch rather than after), so either matches there. Bound 2.0; measured max 1.45 (the output dither and the GPU's bilinear
  weights).
- **cut side** (`band` only): every pixel the one-sided, cut-off rect masks to
  0 against the OTHER rect's single effect. Bound 2; measured 1, over 2.6M
  pixels (below scale 1.0 the pixels in both rings are left out). A mask that
  weights `tonemap(sum E)` by each rect's share drew a black notch there and
  fails this by 150 to 170 levels, along with `blit` and `ring`.
- **soft edges** (every pixel where a partly masked rect meets another rect's
  light): the frame lies between the least and the most of the tone maps with
  those rects wholly in or out, channel by channel, so a soft cut or fill edge
  draws no dark rim. Bound 1 on `band` and `front-fill` (measured 0.98, at
  least 100 pixels required), 1.5 on the others (`four` reads 1.2, the frame's
  own distance from the CPU's bilinear sample). Weighting one tone map by a
  ratio of tone maps fails it by 9 to 56 levels.
- **disjoint**: rects whose glows light no common pixel, against the single
  effects drawn in turn. Bound 1; measured 1.

It also checks where edge rings cross (C4): the lowest ring draws there and reads
the other rects from their full-resolution crossing tiles. Three unmasked
scenes (`red-green`; `four`, two bars each way so three rings meet; `thin-hue`,
1 px lines under a rotating hue), at the same three scales:

- **crossing**: every pixel two or more rings cover against
  `tonemap(sum E_k)`, `E_k` being rect k's window in the same scene at scale
  1.0 - its linear light, one texel a pixel, shaded by pass 1b and by none of
  the tile's draws. Bound 2.0; measured at most 1.2 (the output dither), over
  1452 to 66603 pixels a case.
- **sharpness**: a 1 px line crossing another ring (that rect given no light)
  against the same line just outside the ring. Bound 2 levels; measured 1 to 2.

Both have a control: with `NeonBypass::CROSSING_TILES`, which leaves the rings
reading the windows, they must FAIL below scale 1.0 (crossing 29 to 160 levels,
sharpness 55 to 58). At 1.0 a window already holds the full-resolution light.

`--png DIR` writes, per scene, the summed frame and the same rects drawn in turn
(`<scene>-add.png`, `<scene>-over.png`), and per crossing scene below 1.0 the
frame with and without tiles (`<scene>-c4-<scale>.png`, `-off.png`) and 4x crops
of one crossing (`-crop.png`, `-off-crop.png`).

## `shared-buffer`

```bash
./build/tools/neon-scale-check/neon-scale-check shared-buffer [--images DIR]
```

The neon's shared buffer (`SharedBufferId::NEON`, a `SharedBuffer`): with one
rect drawing, that rect's `mScaled`; with two or more, the combined buffer
`NeonRenderer` draws from theirs (below). Ready on every frame that draws the
glow, with the filament in it although the blit never shows it. The command reads it the way an internal
renderer does - probe renderers, one registered after the neon and one moved
before it, each taking the buffer with `SharedBufferRegistry::Find` in its `Render` -
on every scene at every scale, still and with the hue rotating (the clock moved
across each config change, so the field's composite fills the buffer: 66 of
the 72 hue cells; `bounded_band` is too thin a band for the field). It fails
when:

- the probe is handed no ready buffer, or one that is not the whole frame's
  viewport at the scale (`floor(viewport * scale)` texels);
- the probe before the neon sees another image than the one after it - the
  effect runs every layer's offscreen phase before any composites;
- a still frame drawn with nothing changed moves the buffer's version;
- on a scene with no cut, cutoff or fill, the buffer blitted back through its
  viewport carries under 0.9 of the frame's light ON THE LINE (luma above the clear,
  over the pixels within the filament's half-width of the edge);
- the hue variant never reaches the field's composite, or the buffer is ready
  while the neon is off, or not ready once it is on again;
- after a rect that moves and shrinks at one scale, the buffer differs by a
  single texel from the moved rect's drawn on a fresh effect. Both on effects
  whose hue rate never moved: the hue's phase is the rate integrated over the
  clock (`PhaseAccumulator`), so an effect that ran the hue variant holds its
  hue where the rotation stopped, and differs from a fresh one everywhere.

**Several rects** (the second half of the output, when the tool is built
against a library with the rect group). Scenes of two and three overlapping
rects (`0+3`, `9+10`, `1+4+2`: indices into `SCENES`) at scales 1.0, 0.5 and
0.25, still and with every hue rotating, fail when the probe is handed no
ready buffer, when the buffer's light on ANY rect's line (the lowest of them)
is under 0.9 of the frame's, when a still frame moves the version, or when a
still frame draws a combine pass - counted through `PassRecorder`, which files
`neon-combine.frag`'s draws as `Pcombine` (with several rects on half float
those add each rect's linear window into a sum, and one `neon-resolve.frag`
draw, `Presolve`, tone-maps it into the shared buffer - the two are counted
together). Then the rects that draw change on
one effect: one rect, two, one again, rect 0 off with rect 1 on, two again,
both off, an empty group, rect 1 alone again, two once more. Each state must
be ready or not as the rects say (not ready for none drawing), draw no combine
on a held frame, draw one combine per rect, and the resolve, on the frame that changed it
(and none with fewer than two rects), and hold texel for texel what a fresh
effect given the same rects holds - with exactly one rect drawing, that rect
ALONE at index 0 in a fresh effect, which is the buffer a single-rect layer has
always had. The fresh-effect compare is the windowed clear and the
re-registration across a switch: a texel left from the state before shows.
`--images DIR` also writes the multi-rect buffers as `DIR/multi_*.png`.

With two or more rects each instance's own reduced buffer is only a window
of the viewport grid (step 4), so a third part moves rect 1 across the
viewport (a big rect with a thin ring, 900 x 480) in steps of 100 px - on, past and off both ends - and compares the
shared buffer after every step with a fresh effect's: each step moves the
window's origin and, past an edge, its size, so the instance's buffer is
re-laid out and reallocated and its clear has to forget the old window. Each
step must be ready, draw the combine on the change and not on the held frame.

A fourth part removes a rect and adds it back, moved, with NO frame between
the two changes (3 -> 2 -> 3, 2 -> 1 -> 2, 3 -> 1 -> 3), each on an effect of
its own held a frame at the first config, then compares the buffer with a
fresh effect's. Removing a rect destroys its instance and adding it back makes
a new one, whose buffer can land at the freed one's address and reach the same
version after its first draw; the combine's skip key named buffers by address
then, so it matched, drew nothing, and the shared buffer kept the removed rect
where it was - for as long as nothing moved (178196-228066 texels on the three
cases). It names them by `SharedBuffer::GetId` now. No other part reaches this:
every other change draws a frame between.

A fifth part steps one effect back and forth across four drawing rects (4, 5,
4, 8, a later then a summed rect moved, rect 0 of five off, 16, 2, 5, 1, 16),
where the shared buffer is the four's sum with the later rects over it, a
buffer of its own: each step must hold what a fresh effect does and draw no
combine on the held frame.

The last single-rect check above is the windowed clear (`SharedBuffer::BeginWrite`: this write's
window and the last write's). The scenes never reach it - every cell changes
the scale, which reallocates the buffer and clears it whole - and no frame
shows a stale texel, since the blit reads only where the write drew, so
neither `check` nor the `cover` set can catch one. A scratch build that cleared
only this write's window left 2790-218880 stale texels (scales 0.125-1.0, up
to 47/255) and passed everything else; this check fails it at every scale.

The light is measured on the line because the halo and the bloom carry most of
a frame's: a scratch build that never shaded the filament into the buffer
still came back at 0.93-0.995 of the whole frame, and at 0.58-0.89 on the
line: every unmasked scene failed but `overdrive`, whose line the bloom drives
to white either way. With the filament, 0.94-1.24 on the line (1.24 is the
hairline at a low scale, which the sampling floor widens). Measured on the AMD
Radeon Pro 5300M, 2026-10-19: `PASS`, about 18 s. `--images` writes each buffer
over black, top row first, as `DIR/<scene>_<variant>_<scale>.png`.

It does not compare frames. That the filament in the buffer moves no pixel of
the frame rests on the edge ring covering the filament's reach (the blit never
reads a texel it lights), and is checked the way any change that may move
pixels is: `generate --set cover` and `generate --images` from a build before
and after, then `diff A B --max 0` and a byte compare of the page images. Run
it, and that, after touching `filamentLit` in `neon.frag`, `SharedBuffer`, the
shared buffer's `MarkReady` / `MarkNotReady` in `NeonRenderer::RenderOffscreen`,
the glow window (`GetSubWindow`), or the edge ring's width (`GetRingWidth`).

## `clock`

```bash
./build/tools/neon-scale-check/neon-scale-check clock [--frames K] [--dump DIR]
```

The effect's clock at a start time an edge device reaches by running for days:
870400 s (~10.07 days), past 2^19 s, where the float clock the library used to
keep stepped by 1/60 s did not move at all. It fails when:

- `Clock`, set to that time, does not advance by the sum of 600 frame deltas
  of 1/60 s to within a microsecond;
- `GetCyclePhase` at that time does not step by `rate / 60` of a cycle every
  frame, to within 1e-6;
- K frames (default 30) of every layer whose shader reads a phase of time -
  the neon with its hue rotating, the droplets, the lens flare with its rays
  spinning and the debug layer's gradient strip - drawn by an effect whose
  clock starts there differ by more than one level from the same frames drawn
  by an effect starting at 0. This runs for the composite of all four AND for
  each layer on its own (I128): the neon's hue alone satisfied the aggregate
  "must move" check below, so a frozen droplets, flare or debug phase passed
  it. Alone means: `neon hue` with the other layers off; `droplets time` and
  `flare rotation` with the neon off; `debug strip hue` with the neon on (the
  strip needs it) but only the strip's own rows compared - 300 x 28 px at the
  rect's centre, where the neon draws nothing. The start time is a whole number of cycles of
  every phase involved (hue 0.5 rev/s, rays 0.25 rev/s, the droplets'
  `DROPLET_TIME_PERIOD` at speed 1), so the two runs are owed the same frames;
- the last of those frames equals the first (to within a level) in the
  composite or in any one case: that layer stood still. Planted: making
  `DropletsRenderer::advanceDropTime` return a constant leaves the composite at
  99 levels and fails `droplets time` at 0.
- the droplets' time wrap is not seamless. `DROPLET_TIME_PERIOD` claims the
  wrap of `uDropTime` is invisible. The check draws the droplets alone just
  before drop time reaches the period and just after it wraps to 0 (0.0005
  either side, so 0.001 apart in the field's own time, at speeds 1 and 2.5) and
  compares that pair with a pair 0.001 apart elsewhere in the period. It fails
  if the seam pair differs by more than 2 levels more than the ordinary pair, or
  in more than 1.5x + 64 of its pixels. Measured: the ordinary step moves 3121
  px (the drops are sharp and fast) and the seam 2789; with the scroll in
  `droplets.frag` changed from 0.75 to 0.76 the seam moves 11367 px against
  2895 and the check fails. The bound sits between them; a wrap that re-rolled
  the field would differ at every lit px (~9300).

It also prints how far a float accumulator moves over the same 600 frames (0 s
there). On an Apple M2 Pro the late run matches the early one byte for byte
and its first and last frames differ by up to 154 levels; the library before the
double clock fails all three (clock 0 s, frames up to 174 levels off, first
and last frame within 1 level).
`--dump DIR` writes the run from 0 as
`DIR/clock_NNN.png`, for `diff` against another build's - what a change does to
frames at an ordinary uptime.

## `sequence`

```bash
./build/tools/neon-scale-check/neon-scale-check sequence [--sequences N] [--frames F] [--seed S] [--only K] [--extras E] [--isolate] [--digest] [--scripted] [--dump DIR]
```

A differential check of the neon's skips and reuses. `NeonRenderer` keeps
about a dozen keyed caches - the emission table (`makeEmissionKey`), the
glow coverage table's per-piece dirty masks, the offscreen reuse
(`mOffscreen.cache`, a `PassKey`), the gather's held region (`makeGatherKey`,
`AnnulusCovers`), the two fields' `LazyBake` schedules, the windowed clear of
the shared buffer, and the gates in `OnConfigChanged` that decide what to
rebuild - and each is correct only while its key holds every input its pass
reads. `check`, `partition` and `shared-buffer` draw steady frames of fixed
scenes, where no key is ever tested; this mode drives the renderer through
what a host's frame loop does to it.

It runs N seeded random config sequences (16 by default) of F frames (90),
each through effects that differ only in `NeonRenderer::SetBypass`
(`NeonBypass` in `renderer/neon/neon-renderer.h` - a verification hook, not a
config field, with no mirror anywhere else; 0, the default, is the renderer as
shipped):

| run | bypassed | bound against `forced` |
| --- | -------- | ---------------------- |
| `forced` | everything (`NeonBypass::ALL`): every pass every frame, every crossing tile (`TILE_REUSE`), every resolve whole (`RESOLVE_WINDOWS`), every pass 0b piece, every `OnConfigChanged` gate open, the shared buffer cleared whole, no field, the combined shared buffer redrawn on every frame (`NeonBypass::COMBINE`) | - (the reference) |
| `exact` | the reuses documented approximate (`APPROXIMATE`: the gather's held region, both fields) | byte-identical: every frame and every shared-buffer texel |
| `normal` | nothing | 2 levels on any channel of the frame or the shared buffer (I55's held region within 1, a field's composite within 1); 6 on a frame whose intensity moved (I56's gain, up to 6 at bloom 1.5, the generator's ceiling) |

**`--digest`** prints one `DIGEST seq K RUN HASH` line per sequence and run
(`forced`, `exact`, `normal`: FNV-1a 64 over every frame's bytes and every
shared-buffer float's bits, plus its ready flag and size) and a `DIGEST total`
line per run. `sequence` itself compares runs within one build; the digest is
what lets two BUILDS be compared (B6 holds each commit byte-identical to the
one before): run the same arguments on both and
`diff <(grep ^DIGEST a.txt) <(grep ^DIGEST b.txt)`. Same GPU and build type on
both sides; two runs of one build give identical digests.

The random "preserved" event of older versions survives only as its random draws
(the preserved pool is gone since B6c); they are kept so every other event of every
sequence, and every digest taken across the B6 commits, is unchanged.

A sequence starts from a random page scene, viewport, scale, rect, arcs and
segments, and each frame either holds (stretches of 1-6 unchanged frames,
where the skips take over) or steps whatever animations are running - an
arc's length or start, a segment's position and length, intensity, bloom,
glow radius, the rect moving (whole and fractional px) or resizing - and
applies a few random changes: hue on and off, scale, viewport (an odd size
included), layer and `opaqueOnly` toggles, glow side, cutoffs, fill mode and
its cutoffs, colour stops (some below full alpha), transition time, blend
space, arcs and segments added, removed or edited, line
width, filament falloff, corner radius, winding, sample count, LUT size, the
rect jumping to a frame edge. One field per change wherever it can be: a gate
that misses one field is hidden on any frame another field it does read moved
with it. Each frame is drawn by every effect at the same clock (`Update(1/60)`)
over transparent black, and compared with its alpha; each effect's shared
buffer is read by a probe renderer after the neon and compared as floats.

**Several rects.** With `--extras E` (default 3, at most `MAX_NEON_RECTS - 1`; 0 draws
the single-rect sequences exactly as before this option existed) every
sequence also carries up to E extra rects (rects 1.. of `NeonConfig::rects`), moved by a
random process of its own, seeded apart from the first rect's: sequence K
starts with `K mod (E + 1)` of them, and a frame moves ONE of the rects in
most cases - position, size, an arc, intensity, hue, glow, a segment, the glow
side and a cutoff - so frames where only a later rect moved are common while
the first rect holds. It also adds, removes and reorders rects, switches them
on and off (`NeonConfig::enable`), and toggles `OpaqueMode::ALL` on any rect
(honoured only on the backmost enabled one). The same three runs compare the
whole frame and the shared buffer (every rect's, combined). After
the sequences, unless `--only` is given, a fixed **isolation check** runs
through the pass recorder: a rect 0 that is still, under a rect 1 that moves
every frame, must draw none of the offscreen passes (emission, coverage
tables, gather, shading, field bakes) that a renderer holding rect 1 alone
does not - the two effects' per-frame counts of those draws are asserted
equal - and every draw of the sum's resolve must lie inside the box of rect 1's
old and new windows (read off the sum's own window draws; the pass recorder
keeps each draw's viewport cut by its scissor). A control frame where rect 0
moves too must draw more and resolve further, so both are known to see what
they check. A **tile isolation check** follows: rect 1 crosses rect 0 and
holds still, so every crossing tile is its own, and animating rect 0's
intensity and hue (and, with three rects, rect 2's) must draw no tile while
the resolve still runs; animating rect 1 is the control and must draw tiles.
Part of the exit code.

Each failing frame prints the run, the sequence and frame, the worst level and
the pixel count, the frame's events and its config; the exit code is 1 if
`exact` or `normal` failed. Sequence K is seeded `S + K`, so `--only K`
replays it alone. `--isolate` adds `normal` and `exact` again, each with ONE
more skip bypassed, and every failing frame lists which of those pass it: the
skips whose bypass clears the failure. ("Only that skip active" does not work:
the skips depend on each other - the gather's key holds the emission table's
version, the offscreen reuse needs that table current - so a skip alone among
bypassed ones is never reached.) `--dump DIR` writes each failing frame and
`forced`'s, and both shared buffers, as PNG.

Tested against a scratch build with two planted key omissions - `lineWidth`
taken out of `geometryDirty` (the "outer glow dropped at glowRadius 0" bug)
and the rect's centre out of `makeGatherKey` - on the default 16 x 90: `exact`
failed 26 frames, every one cleared by `rebuild`, and `normal` 14 levels off,
cleared by `gather` (and by `emission`, whose bypass moves the gather's key
every frame). On this tree it found V28 and I76 in
[`docs/records/review-findings.md`](../../docs/records/review-findings.md) on the default run,
and with V28's one-line fix applied, V29 in a 100 x 150 run (`exact` failed 1
frame of 15,000; `normal` only on I76). Apple M2 Pro: the default run takes
about 14 s; 100 x 150 with `--isolate` (16 effects per frame) took most of an
hour.

Run it after adding an input to any offscreen pass, after touching a skip key
or a gate in `OnConfigChanged`, or a `LazyBake` schedule. A new skip belongs in
`NeonBypass` - its bypass in the renderer, its name in `sequence.cpp`'s
`BypassName` - or this mode cannot see it. Not covered: the LUTs' own
self-guards (`GradientRingLUT::Show` and the atlases decide for themselves),
and the hysteresis choices (the coverage table's width, the segment table's
direct mode), which depend on history by design and evolve identically in
every run, since all of them see the same sequence. (That history can show:
two valid coverage tables, each within 2 levels of the reference, can differ
by ~3-4 between them, so a frame may depend on the table's history by up to 3
levels - `mirrors` resets the layer between cases for that reason, see below.)

### `--scripted`

Adds 107 hand-written cases (98 below, and the E1 / release cases at the end of this section) to the random sequences, judged the same way
(`forced` against `exact` and `normal`). A random sequence rarely makes the one
move that a particular key must see, so each case holds a config for a stretch
and changes ONE thing, the inputs a `make*Key` function is the only reader of
(D2, 2026-12-15, when the skips became `PassKey`s): a colour fade on a held
config, the hue stopping, a flare moving under a held neon, a rect removed and
added back, the layer off and on, a viewport change and back, a width-only
viewport change with a rect straddling the edge (the gather key's viewport
entry), the intensity moving then stopping, a scale change, a rect moved alone,
a feather alone, the sample count, a segment added and removed, the two field
schedules, cutoff softness alone, `filamentFalloff` alone, and `GLOW_HOLE` /
`CORNER_SKIP` toggled mid-sequence (`Step::shortcutBypass`, on the `normal` run
only). Off by default, so the random digests are unaffected.

What it does and does not prove, from the mutation runs: dropping the whole
shade uniform list plus the mesh stamp from `makeShadeKey` is caught, as is
dropping the emission stamp from the gather key and the gather's viewport
entry; most SINGLE inputs dropped from `makeShadeKey` survive, because another
key term shadows them (the shadows are written beside the keys in
`neon-rect-state.cpp`). The two field keys are guarded loosely: field reuse shows
only in the `normal` run, whose bound is 2 levels, and a stale field stayed
inside it - review finding H1 (the keys first lacked the sample count and the
sample block) could not be shown failing by any case until the `field-rebake`
run below, an exact comparison of a reused field against a fresh bake.

### Skip checks, `field-rebake` and the E1 / release cases (I126)

Three additions close what the pixel comparison above could not see.

**Skips must skip.** A key that always misses draws a correct frame, so no
comparison fails (I47 was a 4.9x to 15x regression of exactly that kind).
`exact` and `normal` are now recorded with `PassRecorder` (readback off, so no
pixel and no digest moves) and every frame is counted by pass. The offscreen
passes counted include the combined buffer's window draws, its resolve and the
crossing tiles:

- *Nothing moved* - the config, viewport and shortcut bypass are those of the
  TWO frames before (`held >= 2`), no drawn rect rotates its hue, and no colour
  cross-fade can still be running - then the frame draws NO offscreen pass
  (P0, P0b/s/f, P1b, P1f, P1c, Pcombine, Presolve, Ptile; P1a too, except on `exact`, whose
  gather skip is bypassed by design). The allowance is one frame: the frame
  after a change is the `LazyBake` settle frame (`Decide` sets `settled`
  there), so the ring field's bake and composite run on `held == 1`. A
  fade is a time input (it re-uploads the gradient ring, which re-bakes the
  emission table every frame) and outlives the config that began it - a
  duration set back to 0 does not end it - so frames up to the longest
  duration (plus 2 frames) after any config that could start one are left out.
  The first version of the check read the config's own duration and tripped on
  that; it was a gap in the check, not a renderer defect.
- *Coverage* - on any frame held one frame or more, hue or not, P0b / P0s /
  P0f draw nothing: the coverage table is a function of the arcs, segments and
  shape, never of time. The frames under a rotating hue are counted apart
  (there the emission table and the gather may redraw).
- *Control and vacuity* - frames where the config CHANGED must draw passes
  (the counter can see draws), and each of the three counts must be above 0
  (checked once the run has 50 frames or more), or the check fails: it cannot
  pass vacuously. The summary prints all three per run.

Mutations (Apple M2 Pro, `sequence --extras 0 --sequences 6`): a per-frame
counter added to `makeShadeKey` - all three comparison runs stay at 0 failures,
the skip checks fail 43 + 43 frames; the coverage dirty masks forced set every
frame - 224 + 224 failures, none on the pixel comparison.

**`field-rebake`: a reused field against a fresh bake.** The field keys
(`makeFieldKey`, `makeRingFieldKey`) decide when a baked field is reused, and a
missing input is a stale field the 2-level bound can hide (finding H1 could not
be shown failing). `NeonBypass::FIELD_REBAKE` (bit 13; no config field, no C
ABI) bakes a field afresh, at this frame's intensity, on every frame the
schedule would composite the field it already holds; unlike `GLOW_FIELD` /
`RING_FIELD` it keeps the composite path, so the frame differs from the shipped
one only if the reused bake was stale. It is in none of `EXACT`, `APPROXIMATE`,
`ALL` or `SHORTCUTS`, so the other runs, their bypass values and their digests
are unchanged. The fourth run, `field-rebake`, is held to `normal` byte for
byte (frame and shared buffer), not to `forced`. Frames where an intensity
moved are skipped: the reused field is composited with gain I / I0 there (I56),
which a fresh bake at I does not equal by design; every other reused field has
gain 1, so the comparison is exact where it applies. Its DIGEST lines are new;
the `forced`, `exact` and `normal` lines are identical to the earlier
baselines.

Mutations: dropping every shade uniform from `makeFieldKey` - `normal`
165 failures, `field-rebake` 47; dropping the light-block versions or the
position - caught by both (they move the frame by tens of levels). The case
the exact mode exists for: dropping the sample count and the sample block from
`appendFieldInputs`, run with `--scripted` - `normal` 0 failures (within 2
levels), `field-rebake` 144 failures at 1 level (the `num-samples-hue` cases).
Dropping the segment attachment or the LUT versions alone changes nothing the
tool can see: other key terms shadow them (the shade uniforms hold the arcs and
segments), as `appendFieldInputs`'s comment says.

**Scripted cases for inputs no sequence drives.** Appended after the other
scripted cases (so only `--scripted` runs them): `Shape::enable` off and on
under a held rect, also under a rotating hue; a rect's `shapeId` rebound to
another shape and back, and the unused shape moved; a dangling `shapeId` and
0; two rects on ONE shape, moved together and disabled together - each at
scales 0.5 and 1.0 on the arcs scene; and `coverage-release-320`: a partly lit
ring bakes the coverage table, 320 held frames of a uniformly lit ring pass
`GLOW_COVER_RELEASE_SECONDS` (5 s at the harness's 1/60 step, 300 frames) so
the table is released, then a partly lit ring reallocates it and re-bakes every
piece. These are judged like every scripted case (`exact` and `field-rebake`
byte for byte, `normal` within its bound) and by the skip checks; the release
was confirmed by a temporary probe in the renderer (one release per effect in
that case). They are consistency cases: a defect that every run shares, such as
the renderer ignoring `Shape::enable` the same way with and without its skips,
is the business of `shapes`, not of this comparison.

## `mirrors`

```bash
./build/tools/neon-scale-check/neon-scale-check mirrors [--only SHORTCUT] [--verbose]
```

The neon's CPU mirrors of shader terms, checked against the shader. Four
functions in `lib/include/renderer/neon/` (`neon-geometry-glow.h` and
`neon-geometry.h`) let the renderer SKIP
work it has proved invisible, and each proof is a hand copy of a shader term:
if the copy drifts, a faint tail of glow is clipped and nothing else notices.
Each has a bit in `NeonBypass::SHORTCUTS` that turns the shortcut off (the bits
are in neither `EXACT`, `APPROXIMATE` nor `ALL`, so `sequence` never sets
them). For a grid of configs chosen to stress it, at scales 1.0, 0.5 and 0.35,
`mirrors` renders the steady frame with the bit clear and set - each case
starting from a released layer, so neither effect carries the other's history -
compares the frame and the neon's shared buffer, and fails past the bound:

| shortcut | what it skips | off means | bound | engaged (moved) | measured |
| -------- | ------------- | --------- | ----- | --------------- | -------- |
| `glow-hole` | the glow quad's interior past `GetGlowInnerReach` | the plain quad | 1 level | 141 / 432 (141) | 1 level, 70932 px at most in a frame |
| `corner-skip` | a corner arc past `GetCornerSkip` (`uCornerSkip`) | skip distance 1e6 | 1 level | 576 / 576 (174) | 1 level, 9862 px |
| `perimeter-unread` | the filament's walk over the pieces (`uPerimeterUnread`) | always walk | 1 level, 32 px a frame | 164 / 324 (113) | 1 level, 11 px at most (138 over the grid); buffer 1 half-float ulp |
| `glow-cover-unread` | baking and reading the coverage table (`uUniformCover`) | always bake and read | 1 level | 164 / 324 (164) | 1 level, 3825 px |
| `piece-spans` | whole-table re-bake (`GetGlowCoverPieceSpans`, the dirty masks) | `NeonBypass::GLOW_COVER` | 0 (byte for byte) | 1200 / 1230 frames with a partial mask | 0 |

(Apple M2 Pro. The grids: the hole's is 432 cases of rects 900 x 500 to
1600 x 900, sharp to circular corners, glow 1-8, bloom to 1.5, intensity 3,
bright arcs, summed segments, one-sided glow, a cutoff; the corner skip's 576
of small to large rects, radius 8 to a circle, glow 3-80, bloom to 1.5; the
uniform-ring grid's 324 of three sizes, three radii, glow 2-60, line 1-12, with
four of eight variants that must NOT engage; all at scales 1.0, 0.5, 0.35.)

**A shortcut that never engages tests nothing**, so each row also records
whether the shortcut ENGAGES, per case, computed on the CPU from the very
functions the renderer calls (`GetGlowInnerReach` below the sentinel and a hole
of positive extent on both axes, `GetCornerSkip` below the sentinel,
`IsPerimeterUnread`, `IsGlowCoverUnread`). `engaged` is those cases out of all, and in
brackets how many of them moved a pixel. A shortcut fails if fewer than a
quarter of its cases engage (a predicate refactored to always-false), and for
the hole and the corner skip also if NO engaged case moved a pixel: the CPU
count alone cannot show that the renderer still takes the shortcut, a moved
pixel can. `piece-spans` fails if no sweep frame had a dirty mask smaller than
every piece. `--only` takes one of the five names; anything else exits 2.

The 1-level bounds for the hole and the corner skip are the docs' own: each
drops light under half an 8-bit level before the tone map and the rounding, so
a pixel on a rounding boundary moves by one. `perimeter-unread` was documented
byte-identical (I45) and is not: dropping the filament's walk drops its float
arithmetic, and a handful of pixels land on the other side of a rounding
boundary - 11 at most in one frame here, 138 over 324 cases of ~920k pixels -
and the half-float shared buffer shows one ulp (4.9e-4 near 1.0). Its cap of
32 px a frame is about three times the largest count measured: headroom for
another GPU's rounding, far under the thousands of pixels a real fault moves
(a threshold drifted to 0.99 moves 1086 in one frame). `glow-cover-unread` is
within the table's own encoding error for a uniform ring.

Do not drop the per-case reset (the layer is switched off for a frame before
each case, which releases the table): a coverage table kept from the previous
config keeps its width, which the two-step hysteresis leaves off the width a
fresh table would get, and two valid tables - each within 2 levels of the
reference - can differ by ~3-4 between them. Measured: the plain and the
`GLOW_COVER_UNREAD` effect drawn through the same case list WITHOUT the reset
differed by 3 levels over 5256 px on a 1100 x 600 circular rect at scale 0.5 (a
partial arc, so the shortcut was not even engaged) - the history, not the
shortcut. The same holds of any frame, which may depend on its table's history
by up to 3 levels (`docs/design/neon-glow-cover-resolution-plan.md`, section 3.4).

`piece-spans` holds the dirty-piece masks to a full re-bake over swept lights:
an arc's end, then its start, sweeping the whole ring across every corner, a
travelling arc, a segment whose bell crosses every piece boundary, and an arc
and a segment together, on a sharp, a rounded and a circular rect at scales 1.0
and 0.5. It is the `sequence` check's `glow-cover` bit, aimed.

Run it after touching a halo or bloom term, `GlowBoundTerms`, the corner skip,
the coverage table's read or the perimeter walk. The bits act where the
geometry is built and the uniforms uploaded, so they are set before the first
config.

### How much drift it catches

Measured by planting a drift in the mirror (a temporary environment-variable
factor in the library, reverted; frame / buffer worst level, the bound is 1):

| plant | 0.99 | 0.9 | 0.75 | 0.5 |
| ----- | ---- | --- | ---- | --- |
| `GetGlowInnerReach` x f | 1 / 1 (pass) | 2 / 3 FAIL | 24 / 24 FAIL | 103 / 249 FAIL |
| `GetCornerSkip` x f | 1 / 1 (pass) | 1 / 1 (pass) | 4 / 4 FAIL | 32 / 32 FAIL |
| `GetGlowEmissionBound` x f | pass | pass | pass | pass |

(The emission row is from the first, larger-glow hole grid; the 0.5 plant
changed nothing there and the bound has not been re-measured since.) The hole
is caught from about 10% short, the corner skip from about 25%. A 1% drift is
NOT caught by the bound, and cannot be: the mirrors are built with margin (the
bound is "under half a level", the hole sits at a loose upper bound, and a
skipped region's light falls off steeply), so 1% of a distance moves a few
thousand pixels by one level - exactly what the bound already allows - and the
level of the worst pixel does not move until the clipped region reaches the
tail's steep part. The pixel count does move (the hole's total over the grid:
2.14M clean, 2.21M at 0.99, 3.01M at 0.9), a usable signal on one GPU but not
a gate: it depends on the GPU's rounding. The predicates are caught at the
threshold, not the last decimal: `IsGlowCoverUnread` / `IsPerimeterUnread`
drifting from "length >= 1 - 5e-7" to 0.99 fails at 101 and 114 levels (the
grid's near-full arcs are 0.995); 0.999 passes. A predicate broken outright
fails the engaged-share guard (0 of 324 engage), and a renderer that stops
taking the hole or the corner skip fails "no engaged case moved a pixel" (both
planted and confirmed). A 1%-drift-fails target needs a tighter bound than the
shortcut's own rounding allows.

## `instances`

```bash
./build/tools/neon-scale-check/neon-scale-check instances [--variants V] [--frames F] [--recovery-only] [--many-only] [--bypass MASK] [--time] [--time-only] [--one-rect] [--dither] [--memory] [--grid N] [--dump DIR]
```

The several-rects neon (rects 1.. of `NeonConfig::rects`) against N separate renderers.
For 2, 3 and 4 overlapping rects of varied sizes, colours, arcs, segments,
one-sided glows, cutoffs and fills (the opaque `ALL` on the back rect; `ALL`
on a rect that is not the back one, which must draw as `NONE`), at scales 1.0,
0.5 and 0.35, still, with every hue rotating and with every intensity pulsing
(so each rect's fields bake and settle), and with rect 1 switched off for four
frames (and, in a third of the variants, rect 0 for two, so the rect behind
it inherits `ALL`), it draws F frames (16) of ONE effect holding all the
rects, and of N effects holding one rect each, drawn in turn onto the same
target. While ONE rect draws the two are compared byte for byte, or the exit
code is 1; while two or more draw, their glows add before one tone map (C3 of
the batch plan), so the frame is deliberately no longer the single effects
drawn in turn and is not compared - `batch-reference` judges it. 216 cases and 3456 frames
at the default 6 variants (about 100 s on an Apple M2 Pro). The single-rect
effects see the layer's scale (the first rect's) and the `ALL` rule as the
several-rect renderer applies them.

With two or more rects each instance keeps only a window of the reduced grid
(step 4 of the multi-rect plan) holding its emission BEFORE the tone map, so
the check looks one pass earlier: every case records, through `PassRecorder`
(reading back pass 1b and 1c only), each rect's reduced buffer as its last
pass 1b or 1c left it, on both sides, and compares them texel for texel through
the window's origin - with every texel of the single-rect buffer outside the
window 0, or the window clipped the glow. A graded buffer (one rect drawing)
must match bit for bit, but for at most two steps of the buffer's format. A
linear one is tone-mapped on the CPU first and must be within 2e-3 relative
plus 1e-5 of the single's: two half-float roundings, never bitwise. Rects are
matched to their draws by `uRectSize`, which differs between a case's rects.

Every case also reads the neon's shared buffer: with one rect drawing against
that rect's single-rect buffer, with more against the recorded linear windows
summed on the CPU and tone-mapped. The resolve draws in the buffer's
half-float format, so this one is compared with a tolerance - 4e-3 relative
plus 1e-5, a few half-float roundings of the blend, not a loosened byte
compare - and a readiness mismatch (a rect off on one side only) fails it. The
largest error is printed as a share of the tolerance.

The cases move rects too (`move`, beside `still`, `hue` and `intensity`):
every rect slides across the 1280 x 720 viewport in 110 px steps, partly off
screen at both ends, so each instance's own buffer - a window of the viewport
grid once two or more rects draw - is re-placed, resized against the edge and
reallocated while the frames are compared; the on / off schedule of every case
moves between one rect and several. `--memory` replaces the comparison with
the neon's live textures (size and format per texture, `MEMTEX id WxH format
bytes`, whose ids join the library's `Framebuffer[NAME] sized to` log lines
for names) and their total for 1-4 rects at 1080p and 4K, scale 0.5, still and
under a rotating hue.

`--bypass MASK` sets `NeonRenderer::SetBypass` on every effect, to tell a
difference in the rects from one in the skips (the first build of this mode
failed on intensity-pulsing rects in the `RING_FIELD` bit only: a first-frame
decision read from the shared programs; see the implementation document).
`--time` appends the cost table: one effect holding N rects against N effects
drawn in turn, still / hue / intensity, at both scales, with the CPU time of
the calls before `glFinish`. `--one-rect` (with `--time` or `--time-only`)
animates rect 1 alone and holds the others, from two rects up: the case the
per-rect skips and the windowed resolve serve. `--dither` measures plan section 8's correlated
output dither: the noise variance of the glow's dark tail for one rect, two
coincident rects, and one rect at twice the intensity. `--dump DIR` writes a failing frame from each
side.

`--grid N` (with `--time`, `--time-only` or `--memory`; refused otherwise, and
above `MAX_NEON_RECTS`, 16, with a message naming it) replaces
the case layout with 1 to N "cards" in a grid that fits 1280 x 720 (scaled up
for the `--memory` viewports as the case layout is): each card a different
scene of the page, so the hues differ, a little smaller than its cell so
neighbours' glows overlap, no fills. The timing table is then 1 to N rects at
scale 0.5 only; `--memory` prints its usual `MEMCASE` lines and, after them, a
table of the total MiB per count at 1080p and 4K, still and hue. Without
`--grid` every output is as before.

**After a change or a failure.** The mode starts with a few cases of its own
(`--recovery-only` runs just these, in a second or two). A host may drive a
`NeonRenderer` itself and change its config between `RenderOffscreen` and
`Render`: the frame must be the new config's, against a renderer that never
held the old one, within the 1 level a baked field may differ from the first
frame's direct shading. Before I132 the summed frame kept pointers to the rects
the change had removed, and this section crashed. The other cases refuse half float
through `SharedBuffer::SetFormatRefuser`: once, for the sum's buffer alone, where
that same frame must be the rects composited over each other (each one's own
effect drawn in turn) and the glows must add again at a new viewport size and
with a third rect; and always, as a driver without half float, where no frame
may lack the glow. A static rect added after 60 frames with no rect at all must be the
one a fresh effect draws (V47). The refusal cases first check that the added and the over-composited frame
differ, or they would prove nothing.

**More than four rects.** After the 2-4 rect cases, `instances` runs 5, 8 and
16 overlapping rects (scales 0.5 and 0.35, the four motions, two variants;
`--many-only` runs just these). The reference is one effect holding the four
summed rects (the later ones switched off, indices kept) with a single-rect
effect per later rect drawn over it, for the frame (at most 1 level: a later
rect's blit reads a window of the reduced grid, the single's the whole grid)
and for the shared buffer (composited on the CPU, within BufferError's
tolerance plus 5e-4 relative per rect composited, for the half-float rounding
of each blend). The intensity cases bake their fields afresh
(`NeonBypass::FIELD_REBAKE`) in every effect: a rect that has just moved into
the sum has another bake history than the reference's, and the intensity gain
is an approximation of up to 2 levels. Measured (Apple M2 Pro): 1 level,
shared buffer 0.94 of the tolerance.

## `notch`

```
neon-scale-check notch [--dump DIR] [--frames F]
```

Phase F0 of `docs/design/neon-batch-plan.md`: how far the shipped blend of two
overlapping glows (premultiplied OVER in z-order) is from the ideal, the two
emissions summed BEFORE the one tone map. It measures in the neon's shared
buffer (`SharedBufferId::NEON`: viewport-wide at the scale, RGBA16F,
premultiplied, tone-mapped, undithered, no one-sided cut, no cutoffs, no fill),
where pass 1b's write is `neonToneMap(E)` and nothing multiplies the colour
after it (`neon.frag` applies the cut and cutoffs only when `uBlitOwnsCut` is 0;
the alpha is the peak channel). The inverse of a texel `c` is
`m = max(c)^(1/GAMMA_EXPONENT)`, `peak = SHOULDER m / (1 - m)`,
`E = c^(1/GAMMA_EXPONENT) (peak + SHOULDER)`, constants from `neon-tuning.h`
(`m` held below 0.9999 and the texel counted, if a half float rounded up to 1).

Per scene it renders each rect alone (the machinery of `instances`, shared in
`instances-common.h`) and computes in double, per texel, `over` (the combine,
back to front), `screen` (`1 - prod(1 - A_i)` per channel, alpha included) and
`ideal` (`neonToneMap(sum of the inverses)`, alpha its peak channel), and also
reads the multi-rect effect's own shared buffer, which since C3 is the ideal:
it must be within 2.5 levels of it (`batch-reference`'s bound). `over` is what
the library did before. Scenes, two rects in a plus (a wide
short one and a tall narrow one, glow radius 20, 1280 x 720, scale 0.5, no
fill, a full arc): `same-hue`, `red-green`, `rainbow` (the default gradient,
hue rotating at 0.5 and -0.3 turn/s, `--frames` samples, default 4, over the
2 s turn of the faster one) and `band` (a one-sided OUTSIDE glow with an
outside cutoff on one rect, two solid hues). The glow fills the buffer, so
"lit by two" at one level is every texel; a second row per frame counts only
texels where both alphas exceed 0.1.

Per row: the texel count, the max and the 99th percentile of
`|over - ideal|` and `|screen - ideal|` in 8-bit levels (the larger of the
three colour channels), the largest amount by which `over` is darker than
`ideal` (levels, its texel with the top row 0, channel, the two values), and
the per-channel maxima of `|over - ideal|` (r g b a). `--dump DIR` writes
`<scene>_fNN_over.png`, `_ideal.png`, `_screen.png` (rgb as stored, over black)
and `_diff.png` (`|over - ideal|` x 8). The one-sided cut and the cutoffs are
not in the shared buffer, so the `band` row is the buffer's numbers; the frame's
blit would cut them.

The mode passes when its reference validates (exit non-zero otherwise, and no
notch numbers are printed); the notch numbers are evidence and are not judged.
The gate: a round trip `ToneMap(Inverse(c))` over a 21^3 grid of colours
(< 1e-9), then two coincident identical rects summed through the reference
against ONE rect at 2x intensity rendered by the library (scenes `default`,
`soft_wash`, `overdrive`, bloom off), within 4 half-float steps relative plus a
quarter of an 8-bit level absolute. Bloom is off because the glow's reach is
`glowRadius * (1 + bloomStrength * intensity)`, so with a bloom 2x intensity is
not twice the emission (3.3 levels off on `overdrive`); the quarter level is
because even without one the library's emission is not exactly linear in the
intensity in the dark tail (up to 0.17 levels measured, texels under ~40
levels). Under a wrong gamma or shoulder in the inverse the gate fails by
7 and 4.7 levels.

## `animation-target`

```bash
./build/tools/neon-scale-check/neon-scale-check animation-target [--verbose]
```

The animations' neon target (`Animation::SetNeonTarget`, step 5 of the
multi-rect plan). CPU only: no GL context, no renderer. A `Config` of three
rects with different intensities, glow radii, one segment and one arc each is
driven through `Animation::Apply` and the check says which rects changed: an
`IntensityPulse` and a `FieldBoundAnimation` (scalar, segment and arc
bindings) targeted at 0, 1 and 2 each write that rect and no other; a target
past the count, a negative one and an empty group write nothing; a RESTORE end
action writes its baseline back into the targeted rect only; an
`AnimationGroup` forwards `SetNeonTarget` to the children it holds and a child
added later keeps its own; `Config::GetNeonRect` returns `nullptr` past the
group. Exit code is non-zero on any failed assertion. It creates no window and
no context, so with the tools built (`-DEDGE_LIGHTING_BUILD_TOOLS=ON`) it is
also a ctest test, `animation-target` (I128), and runs beside the unit tests. Planted defect: make
`IntensityPulse::ApplyAt` read `GetNeonRect(0)` and 6 assertions fail.

## `shapes`

```bash
./build/tools/neon-scale-check/neon-scale-check shapes [--verbose]
```

E1's shapes (`Config::shapes`), through the renderers. A shape owns the outline
and the one-sided cut; the neon rects, the droplets, the lens flare, the debug
box and (opt in) the spotlight clip follow one by id. Each case renders two
configs that must draw the SAME frame, byte for byte: a dangling id (neon rect,
droplets, flare, clip) against the first shape; a flare and droplets following
a shape no rect uses against the same geometry on the first shape; two rects
sharing one shape against two rects on copies of it; a disabled shape against
the layers that follow it switched off, with a clip that follows it unaffected
(it must stay); and a clip following a shape against the same area set by hand,
and then, on ONE effect, the shape moved with nothing else changed against a
fresh effect at the new place (the strips must rebuild). Each case also guards
against passing vacuously: the two frames it compares must differ from a frame
where the thing was left out. Exit code is non-zero on any mismatch. Needs a GL
context and a library with shapes. The CPU side of the same rules (id
resolution, erase and shrink repointing, accessors) is `tests/shapes-test.cpp`
and `animation-target`'s shape case; the rule that no source outside the neon
reads neon config is ctest `neon-isolation` (`tools/check-neon-isolation.py`,
plus `--self-test`).

## `wrap`

```bash
./build/tools/neon-scale-check/neon-scale-check wrap
```

Every position on the perimeter is cyclic, so a light moved by whole laps must draw
the same frame. Six cases (an arc, one over the origin, the same with its own stops,
two abutting arcs, a segment, the base ring's colour stops), each -3 to +5 laps away
at scales 1.0 and 0.5, against the light in range: within 2 levels (1 measured on an
Apple M2 Pro, float rounding). Each case also fails if a quarter lap changes nothing.
Before V42 and V43 it failed 58 times, by up to 244 levels; nothing else here moves a
light outside one lap. Exit code is non-zero on any failure.

## `presets`

```bash
./build/tools/neon-scale-check/neon-scale-check presets generate DIR [--only SUBSTRING]
./build/tools/neon-scale-check/neon-scale-check presets diff DIR_A DIR_B [--ignore SUBSTRING]...
```

The gate B5 of `docs/design/architecture-redesign-plan.md` (animations over
the field table) is held to: every preset, and every way the library composes
animations today, must produce the same frames after the rebuild. `generate`
runs the cases of `src/presets-cases.cpp` - every recipe of
`animation-recipes.h` (the 17 classes of the deleted `neon-animations.h`, default and non-default), every preset of
`demo/src/animation-presets.h` (the demo-only `EdgeExpand` is copied into the
tool), `FieldBoundAnimation` bindings (scalar, segment, arc, colour stop,
segment by id, spotlight, two bindings phase-locked), an
`AnimationGroup`, composition as the library does it (two animations on one
field - later attached wins - and on different fields), every end action
(LOOP stopped mid-run, ONE_SHOT completing, including RESTORE of structural
presets), Pause / resume, `SetElapsed` / `SetProgress` seeks, speed 0 / 0.5 /
2, a mid-flight `SetDuration`, late `Play`, `Detach`, an irregular dt
sequence, neon targets 0, 1, past the group and negative with two rects, and
the structural presets (`SegmentTravel` growing `segmentBoosts`,
`OutlineTracer` / `OutlineCollapse` / `ArcWipe` / `EdgeExpand` pushing arcs)
started from configs with fewer and with more elements than they need. Each
case attaches its animations to a fresh effect (neon, lens flare and
spotlight layers), runs 120 frames, and writes `DIR/<case>.txt`. Per frame:

- the ACTIVE config, every leaf of every element walked from the field table
  (`GetFieldDescriptors`, `GetCollectionInfo`) as exact float bits in hex with
  the decimal beside it, and every collection's size - in full for frame 0, as
  a delta from the previous frame after that (`key = value`, `-key` for a key
  that is gone);
- an FNV-1a 64 hash of the frame at 480 x 270, neon scale 0.5, read back
  through `CaptureUtil`.

The config dump is the primary signal: exact and independent of the GPU. The
hash only compares between runs on the same GPU and driver. `diff` exits
non-zero on any difference and names the case, the frame and the first
differing field path (`DIFF case: frame 17, config: A "..." vs B "..."`) or
`frame hash`. How B5 uses it: B5a captured the baseline from the library
before B5; B5c swaps each subclass for its recipe in the `Make*` factories at
the top of `presets-cases.cpp` (one place per construction) and runs `generate`
into a second directory and `diff`; the recipe is byte-identical or it does
not ship. A case that cannot match on purpose (a documented change in how
animations compose) is changed in the table in the same commit, with the
reason.
**Baselines.** `b5-base` (from the library before B5, 119 cases) is the
pre-B5 truth. B5b added two cases that exist only with `Bind`, so they have no
pre-B5 baseline: `endaction.field.restore_after_arcwipe` (an `ArcWipe` attached
first, then a field-bound RESTORE binding arc 0's length, run past its stop) and
`endaction.field.restore_arc_appended` (a field-bound RESTORE on arc 0 while the
host appends an arc mid-run through `SetConfig`). They record the RESTORE
semantics B5b introduced on purpose (one saved float per OVERRIDE binding, not a
whole-vector snapshot). The baseline for B5c is therefore `b5b-base` (the 119 old
cases, identical to `b5-base`, plus these two); `presets diff b5-base b5b-base`
shows exactly those two as only in B. **Regenerate and compare with the same
build type as the baseline**: the frame hashes depend on it (a Release build
differs in 5 `target.*` hashes with identical configs); the config dump does
not.

B5c added 12 more cases that have no pre-B5 baseline: the eleven reviewer `rv.*`
cases (`presets-cases-restore.cpp`: a base that moves under a RESTORE preset, so
the whole-collection snapshot is observable) and `compose.group.add_multiply`
(a group holding an ADD / MULTIPLY child beside an OVERRIDE). **The current
baseline is `b5c-base`** (the 121 `b5b-base` cases, identical, plus those 12);
`presets diff b5b-base b5c-base` shows exactly those as only in B. Regenerate
it, not `b5b-base`, before the next change.

**`presets diff A B --legacy-paths`** (E1) holds a post-E1 run to a baseline
generated BEFORE shapes existed. The old
dumps have `neon.rects[].geometry.*` and `neon.rects[].glowSide*`; the new ones
have `shapes[].*`. The flag rewrites the OLD dump's keys onto `shapes[]` (rect
i on shape i) and compares each frame's config lines as a sorted set, since the
rewrite reorders them. The keys only the new build has (`shapes[].id`,
`shapes[].enable`, `#shapes`, `neon.rects[].shapeId`, `.followShape`,
`debug.shape`, `debug.rect`, `clipFollowsShape`, `clipShape`) are not dropped
unseen: each must hold the value a scene that never heard of shapes gets, so a
binding, a default or an erase that moved a shape reference still shows.
Frame hashes are always compared and never rewritten, so a frame that moved is
a failure, not a path difference. E1 held 133 cases at 0 differences this way.

**`presets diff A B --ignore SUBSTRING`** (repeatable) drops config-dump lines
whose text contains the substring (a leaf, its `-` removal and `#collection` size
lines) before comparing; frame hashes are always compared. B6 uses it
(`--ignore .id`; `--ignore preservedSegmentBoosts` only against a pre-B6c baseline) to hold a commit to the
previous baseline when a new leaf appears or a collection goes away.

**I93 (2026-12-08) moved ten of these cases on purpose.** A stopped RESTORE
animation under the effect (an overlay rebuilt from the base every frame) now
writes nothing, so the base and the host's edits show through where the old code
rewrote the capture-time snapshot every frame; applied standalone it restores
once per stop. The ten: `endaction.field.restore_after_arcwipe` (the RESTORE no
longer overwrites the still-running ArcWipe) and the nine `rv.*.restore` cases
(each now shows the host-edited base). Every other case, the `endaction.*.restore`
ones with an unmoved base included, is identical. The baseline after I93 is
`i93-after`, generated into the session scratchpad (a Debug build,
`/private/tmp/claude-501/s/198896304316/scratchpad/i93-after`); it is not
committed, so regenerate it from the commit that fixed I93 before comparing.

**Re-recorded 2026-12-25.** The working baseline is `gate-baselines/presets` in the
Release build directory (133 cases, not committed), compared without
`--legacy-paths`. The one it replaces, from before E1, is kept beside it as
`presets-pre-e1`. Five frame hashes moved between them, `target.mixed`, `.negative`,
`.past_group`, `.rect0` and `.rect1`, the cases that draw several rects, and no config
did. Two commits moved them, both on purpose: `3b0c5bb8` (overlapping glows add before
one tone map) and `dfe1f4cf` (crossing rings at full resolution). Checked by building
each commit's own tool: 0 differences just before the first, and 0 between the second
and today.

Self-test: planting a 1-ulp change in `IntensityPulse`'s amplitude makes
`diff` name `lib.IntensityPulse.default`, the frame and
`neon.rects[].intensity[0,0,0]`.

## `host`

```bash
./build/tools/neon-scale-check/neon-scale-check host [--only CASE] [--dump DIR] [--verbose]
```

The effect drawn into a SUB-RECTANGLE of a larger target - what a host does
when it puts the effect in a panel of its window - through
`EdgeLightingEffect::Render(fbo, origin, size)`, against the same frames drawn
at origin 0 into a frame-sized target.

Per case (a layer set and config; `neon-s1.0` / `0.5` / `0.25` under a rotating
hue, `neon-edge`, `neon-cut`, `fill-all`, `fill-cutoff`, `rects2` with the
combine pass, `ring-pass` (the ring field bypassed, so the plain ring pass draws)
and `ring-translucent`, `neon-overrun` and `droplets-overrun` (larger than the
frame), `wireframe-boundary`, `droplets`, `flare-s1.0` / `0.5`, `spot-s1.0` / `0.5`, `debug`,
`all-layers`) and per mode - an aligned origin (128,64), an odd one (173,91),
the origin alternating between the two every frame, and the odd origin under a
host scissor - on a 1580 x 920 target prefilled with a position hash:

- **A** the region equals the origin-0 reference BYTE FOR BYTE, all four
  channels (under the scissor: inside its box; the rest of the region keeps
  the prefill);
- **B** every pixel outside the region, the 1 px ring round it included, equals
  the prefill - a draw the viewport failed to clip, or an offscreen pass that
  left the wrong viewport behind, shows here;
- **C** the framebuffer and the viewport after the frame are the ones asked for;
- **D** a `ContextProbe` renderer before and after the layers is handed the
  context the host passed (origin, size, target, step, the clock's time), finds
  the target bound and the viewport set on entry to both phases, and sees zero
  target fields in `Update`;
- the neon's shared buffer, read by a tap renderer, equals the reference's.

The tolerance: an ALIGNED origin must match exactly everywhere, which is where
a missed origin subtraction shows. At the ODD origin seven cases (`neon-cut`,
`ring-pass`, `ring-translucent`, `flare-s0.5`, `spot-s1.0`, `spot-s0.5`, `all-layers`) may differ by one level
inside the region: they draw through an interpolated uv (a scaled blit, the
spotlight's lamp-local strip coordinates) and the GPU interpolates in window
coordinates, where the rounding depends on the origin's parity. Nothing outside
the region is ever tolerant. Each case's `oddTolerance` is in `host.cpp`.

### Host GL state (the D4 cases)

Four scenes (`all-layers` at 1.0 and 0.5, the opaque fill at 0.5, two rects at
0.5) are drawn with the host's fixed-function state set to something hostile
before `Render`, one kind per case: `blend-on-bad` and `blend-off-bad-func`
(blend `ZERO, ONE` with `GL_MAX`), `mask-no-alpha`, `mask-no-red`, `cull-all`,
`cull-clockwise`, `depth-never` and `stencil-never` (the target has a
depth / stencil renderbuffer, so both really reject), `scissor-tiny`, and
`everything` / `everything-scissored`. Each frame must equal the default-state
frame byte for byte (clipped to the box where the host has a scissor: the
host's scissor is an input), and every field the effect captures must read
back exactly as the host set it after `Render`. The same kinds run again with
`SetRestoreHostState(false)` (`-norestore`: the frame still right, nothing
given back). `custom-renderer` puts a host renderer between the built-ins that
vandalises the state and records what it is handed: the layers after it must
draw as without it, and it must be handed the host's state on entry to both
phases. `direct-neon`, `direct-lens-flare`, `direct-spotlight` and
`direct-droplets` drive one renderer with no effect under
`blend-on-bad-scissored`: the frame must equal the same renderer under an
effect, and the host's state must come back. Before D4 every one of these
cases failed (81 FAIL lines on the parent, `9c3ed7b`).

The `left ...` cases cover what a host can leave that is no draw's state: a
nearest-filter sampler object on units 0 to 15, a 64-byte buffer on the unpack or
the pack binding, and a row length, an alignment of 8 or skips in either
direction. Each is set before the effect is built and stays set to the readback,
over two frames whose colours differ, so every allocation, both upload paths,
every sampled texture and `CaptureUtil` run under it. The frame must equal the
one drawn with nothing left, and the transfer state must read back as it was set.
A sampler object is not given back (`SetRestoreHostState` says so), so that is
not checked.

### Where `gl_FragCoord` is read (the C1 note)

A shader that draws the caller's target reads window coordinates, which a host
origin shifts, so each subtracts `uViewportOrigin` (the effect's (0,0) in the
target; the renderers feed `FrameContext::viewportOrigin`):

| reader | what it does with the position |
| ------ | ------------------------------ |
| `neon-fill.frag` | the opaque fill's SDF against the rect centre |
| `neon-blit.frag` | the one-sided cut and cutoffs against the rect centre |
| `neon-grade.glsl` `neonDither` | the output noise (the blit, the edge ring and the ring field composite) |
| `droplets.frag` | the band position and the drop grid's uv |
| `lens-flare.frag` | the uv and the dither, direct path only (its scaled buffer draws at 0) |

Passes that draw their OWN buffer (emission, glow coverage, gather, pass 1b,
the combine, the field bakes) read `gl_FragCoord` against that buffer and take
no origin. A new shader that draws the caller's target and reads
`gl_FragCoord` joins this table and gets a case here.

## `context-loss`

```bash
./build/tools/neon-scale-check/neon-scale-check context-loss
```

The gate for D6. Each scene draws a few frames, reports
`OnContextLost()`, destroys the GL context and makes a new one
(`Harness::DestroyContext`, `CreateContext`), reports `OnContextRestored()`, and then compares
every frame - and the neon's shared buffer - byte for byte against a FRESH
effect made in the new context with the same config and clock time, before and
after a config change (intensity up, a segment appearing), a viewport resize
and a layer toggled off and on. 21 scenes: every layer at 1.0 and 0.5, a
rotating hue, an intensity animation, two rects, the flare and the spotlight
below 1.0, the debug inset, frames drawn while lost, `SetConfig`,
`AddRenderer` and an animation while lost, a loss before the first frame,
two losses in a row, restore before `Initialize`, an effect destroyed after a
loss with no restore, and a second effect that is not told.

`gl-tracker.cpp` wraps every glad entry point the library names and fails on
(a) a `glDelete*` while lost, (b) after the restore, a delete of a name the new
context did not generate, and (c) any GL call at all while lost (calls are
counted and skipped). For (b) to mean anything the new context's names must
not reuse the old ones, and on macOS the name space is shared across contexts,
so each new context first burns names up to the highest the LIBRARY made;
a name the tool burned never counts, or the burn doubles every scene (the
first version did, and reached 89 GB).

Every frame checks the process's `phys_footprint` and fails above 4096 MB
(`--max-footprint-mb N` or `NEON_SCALE_CHECK_MAX_FOOTPRINT_MB`); each scene
prints its peak. The whole run takes about 8 s at ~300 MB.

## `state-calls`

```bash
./build/tools/neon-scale-check/neon-scale-check state-calls
```

Counts the fixed-function state calls (`glEnable` / `glDisable`, the blend
funcs and equations, `glColorMask`, `glDepthMask`, cull, front face, scissor)
and state queries of a still and a hue frame at scale 0.5, the neon alone and
all layers, by wrapping the glad function pointers as `PassRecorder` wraps
`glDrawArrays`, and **fails** (exit 1, naming the scene) above a ceiling per
scene. Measured 2026-12-20 on an Apple M2 Pro, and the ceilings:

| scene | still | hue |
| --- | --- | --- |
| neon alone | 4 | 8 |
| all layers | 10 | 14 |

plus 16 queries (the capture of the host's state). These are GLState's
unavoidable transitions (blend off for the offscreen passes, on for the
composites, the scissor pair on a hue frame), not 0: the "2 -> 0 for the neon
alone" D4 reported was measured with `NeonConfig::enable` at its default,
false, so the neon drew nothing; this mode now switches it on. A raw
`glEnable` / `glDisable` pair added before the blit pass raised every scene by
2 and failed all four. The ceilings are constants at the top of
`state-calls.cpp`; raising one needs a reason beside it.

## `render-passes`

```bash
./build/tools/neon-scale-check/neon-scale-check render-passes
```

Counts, for one frame at 1, 2 and 4 rects (and 16 where `MAX_NEON_RECTS` allows it) (still and hue, scale 0.5, after 6
warm-up frames), the `glBindFramebuffer` calls, the binds that name a target
other than the one bound before (each a render pass on a tiler or a Metal
driver) and the `glDrawArrays` calls, by wrapping the glad pointers as
`state-calls` does, and **fails** if a framebuffer bind falls between two draws
of the emission program: the emission stage,
every rect's table, is ONE render pass into the atlas (C2a). It builds against
a tree without the atlas too, where it fails on the per-rect binds, so the same
command gives the "before" counts.

## `uniforms`

```bash
./build/tools/neon-scale-check/neon-scale-check uniforms
```

The gate for D5's uniform handles. Every uniform is set through a handle
resolved once after link (`ShaderProgram::Resolve<T>`), and a name the program
does not have resolves to a null handle that ignores writes - which is what
keeps a uniform the Tizen compiler removed from logging every frame, and also
what would keep a MISSPELT name silent. This mode is the check for the second.
It first self-tests a handle on a probe program of its own (an upload, the
skip of an unchanged value, a null handle's write), then
drives all five layers - scales 0.5 and 1.0, two rects, arcs and segments,
every debug overlay, the fill modes - so every program is built, recording
each `Resolve` through `ShaderProgram::SetResolveObserver`. It fails if one of
the 25 expected programs was not built, or if any resolved name was not found
on this driver, except the names in `REMOVED_ON_DESKTOP`
(`uniforms-check.cpp`), each listed with why the desktop compiler removes it.
It also walks each program's active uniforms (`glGetActiveUniform`) and fails
on a handle whose C++ type is not the uniform's GL type (a sampler is an
`int`) and on an active uniform no handle resolved - an input nothing sets -
except those in `UNSET_BY_DESIGN`, each with its reason. Uniform-block members
(bound by block, not location) and `gl_` builtins are skipped.
It also fails on any active uniform outside a block whose size is above 1
(a bare uniform array, naming the program and the uniform): the form compiles
and runs on desktop GL but is not available on the restricted targets, so
nothing else would catch it (I127; `tools/check-shader-rules.py` catches the
same thing in the source). Block members are exempt.
The neon's per-rect shade values are not plain uniforms but one std140 block,
`RectBlock` (`neon-common.glsl`, C++ twin `NeonRectData` in
`renderer/neon/neon-rect-block.h`; C1 of the batch plan). A layout that disagrees
with its GLSL is silent garbage, so for every live program that declares the
block (the gather, pass 1b, the edge ring, the field bake - it fails below
four) the mode asks the driver for `GL_UNIFORM_BLOCK_DATA_SIZE` and each active
member's `GL_UNIFORM_OFFSET` (`uRects[0].<name>`) and fails if any differs from
`sizeof` / `offsetof` of the C++ struct, naming the program and member. Swap
two members on either side and it fails (mutation-tested). `BatchBlock`
(`neon-batch.glsl`, `renderer/neon/neon-batch-block.h`), the summed glow's per-rect
block, is held to its struct the same way over its first two elements, in the
three programs that declare it.
Run it after adding, renaming or removing a uniform, or a member of the block.
A misspelt `uHuePhase`
fails it, naming the three programs that read it.

## `flare-reuse`

```bash
./build/tools/neon-scale-check/neon-scale-check flare-reuse [--no-time] [--digest] [--force-8bit] [--dump DIR]
```

A differential check of the lens flare's one reuse: below scale 1.0,
`LensFlareRenderer::RenderOffscreen` skips the draw into its scaled buffer when
nothing the pass reads has moved (`makeFlareKey`, a `PassKey` checked by `ScaledTarget::Reusable`) and `Render`
blits what the buffer holds. Two effects - the neon and the flare - draw one
scripted 75-frame sequence, one with the reuse and one with it bypassed
(`LensFlareRenderer::SetBypass(true)`): still frames, the sun moving, the rays
spinning, the clock paused while they spin, then the rate back to 0, intensity
and ghost colour changes, the rect moving (the sun rides its perimeter), a
viewport change and back, the layer off and on, the scale through 0.25, 1.0
and back, and the sun jumping away and back. Every frame, read back with its
alpha, must match byte for byte; it exits non-zero otherwise (`--dump DIR`
writes both frames of a mismatch). Then, unless `--no-time`, it times still
frames of the flare alone at scale 0.5 - `Update(1/60)` + `Render` + `glFinish`
per frame, min of 5 runs of the mean of 40 - both ways at 1920x1080 and
3840x2160. Run it after adding anything `drawFlare` uploads or binds: an input
that is not a function of `Config::lensFlare` belongs in `makeFlareKey`, and the
script should move it. Dropping the sun's position from the key fails the four
rect-move frames and the three still frames after them, which is the check
that the script reaches the key. `--digest` ends each frame line in an FNV-1a
hash of the frame, so two builds can be diffed: the reuse check compares a
renderer with itself, and a change to the buffer's format or dither (D3) moves
both runs alike.

## `spotlight-reuse`

```bash
./build/tools/neon-scale-check/neon-scale-check spotlight-reuse [--digest] [--time] [--force-8bit] [--dump DIR]
```

The spotlight at its reduced scales, as one scripted 54-frame sequence: a
five-lamp rig at 1.0, 0.5, 0.25 and 0.125, a lamp moving, intensity and tint
changes, a viewport change and back, a clipped lamp (which pins the scale to
1.0) and unclipped, the layer off and on, a lamp added, and the scale changing
between frames. With `--digest` each line ends in a 64-bit FNV-1a hash of the frame's RGBA
bytes, so the output of two builds can be diffed (and nothing else runs, so the
output is what it always was). It is the byte gate for a change that moves the spotlight's buffer
or its reuse without meaning to move a pixel (D3 of the render-kit plan put
the spotlight on `ScaledTarget` and compared this mode's output before and
after). `host` renders the spotlight at 1.0 and 0.5 only, against itself.

Without `--digest` the mode then runs **self-comparing checks** (1280x720, fresh
effect per render, three frames, the spotlight alone) and exits 1 on failure.
Every comparison also requires lit pixels on both sides and equal sizes, so none
can pass by drawing nothing or not comparing:

1. Three rigs with no clipped lamp (five-lamp fan, one lamp, eight lamps): each
   of 0.5, 0.25, 0.125 against 1.0, max channel difference. Measured: 4 / 7 / 13
   levels at worst; bounds 8 / 14 / 26 (2x).
2. The clip pin: a rig with an enabled clipped lamp at a requested 0.5 is
   byte-identical to 1.0 (bound 0), and the clip must visibly change that rig
   against its unclipped render (else the pin would hold trivially).
3. The 8-bit fallback (the `--force-8bit` refuser, installed per case) against
   half float at 0.5 and 0.25 on the three rigs: measured 3 at worst; bound 6.
   Under `--force-8bit` the checks restore that filter between cases.

Mutations: `HasClippedLamp` returning false fails check 2 (12 levels, 3551
lit pixels apart); the blit's dither amplitude x16 fails checks 1 (0.5, 9-11
levels over 8) and 3 (8-9 over 6). The 8-bit fallback prints the library's
"RGBA16F unavailable" ERROR line per effect; that is expected.

The strip bound (`SolveConeAcross`) is NOT checked here: it is held to the
shader's falloff on the CPU, by `tests/spotlight-strips-test.cpp`.
`--time` times still frames of the rig alone (1 and 5 lamps, scales 1.0, 0.5 and
0.25, 1080p and 4K; `Update` + `Render` + `glFinish`, min of 5 runs of the mean of
40): the measurement behind D3 not giving the spotlight a reuse key - skipping
the scaled draw on a still frame (a hack, not the key) saved 12-15% of a
0.3-0.85 ms frame at scale 0.5 on an Apple M2 Pro, the blit and the driver
floor being the rest. Compare numbers from one run only.

**`--force-8bit`** (here and on `flare-reuse`) refuses `GL_RGBA16F` through
`SharedBuffer::SetFormatRefuser`, a tool-only hook the library never sets, so
the scaled buffers fall to RGBA8 - the tier where `HoldsSubLevels()` is false
and the flare's and the spotlight's pass dither into the buffer themselves. No
GPU this runs on fails half float, so without it that path is never drawn.
The forced digests differ from the half-float ones (the hook reaches the
tier); D3 checked them by hand against its parent, with the same refusal
patched into the parent's three format walkers: identical on every frame.

## `generate`

```bash
./build/tools/neon-scale-check/neon-scale-check generate OUTDIR --label head --images
```

Writes `OUTDIR/<label>.json` - per scene and scale the page's metrics, the
cross-section column and the GPU time, plus the motion sweep - and with
`--images` every PNG the page shows into `OUTDIR/images/`. `--no-timing` skips
the timing, which is the slow part. Renders are deterministic: two runs of one
build agree on every metric.

## `time`

```bash
./build/tools/neon-scale-check/neon-scale-check time OUT.json --label head --size 1920x1080
```

Timing only: every scene at every scale, each on a freshly initialised effect
(minimum over 5 runs of 300 frames between `glFinish` calls), plus how long each
of those 72 effects took to construct and initialise (`initMs`) and its first
frame took, `glFinish` to `glFinish` (`firstFrameMs`) - the shader compiles,
which both drivers this project measures on finish on a program's first draw. At
a size other than 1280 x 720 the scenes' layout scales with the frame (rect
position, size, corner radius) while the neon's own px parameters do not, as a
host's would not on a bigger display.

`--mode MODE` picks what changes between the timed frames:

| mode | each frame |
| ---- | ---------- |
| `still` (default) | nothing: `Render()` after `Render()` |
| `hue` | `hueRotationRate` 0.5 (the library's default) and `Update(1/60)` |
| `intensity` | `intensity` pulsing by +/-10% through `SetConfig`, then `Update(1/60)` |
| `arc-wipe` | `arcs[0].length` sweeping 0.3-0.9, the same way |
| `segment-travel` | `segmentBoosts[0]` moving 0.003 of the perimeter a frame (one is added where a scene has none), the same way |
| `stops` | the first colour stop's red swinging, with a 0.3 s cross-fade, through `SetConfig` - a retarget every frame, so the ring's chase runs every frame (the cost of a colour animation) |
| `resize` | the rect's width and height swinging +/-15% out of phase, through `SetConfig` - every frame re-bakes (and may reallocate) what the rect's size sets |
| `lights` | `--arcs N` arcs and `--segments M` segments (defaults 8 / 0) IN PLACE OF the scene's own lights, every one changing length on its own phase, and the hue rotating at 0.5 - the frames of a host animating several lights at once. `--arcs 0` is one arc over the whole ring, still |

`still` is what every figure before the option measured, and it cannot see any
work the neon does only on a frame where something moved - re-baking the
emission table or the glow coverage table, or anything a renderer skips on an
unchanged frame. The animated modes put that back, as a host's frame loop
does, with `SetConfig` and `Update` inside the timed region, so their figures
include the library's CPU path. A change that saves work on unchanged frames
should be measured with `still` AND the animated modes, to show both what it
saves and that it costs the moving frames nothing. The JSON records the mode.

`--set cover` times the `cover` scenes (below) instead of the page's, each at
its own frame size, as its frame 0 configures it; `--scene a,b` and
`--scales 1,0.5` narrow either set. Every figure is also printed, one line per
scene and scale.

**The CPU share of a moving frame is overstated.** `time` never swaps, so the
driver submits mid-frame whenever a pass renders into a texture an earlier,
unsubmitted frame read: once per hue frame, about five times per
segment-travel frame. The frame totals are still right - those frames are
GPU-bound either way (0.26 ms per intensity frame with and without a
`glFlush` per frame, Apple M2 Pro) - but a host that swaps submits once per
frame, and its `Render` measured 0.015-0.018 ms of CPU on a still frame and
0.04-0.07 ms on a moving one.

`--gpu` adds a `GL_TIME_ELAPSED` query round each `Render` (median of 120
frames, each flushed as a swap would), and `--passes` each pass's share, from
a query round every draw (`PassRecorder`, named as the guide names the
passes). **Read both as ratios.** On an AMD Radeon Pro 5300M under macOS GL the
queries read 3.6-4.0x the wall-clock time of the same frames - 120 frames the
timer put at 4.0 ms each finished in 125 ms, `glFinish` to `glFinish` -
steadily across configs, so ratios between configs and passes hold while the
milliseconds do not. The default figure, wall-clock between `glFinish` calls,
is the frame's real cost. (The per-pass queries also serialise the draws, so
the passes add up to more than the frame.)

For a before / after comparison, build each commit's own tool
("Comparing two commits", above), run `time` for every build in rounds with the build order
rotated each round, and take the MEDIAN per figure over the rounds the builds
ran in together. Not the minimum: it was measurably biased toward whichever
build ran first on a cooler GPU (0.770 ms against 0.806 and 0.802 for one
figure). That is how
`neon-resolution-scale-perf-comparison.md`
was made. (The comparison page's own timings are still merged by minimum - see
step 3 below - because they come from interleaved runs of only two builds; read
them as the page's figures, not as a before / after measurement.)

## `generate --set cover` and `diff`

```bash
./build/tools/neon-scale-check/neon-scale-check generate OUTDIR --set cover [--scene a,b]
./build/tools/neon-scale-check/neon-scale-check diff BEFORE AFTER [--max 2] [--within1 99.9]
```

The `cover` set ([`src/cover.h`](src/cover.h)) is the measure for a change to
the glow coverage table
([`docs/design/neon-glow-cover-resolution-plan.md`](../../docs/design/neon-glow-cover-resolution-plan.md)).
Its scenes MOVE: arcs and segments change length every frame, some segments
travel, so every frame is the first after a config change - shaded directly,
after a re-bake of whatever pieces of the table it reached - which is the path
a table change shows on, and one the page's steady frames never take. Each
scene has its own frame size (1920 x 1080, and one 3840 x 2160 frame for a
thin glow on a TV-sized rect). `generate` writes six frames per scene at 1.0,
0.5 and 0.25, each an RGBA PNG over transparent black so the layer's coverage
alpha is kept, plus `gpu.txt`; about two minutes and 440 MB for the whole set.

`diff` compares every PNG the two directories share: per file the largest RGB
and alpha difference, p99.9, and the share of lit pixels (any RGB channel at
1 or more in either image) off by 1, 2, 3-4, 5-8 and more levels. It exits 1
when a file exceeds `--max` or has fewer than `--within1` percent of its lit
pixels within 1 level - the plan's criterion for a step that may move pixels -
and fails when a PNG of A cannot be loaded (a truncated or corrupt baseline used
to be skipped, which passed) and when a PNG exists only in B (it used to be
ignored), each with a message naming the file, and when nothing was compared;
it warns when the two were rendered on different GPUs (`gpu.txt`), since a
switch alone moves pixels by a level. A byte-identical change reads 0 pixels
differing.

## Regenerating the comparison page

1. Build the tool in-tree, and once more against the build the page compares with
   (for the edge ring, `542dad4`, the last commit before the plan). That commit has
   no tool of its own, so build `f9fcd914`'s standalone against it: `git archive
   542dad4 | tar -x -C /tmp/el-before`, build that tree in `/tmp/el-before/build`,
   then configure `tools/neon-scale-check` of an `f9fcd914` worktree with
   `-DEL_ROOT=/tmp/el-before`.
2. Run `generate --mode hue` three times per build, INTERLEAVED (after,
   before, before, after, after, before), each into its own directory; one
   `--images --no-timing` run of the in-tree build. Hue mode because a still
   frame now reuses its passes at every scale - and at 1.0 the hue-invariant
   field - so still timings no longer show what the scale costs.
3. `python3 tools/neon-scale-check/update-page.py --after a1/head.json a2/head.json a3/head.json --before b1/before.json b2/before.json b3/before.json`
   It merges the runs (metrics must agree; timing takes the minimum) and
   rewrites only the page's `const DATA = ...;` line.
4. Copy `OUTDIR/images/*.png` over `docs/images/neon-resolution-scale/`.
5. Re-read the page's NOTES, findings and prose. They quote numbers by hand,
   and `update-page.py` does not touch them.

Timings belong to the GPU they ran on (the page names it); read ratios, not
milliseconds.

## Scenes and metrics

The scenes are in [`src/scenes.h`](src/scenes.h), with the crop and
cross-section column the page uses for each. They are the page's scenes
exactly - recovered by matching its stored images - so changing one changes
what every stored number means.

The metrics are in [`src/harness.cpp`](src/harness.cpp) and match the page's
method section:

- per-pixel error: the largest of the three channel differences;
- lit: a pixel whose brightest channel is above 24 (16 over the clear, rgb(5, 5, 8)) in either image;
- p99: the 99th percentile of the error over lit pixels (index `floor(0.99 * (n - 1))`); mean and "over 8" also over lit pixels;
- PSNR: over every channel of the whole frame;
- light vs 1.0: total Rec. 709 luma above the clear's, as a ratio;
- cross-section: rounded Rec. 709 luma down one column, 73 rows;
- motion sweep: the rect moves down 1/8 px for 64 steps; on the top edge's
  centre column, every row within 12 px of the true edge, minus that window's
  lowest luma, gives a centroid (minus the true edge) and a width at half
  height;
- heatmap: errors 0-64 onto a fixed ramp, 0 and 1 black.

These reproduce the first version of the page exactly when run on its stored
images, except the motion sweep, whose floor is new (its hairline wobble at
0.25, +/-0.53 px, still reproduces).
