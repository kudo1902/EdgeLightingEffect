# Several neon rects: what was built

The record of [`neon-multi-rect-plan.md`](neon-multi-rect-plan.md) as it is
built, one section per step: what was done, the structural choices and why,
and what each step's gate measured. The plan says what is intended; this says
what is true. Steps 0, 1, 2, 2b and 3 are built (2026-12-03, on
`feature/neon-multi-rect`; step 3 on top of `01b0761`); steps 4-6 are not started.

## Step 0 - the baseline

A worktree of the starting commit, never edited, built in Release with the
tools on, and recorded with its own `neon-scale-check`. Everything below was
measured on an Apple M2 Pro (macOS, `GL renderer: Apple M2 Pro`).

```bash
git worktree add <scratch>/base HEAD        # 1a0d804
cmake -S <scratch>/base -B <scratch>/base/build -G Ninja -DEDGE_LIGHTING_BUILD_TOOLS=ON
cmake --build <scratch>/base/build
B=<scratch>/base/build/tools/neon-scale-check/neon-scale-check
$B check | partition | shared-buffer | clock | sequence       # all five: PASS
$B generate OUT/cover --set cover                              # 306 PNGs
$B generate OUT/page  --label head --images --no-timing        # 210 PNGs + head.json
$B shared-buffer --images OUT/sb-images                        # 144 PNGs
$B clock --dump OUT/clock-dump                                 # 30 PNGs
$B time OUT.json --label X --mode still|hue|intensity|lights --scales 1,0.5
```

| gate | baseline |
| ---- | -------- |
| `check` | PASS (scale 1.0 column 0-2 against the committed images, reduced scales inside their bounds, hairline worst centroid 0.041-0.063 px) |
| `partition` | PASS, 1000 configs seed 1, 342101159 px covered, 0 overlapping, 0 gap |
| `shared-buffer` | PASS, moving rect 0 texels differ at every scale |
| `clock` | PASS, 30 frames from 870400 s against 0 s: max 0 levels |
| `sequence` | PASS (forced / exact / normal runs) |

What the plan's step 0 lists and this did not record: the neon's GL memory
(the 2026-10-22 probe recipe). Step 1 moves no allocation, so it has nothing to
compare; the memory figures are step 4's, and its baseline is recorded then,
against this same worktree.

`time` is the default scenes at scales 1.0 and 0.5 (`--scales 1,0.5`, the
default 1280 x 720 frame), seven rounds per mode with the two builds
alternating and the order swapped each round, the median per figure taken
across the rounds. `still` figures are 0.03-0.07 ms and bimodal from run to
run on either build; read its sum, not a cell.

## Step 1 - `NeonInstance`, one rect, byte-identical

A mechanical split. Nothing in the config, a shader, a pass or its GL state
changed; every comment moved with the code it describes.

### What went where

| file | lines | what |
| ---- | ----: | ---- |
| `lib/include/renderer/neon-renderer.h` / `.cpp` | 125 / 89 | `NeonRenderer`: the `BaseRenderer` entry points, forwarding to the instances in order; the shared-buffer registration; the bypass mask |
| `lib/include/renderer/neon-programs.h` / `.cpp` | 154 / 178 | `NeonPrograms`: the eleven `ShaderProgram`s, the failed-program record, `ensureProgram` and the `Ensure*` builders, the NDC quad, the three block binding points |
| `lib/include/renderer/neon-instance.h` / `.cpp` | 1813 / 4835 | `NeonInstance`: everything that describes one rect, and every pass, skip key, geometry setup and uniform upload; the `NeonDetail` value types and `NeonBypass` |

Before the split the header was 1875 lines and the .cpp 4984. Both new
instance files are still very large: the split took the rect-independent half
out, and that half was 300 lines. Breaking the instance up by role (the
passes, the geometry, the bakes' CPU mirrors) is a separate, equally
mechanical step; it was left out so that this one could be verified as a pure
move.

### `NeonPrograms` is a class of its own, not a struct in the renderer

The plan says the renderer "keeps" the programs and the `ensure*` functions
and hands the instance "a small struct or reference". Both are true of the
result - the renderer owns one `NeonPrograms` and passes it by reference - but
the `ensure*` functions are `NeonPrograms`'s methods, not the renderer's.
The reason is where they are called from: not the frame loop but the middle of
an instance's `RenderOffscreen` (`EnsureGlowPrograms`, `EnsureFieldPrograms`,
...) and of `renderFillPass`, at the moment a pass finds it needs a program. A
renderer-owned builder would have meant a back-pointer from every instance to
the renderer, or a callback; a class that owns the programs and the builders
is the same one object the instance already needs a reference to.

Names: the members are plain nouns (`shade`, `ring`, `fieldBake`, ...), the
repo's style for a data-holding struct's public fields, and the instance reads
them as `mPrograms.shade`. A `sed` rename of the old `mShadeShader` etc. made
the passes' bodies change only in that token. The methods are PascalCase (they
are public), `ensureProgram` and the failure bits stay private. The block
binding points (`SEGMENT_BLOCK_BINDING` ...) moved to `NeonDetail` in
`neon-programs.h` because both `NeonPrograms::ensureProgram` (binds a
program's blocks to them) and the instance (binds its buffers to them) need
them.

`mFullscreenVertexArray` lives in `NeonPrograms` as well (`fullscreenVertexArray`):
two instance passes draw it (the emission bake and the `OpaqueMode::ALL` fill),
it is a shared GL object, and `SetupFullscreenQuad` uploads it once from
`NeonRenderer::Initialize` as before.

### What a program failure means is still the rect's

Three of the old `ensure*` functions mixed building a program with recording
what a failure does to the rect: `ensureGlowCoverFillProgram` set
`mGlowCover.fillUnavailable` / `segWantedDirect`, `ensureFieldPrograms` set
`mGlowField.schedule.unavailable`, `ensureRingFieldPrograms` set
`mRingField.schedule.unavailable` (and, through `ensureFieldPrograms`, the glow
field's too). Those stay as three private wrappers on `NeonInstance`, with the
same names and the same effects, around the programs-only `NeonPrograms`
methods. The failure itself is sticky in `NeonPrograms` (a program that failed
is never retried, whichever instance asks), and each instance records it in its
own state the first time it asks - which is what step 2 needs, since an
instance's schedule must be its own.

### Members: per instance or shared

| member | where | why |
| ------ | ----- | --- |
| `mHuePhase`, `mIntensityMoving`, `mLightBlocks`, `mLoopSamplesBlock`, `mEffectiveSegments`, the three LUTs, the meshes and annuli, both `ShadeLimits`, `mGlowInnerReach`, `mGlowEmission`, `mEmission`, `mGlowCover`, `mGather`, `mGlowField`, `mRingField`, `mOffscreen`, `mScaled`, `mFrame` | instance | the plan's list, unchanged |
| `mCurrentConfig`, `mInitialized` | instance | **deviation from the plan, which keeps them on the renderer.** `OnConfigChanged` compares the new config against the last one field by field to decide what to rebuild, and gates the rebuilds on `mInitialized`; step 2 gives instance `i` its own config pair and its own last pair, so both are per rect. Left on the renderer, `mInitialized` would also have been an unused private field (a warning) |
| `mBypass` | both | the renderer keeps it for `GetBypass` and forwards `SetBypass` to every instance, which read it in `bypasses()` and cannot reach the renderer |
| `mScaledShared` | renderer | whether the registry accepted the slot: a renderer-level fact about instance 0's buffer |
| `mPrograms` | renderer owns, instance holds a reference | see above |

The instance is not copyable and holds a reference, so the renderer keeps
`std::vector<std::unique_ptr<NeonInstance>>` with one element. A
by-value `NeonInstance` would also work for one rect, but step 2's vector of
instances must not move them as it grows (every `Mesh` and `Framebuffer` is
move-only and the reference member forbids assignment), and `unique_ptr` costs
one allocation per rect. The renderer's loops over the vector are the
step-2 frame loop already; with one element they are the old code.
`NeonRenderer` declares `mPrograms` before `mInstances`, so the instances,
which hold the reference, are destroyed first.

### `Initialize` and the destructor, taken apart

`NeonRenderer::Initialize` builds the emission program (failure still fails it,
with the same log line), initialises each instance, uploads the NDC quad and
registers instance 0's reduced buffer as `SharedBufferId::NEON`.
`NeonInstance::Initialize` is the old body from the emission table's
allocation to the LUT bake, plus setting `mInitialized`. The old order was
program, table, geometry, LUTs, quad, registration; the new one differs only in
that the quad is uploaded after the geometry for every instance rather than
once between them, which no GL call depends on.

The old destructor gave the slot back (`Unregister`) and then released the
buffer. The renderer's destructor now unregisters first; the buffer's
`Release()` is the instance's destructor's, which runs in the member
destruction that follows while the context is still current. A reader holding
the buffer sees the same released, not-ready shell.

### What did not move

Pass order, every blend state and GL-state save/restore, the `PROGRAM_*` /
`BLOCK_*` logic (private to `NeonPrograms` now), the lazily built programs (the
same first-draw frames), log strings and GL object debug names (still
`NeonRenderer.*`: they label objects in logs and the memory probe, and a
rename would only make this diff noisier), and the public API: `SetBypass`,
`GetBypass`, the constructor and the `BaseRenderer` overrides. `NeonBypass` and
the `NeonDetail` types are in `neon-instance.h`, which `neon-renderer.h`
includes, so `tools/` and the demos include nothing new. No shader or `.glsl`
changed. `lib/CMakeLists.txt` lists the two new .cpp files.

### Gate

| gate | result |
| ---- | ------ |
| builds, Release, default configure, tools on | clean: the one warning is the `sprintf` deprecation in `stb_image_write.h`, in the baseline too. The existing `build/` is a Debug tree (`CMAKE_BUILD_TYPE=Debug`); it also builds, but is 20x slower at `check` (40 s against 2 s), so every gate number is from a fresh Release tree |
| `check`, `partition`, `shared-buffer`, `clock`, `sequence` | PASS, and their logs are line-for-line identical to the baseline's apart from the wall-clock line |
| `generate --set cover` | 306 PNGs, every md5 identical; `diff --max 0` reports 0 pixels differing |
| `generate --images` (the page's images) | 210 PNGs byte-identical; `head.json` (the metrics) byte-identical |
| `shared-buffer --images` | 144 PNGs byte-identical |
| `clock --dump` | 30 PNGs byte-identical |
| both demos | `edge-lighting-demo` and `edge-lighting-capi-demo` build (Release and Debug); not run interactively |

`time`, median of seven interleaved rounds, sum over the 24 figures (12
scenes at 1.0 and 0.5), baseline against the split:

| mode | baseline | split | ratio | worst cell | best cell |
| ---- | -------: | ----: | ----: | ---------: | --------: |
| `still` | 1.115 ms | 1.082 ms | 0.970 | 1.335 | 0.739 |
| `hue` | 3.816 ms | 3.819 ms | 1.001 | 1.010 | 0.988 |
| `intensity` | 2.003 ms | 2.015 ms | 1.006 | 1.023 | 0.988 |
| `lights` (8 arcs) | 12.646 ms | 12.649 ms | 1.000 | 1.007 | 0.988 |

Nothing is slower by more than 0.6% in the three modes that take real time.
`still`'s cells are 0.03-0.07 ms and flip between two values on either build
(e.g. `crisp_tube` 1.0 reads 0.032-0.056 ms across seven baseline rounds);
its sum is the one to read, and it moved by -3%, i.e. noise.

### Surprising

- The existing `build/` directory was a Debug tree. `neon-scale-check check`
  took 40 s in it against 2 s in Release, which looked like a regression until
  `CMAKE_BUILD_TYPE` was read. Gate on a fresh Release configure.
- `sequence --dump` writes nothing when the sequences pass, so there is no
  image set to compare for it; its pass/fail log is identical instead.

### For step 2

- **Uniform-block bindings are global state.** `packLightBlocks` binds an
  instance's segment and arc blocks to binding points 0 and 2 at the start of
  its `RenderOffscreen`, and the passes of its `Render` (the blit, the ring and
  the ring field's composite shade from them) rely on that binding still
  holding. With one instance that is true; with several, instance 1's
  `RenderOffscreen` rebinds the points before instance 0's `Render` draws its
  ring. Each instance's `Render` has to rebind its own blocks first.
- **`mCurrentConfig` is a whole `Config`.** The instance still takes the
  whole `Config` in every call, `debug.opaqueOnly` included; step 2 narrows it
  to the rect's `(geometry, neon)` pair plus the global inputs, and the
  `OnConfigChanged` comparisons (which are all `config.neon.X != mCurrentConfig.neon.X`
  and `config.geometry` ones, plus `OnlyIntensityMoved`) then read the pair.
- **`mScaled` is still viewport-wide and registered by the renderer.** The
  renderer registers `mInstances.front()->GetScaledBuffer()`; step 3 replaces
  that with the combined buffer when there is more than one enabled instance.
- Instance-per-rect logging and debug names are all `NeonRenderer.*`; two
  instances would produce indistinguishable names in the memory probe. Worth
  an instance index in the names when step 2 lands.

## Step 2 - `Config::extraNeons`, one `NeonInstance` per rect

> The config shape below (`extraNeons`, `NeonRect`, rect 0 as `geometry` + `neon`)
> was replaced by step 2b, at the end of this document. The renderer, the
> passes, the skip keys and the gate numbers are still this step's.

Written 2026-12-03, uncommitted, on `feature/neon-multi-rect`. Step 2 of the
[plan](neon-multi-rect-plan.md) with decisions D2, D5, D7, D8 and D9. With no
extras the library is byte-identical to the step-1 tree and to `1a0d804`
(below); with extras it draws up to four rects, each a complete neon,
composited over in z-order. The shared buffer is still instance 0's (step 3).

### What went where

| file | change |
| ---- | ------ |
| `lib/include/core/config.h` | `MAX_NEON_RECTS` (4), `NeonRect`, `Config::extraNeons` (in `operator==`), `GetNeonCount` / `GetNeonGeometry(i)` / `GetNeon(i)` (const and not), `IsAnyNeonEnabled()`; the D2 note on `NeonConfig::resolutionScale` |
| `lib/include/renderer/neon-renderer.h`, `lib/src/renderer/neon-renderer.cpp` | `resizeInstances`, the new `OnConfigChanged` (cap, layer inputs, per-instance dispatch, initialising instances added after `Initialize`), `Render` in index order; `Update` / `RenderOffscreen` / `Render` no longer hand the instances a whole `Config` |
| `lib/include/renderer/neon-instance.h`, `lib/src/renderer/neon-instance.cpp` | `NeonLayerInputs`; `NeonInstance(programs, index)`; narrowed `OnConfigChanged` / `Update` / `RenderOffscreen` / `Render`; `mNextConfig` / `mConfigured`; `bindLightBlocks`; `nameObjects`; per-rect field-program flags |
| `lib/include/gl/vertex-array.h`, `lib/include/gl/uniform-buffer.h` | `SetName` on the two wrappers that could not be renamed after construction |
| `lib/src/renderer/debug-renderer.cpp` | the two "is the glow visible" tests use `config.IsAnyNeonEnabled()` (D9) |
| `tools/neon-scale-check/` | the `instances` mode; `sequence` with extras and the isolation assertion |

### Choices

- **Where the cap lives.** `MAX_NEON_RECTS` is in `config.h`, beside the type it
  caps, not in `neon-tuning.h`: it is a limit of the library, no GLSL reads it,
  and the public headers (the C ABI included) must be able to name it. There is
  NO validation layer in this tree (the memory notes mention a `ConfigValidation`
  from a later branch; `grep` finds none here), so the clamp is in
  `NeonRenderer::OnConfigChanged`: rects past the cap are ignored, and a
  `LOG_W` says so once per change of the configured count. If a validation layer
  lands, the clamp belongs there and this one stays as the backstop.
  `IsAnyNeonEnabled` counts only drawn rects.
- **An instance sees its pair and the layer inputs, nothing else.**
  `NeonInstance::OnConfigChanged(const RectGeometry&, const NeonConfig&, const NeonLayerInputs&)`
  builds `mNextConfig` (a `Config` holding only those: the old comparisons in
  the body read `config.neon.X != mCurrentConfig.neon.X` and keep working
  unchanged), returns at once when it equals `mCurrentConfig`, and otherwise
  runs the old body (`applyConfig`) on it. The per-frame calls read
  `mCurrentConfig`, so a host's whole `Config` never reaches an instance. A
  change to rect 1 therefore calls rect 0's `OnConfigChanged`, which returns
  before clearing `mOffscreen.reusable`, the gather cache, the emission
  staleness, the glow-cover dirty masks or either `LazyBake`; the isolation
  assertion in `sequence` checks it from the draws (below).
- **`NeonLayerInputs`** is `{resolutionScale, opaqueOnly, fillAllAllowed}`:
  - D2: the scale is rect 0's, even while rect 0 is disabled. Documented on
    `NeonConfig::resolutionScale`; an extra's own field is ignored.
  - D8: `fillAllAllowed` is true for the backmost ENABLED rect only; a disabled
    rect does not count, so the rect behind it inherits the right. Elsewhere
    `OpaqueMode::ALL` is drawn as `NONE` (the instance substitutes it before
    any decision that reads the mode, so the fill, the clear that stands in for
    it and the geometry all agree), with a `LOG_W` on the transition, not per
    frame.
  - D9: `NeonConfig::enable` is per rect. The renderer draws while any rect is
    enabled; a disabled instance releases its buffers exactly as the single
    renderer's disabled layer did; `DebugRenderer`'s glow-visible tests are
    `IsAnyNeonEnabled()`.
  - D7: each instance has its own fill, drawn in its own `Render`, so the fills
    sit in z-order with the glows they belong to.
- **Per-instance names.** Instance 0's GL object names and log strings are
  unchanged (`NeonRenderer`, `NeonRenderer.Gather`, ...); an instance `n > 0`
  gets a `#n` suffix on both (`NeonRenderer#1.Gather`). Objects constructed
  before the index is known (the member buffers) are renamed in
  `nameObjects()` through the new `SetName` on `VertexArray` and
  `UniformBuffer` (the render targets are `Framebuffer`s, which already had it). Two honest
  limits: the labels are only for the debugger and the memory probe, and the
  few LOG lines inside shared-program builds still name `NeonRenderer`
  because the program, not the rect, owns the failure.
- **Order of draws** (per frame): every enabled instance's `RenderOffscreen`
  in index order, then every instance's `Render` in index order (back to
  front: fill, blit, ring, premultiplied over). The one-program-per-target rule
  holds as before: the shared programs each draw one target in one blend
  state per frame (offscreen programs only offscreen, blit and ring only on the
  caller's framebuffer), which is why `NeonPrograms` kept the ring and the
  shading as two program objects.

### The audit: what is global GL state across `RenderOffscreen` -> `Render`

- **Uniform-block binding points are global.** `packLightBlocks` binds an
  instance's segment and arc blocks at the start of its `RenderOffscreen`; the
  Render-phase ring pass shades from them, and by then every later instance's
  offscreen phase has rebound the points. `renderRingPass` now calls
  `bindLightBlocks()` first (the ring field's composite reads neither block;
  the blit reads none). The sample block is bound only by the gather, inside
  the offscreen phase, with the gather's own draw right after it.
- **Texture units** are bound by the pass that reads them (the LUTs by
  `uploadNeonUniforms`, the gather / field / table buffers by each pass), so
  nothing relies on what an earlier pass left bound. Unit 5's stand-in (the
  gradient ring) is bound per draw.
- **`ShaderProgram`'s uniform caches** stay valid with shared programs: they
  compare against the program's own last value, which is what the GL program
  holds. No uniform is set only conditionally by one rect and read by another.
- **Shared programs also hold a trap that is NOT global GL state:**
  `NeonInstance` decided its field's first-frame bake from
  `mPrograms.fieldBake.IsValid()` and `mPrograms.ringFieldComposite.IsValid()`.
  With one rect that means "I have built them"; with several it means "some rect
  did", so a rect drawn after another skipped the first-frame schedule a
  renderer of its own runs, and its fields settled one frame differently. It
  showed as 1-2 levels in the dark tail of an intensity-pulsing rect (never on
  the exact skips: `--bypass 0xe0` was clean, `0x60` was not) - found by the first
  run of `instances`, and fixed with two per-rect flags
  (`mFieldProgramsEnsured`, `mRingFieldProgramsEnsured`). Any other decision
  read from a shared program's or object's state is the same bug.

### The shared buffer, until step 3

`NeonRenderer` still registers instance 0's `mScaled` as `SharedBufferId::NEON`.
For more than one enabled rect it is incomplete: it holds rect 0 only, so a
reader (the debug inset, any future layer) does not see the extras' glow. If
instance 0 is disabled while others draw, the buffer is `MarkNotReady`, and a
reader sees nothing. Documented on `Config::extraNeons`, in the config reference
and here; step 3 replaces it with the combined buffer.

### Gate

Release tree, Apple M2 Pro; baseline is the worktree of `1a0d804` from step 0.

| check | result |
| ----- | ------ |
| no extras: `check`, `partition`, `shared-buffer`, `clock`, `sequence --extras 0` | pass; logs identical to the baseline's apart from wall-clock lines (and the summary lines the new `sequence` adds) |
| no extras: `generate --set cover` (306 frames) | md5-identical to baseline; `diff --max 0`: 0 pixels differ |
| no extras: page images with `--images` (210) and `head.json`, shared-buffer images (144), clock dump | md5-identical |
| `time` still / hue / intensity / lights, scales 1.0 and 0.5, 5 interleaved rounds | medians within +0.8% and -4.4% of baseline: still 0.956 / 1.008, hue 0.976 / 0.985, intensity 0.988 / 0.986, lights 0.999 / 1.001 (new / base) |
| `instances` (108 cases: 2-4 rects, scales 1.0 / 0.5, still / hue / intensity, 6 variants, rects off and on) | 1728 frames, all byte-identical to N single-rect effects drawn in turn |
| `sequence` default (16 x 90, up to 3 extras: add, remove, reorder, enable, ALL on any rect, one rect moving at a time) | pass: `exact` 0 levels, `normal` 2 (buffer 1); 1285 of 1440 frames have extras, up to 4 rects |
| `sequence --sequences 64 --frames 120 --seed 500 --isolate` | pass: 7680 frames, 5943 with extras; `exact` 0, every `exact-no-*` 0, `normal` 4 / 2 where the intensity held (bound 2, 6) |
| isolation assertion (pass recorder) | 8 frames with only rect 1 moving draw exactly rect 1's offscreen passes; 4 control frames with rect 0 moving draw more. Planted a defect (rect 0's geometry nudged by a counter): 8 failures, e.g. 10 offscreen draws against 7 |

The `normal` run's 4 levels in the 64 x 120 run are on frames whose intensity
moved (bound 6); with the intensity held it is 2, as before extras.

### Cost of several rects

`instances --time`, one effect holding N rects against N one-rect effects drawn
in turn, same scenes, min of 5 runs of 300 frames, 1280 x 720, ms. The frames
are sub-millisecond on this GPU and the animated ones are CPU-bound (the
calls' own time is within 5% of the frame time), so a ratio is good to about
+/-15%. Scale 0.5:

| rects | still | hue | intensity |
| ----- | ----- | --- | --------- |
| 1 | 0.026 | 0.126 | 0.068 |
| 2 | 0.039 | 0.228 | 0.105 |
| 3 | 0.060 | 0.357 | 0.143 |
| 4 | 0.087 | 0.411 | 0.180 |

Cost is about linear in N (hue 3.3x at four rects, intensity 2.6x, still 3.3x)
and one effect is no slower than N effects in turn (ratios 0.7-1.05; the saving
is the per-effect overhead - clock, `SetConfig`, the capture). The CPU cost of
the uniform path is part of the animated numbers: each instance re-uploads its
own uniforms every frame (they are per rect, so nothing is shared to skip), and
the figure above is that cost: about 0.1 ms per animated rect on this CPU.

### Correlated output dither (plan section 8)

`instances --dither`: the dither is a function of the pixel alone, so two
layers that both write a dark tail add the SAME noise. The noise variance of
the tail about its 9x9 mean (levels squared), the page's default scene, red channel:

| | variance |
| -- | -- |
| one rect (tail at 1-3 levels) | 0.167 |
| two coincident rects (tail at 2-6) | 0.64 (channels 0, 1), 0.50 (channel 2) |
| one rect at twice the intensity (same tail) | 0.168 |

So two overlapping tails carry 3-3.8 times the grain of one, where independent
noise would give 2: the standard deviation goes from 0.41 to about 0.8 of a
level. It is confined to where tails of different rects overlap at a few levels,
and no contour rings come back (the mean is right). Not fixed here. The trivial
fix is a per-instance offset added to the pixel position inside `neonDither`
(a `uDitherOffset` in the three programs that dither: blit, ring, ring field's
composite; instance 0's offset 0 keeps the single-rect frame byte-identical);
the combine pass of step 3 makes it moot if the combined buffer is dithered once
(option 2 of the plan).

### Surprising

- The first version of `instances` failed 8 of 36 cases by 1-2 levels, only with
  intensity pulsing, only for rects of index 2 and up, and only with the ring
  field's skip active - an odd place to look for a shared-program bug. `--bypass`
  bisected it to the `RING_FIELD` bit in three runs; see the audit above. The
  mode earned its keep.
- `sequence`'s extras fixture does not need the first rect's generator to know
  about them: a separate random process (seeded from the sequence seed) leaves
  the first rect's stream untouched, which is why `--extras 0` reproduces the
  old logs line for line.

### For step 3

- **The combine pass has to live between the offscreen and Render phases of
  the instances** and write the shared buffer for the whole stack; today instance
  0's `mScaled` IS the registered buffer, so each instance's blit reads its own
  `mScaled`. Step 3 must keep the blits reading their own buffers (they
  composite per rect) while the registered buffer becomes a separate one; the
  `NeonRenderer` registration (`mInstances.front()->GetScaledBuffer()`) is the
  one line to move.
- **The per-rect `mScaled` is viewport-wide RGBA16F** (RGB10_A2 on the memory
  branch): four rects hold four of them. The windowed clear keeps the per-frame
  cost low, not the memory; watch it when the combine buffer is added.
- **Dither** (above): decide between per-instance offsets and dithering the
  combined buffer once before step 3 fixes the buffer's format.
- **Disabled rect 0** makes the registered buffer not ready today; with the
  combine pass the rule must be "ready while any rect is enabled".
- **Hosts**: `Config` grew a vector; every host that copies a `Config` per
  frame now copies it (empty: free). The C ABI has no setter for extras yet -
  step 5 of the plan.

## Step 2b - `NeonConfig` is a group of per-rect configs

Written 2026-12-03, uncommitted. An owner decision after step 2: the additive
`Config::extraNeons` shape (rect 0 as `Config::geometry` + `neon`, the rest a
vector) is replaced by a group in the type, so that no rect is special. This
changes the host-visible config only; the renderers, passes and skip keys of
step 2 are the same code, and the default one-rect config is byte-identical to
the baseline again (gate below).

### The shape

```cpp
typedef struct NeonRectConfig { RectGeometry geometry; bool enable = true; /* every per-rect field */ } NeonRectConfig;
typedef struct NeonConfig {
    bool enable = false;                          // the layer
    float resolutionScale = 0.5f;                 // the layer's
    std::vector<NeonRectConfig> rects = std::vector<NeonRectConfig>(1);
} NeonConfig;
```

`Config::geometry`, `Config::extraNeons`, `NeonRect`, `GetNeonCount`,
`GetNeonGeometry` and `GetNeon` are removed. `Config` gained `GetPrimaryRect()`
(const / non-const, `nullptr` when empty), `GetPrimaryRectOrDefault()` (a
static default rect), `GetPrimaryGeometry()`, `GetDrawnNeonRectCount()`
(`rects.size()` clamped to `MAX_NEON_RECTS`) and `IsAnyNeonEnabled()` (layer
`enable` and any drawn rect enabled). `Config::operator==` compares the group
(`NeonConfig::operator==` covers `enable`, `resolutionScale` and the vector;
`NeonRectConfig::operator==` every field, `geometry` and `enable` included).

### Why a group: D2 and D9 by type

- **D2.** In step 2 the scale lived on every rect and the renderer read rect
  0's, documenting that the others were ignored - even while rect 0 was
  disabled, which is why `sequence`'s generator had to keep the ignored field
  equal. Now it is one field of the group: `NeonLayerInputs::resolutionScale`
  is `config.neon.resolutionScale`, whatever the rects do, and there is
  nothing to keep equal.
- **D9.** `enable` is two fields with two meanings, no longer one field read
  two ways: the rect's (`NeonRectConfig::enable`, default true) and the
  layer's (`NeonConfig::enable`, default false, today's meaning). An instance
  draws when `layer.enable && rect.enable`. Releasing buffers and the debug
  strip's "glow visible" test read `IsAnyNeonEnabled()`.
- **No special rect 0** in the type or the renderer: instance `i` is
  `rects[i]`. The only index-0 specials left are deliberate: the other layers
  follow rect 0 (D4, through `GetPrimaryGeometry()`), the shared buffer is
  rect 0's until step 3, and animations and the C ABI address `rects[0]` until
  step 5.

### D10: an empty `rects` is legal

Chosen over "at least one rect, enforced": the type cannot enforce it (a
`std::vector` can always be emptied, a host can assign `rects.clear()`), and
the library has no validation layer, so the contract would only be a promise.
Making empty mean "no neon drawn" costs one rule and makes every consumer
total:

| consumer | on an empty `rects` |
| -------- | ------------------- |
| `NeonRenderer::OnConfigChanged` | keeps instance 0 alive, handed a disabled default rect (it owns the registered `SharedBufferId::NEON` buffer, which is released and not ready); `GetDrawnNeonRectCount()` is 0 |
| droplets, lens flare, spotlight, debug | `GetPrimaryGeometry()` / `GetPrimaryRectOrDefault()`: a default `RectGeometry` / rect, never a null read |
| `IsAnyNeonEnabled()` | false |
| animations (`neon-animations.h`, `FieldBoundAnimation`) | write nothing (`GetPrimaryRect()` is null), read a default; `CaptureBaseline` / `RestoreBaseline` likewise |
| C ABI rect setters (every neon / geometry setter) | return `EL_ERROR_INVALID_HANDLE`, logged ("the neon group has no rect"); chosen over `EL_ERROR_INVALID_PARAMETER` because the argument is fine - the thing addressed does not exist. Nothing in the ABI can empty `rects`, so a C host only meets this through a C++ host that shares the effect |
| C ABI getters | read a default rect |
| `el_effect_set/get_neon_renderer_enabled`, `..._neon_resolution_scale`, the deprecated optimized-renderer shims | the group's fields: work on an empty group |

### The instance's own view: `InstanceConfig`

About 260 uses in `neon-instance.cpp` read `config.neon.X` and
`config.geometry`, and the same-named reads in the tuning mirrors
(`GetGlowMargin`, `getEmissionInputs`, ...) are the code the byte-identity gate
is written against. Instead of rewriting them, `neon-instance.h` defines an
internal adapter: `InstanceConfig { RectGeometry geometry; InstanceNeon neon;
DebugConfig debug; }`, where `InstanceNeon` derives from `NeonRectConfig` and
adds the layer's `resolutionScale` (with an `operator==` over both). The
instance's `OnConfigChanged(const NeonRectConfig &, const NeonLayerInputs &)`
builds it (`neon.enable = layer.enable && rect.enable`), runs the D8 demotion
and the step-2 early-out compare, so the skip keys see exactly the fields they
saw before. The adapter is not public API.

### Animations and the C ABI

- Every preset's `ApplyAt` starts `NeonRectConfig *rect = cfg.GetPrimaryRect();
  if (!rect) { return; }` and writes `rect->X`; one-line baselines read
  `GetPrimaryRectOrDefault()` and restore through the guarded pointer.
  `FieldBoundAnimation` does the same in `writeScalar`, `readScalar`, the
  segment / arc / stop slots and the baseline pair. `AnimatableField` values
  and every `el_*` signature are unchanged. Step 5's target is then "which
  rect `GetPrimaryRect()` returns".
- `lib/capi/el-effect.cpp`: every function that touched a rect field now takes
  `rect` from `effect->config.GetPrimaryRect()` (setters, guarded) or
  `&GetPrimaryRectOrDefault()` (getters). The opaque-cutoff helper became a
  template over the rect type so one body serves both. No export was added or
  changed; `el-deprecated.cpp` is untouched, its `neon.enable` /
  `neon.resolutionScale` being the group's.

### What went where

| file | change |
| ---- | ------ |
| `lib/include/core/config.h` | `NeonRectConfig`, the new `NeonConfig`, `MAX_NEON_RECTS`, `Config` without `geometry` / `extraNeons`, the accessors above |
| `lib/include/renderer/neon-instance.h`, `lib/src/renderer/neon-instance.cpp` | `InstanceNeon`, `InstanceConfig`, `NeonLayerInputs` with the scale, `OnConfigChanged(rect, layer)` |
| `lib/src/renderer/neon-renderer.cpp`, `lib/include/renderer/neon-renderer.h` | per-rect dispatch from `rects`, instance 0 kept for an empty group, docs |
| `lib/src/renderer/{droplets,lens-flare,debug,spotlight}-renderer.cpp` | `GetPrimaryGeometry()` / `GetPrimaryRectOrDefault()` |
| `lib/include/animation/*.h`, `lib/src/animation/field-bound-animation.cpp`, `lib/include/util/segment-utils.h` | the guarded `rects[0]` access |
| `lib/capi/el-effect.cpp` (+ comments in `el-effect.h`, `el-types.h`) | the C ABI mapping |
| `demo/src/*` | `config.neon.rects[0].X` / `.geometry`; `demo-capi` is C-only and was not touched |
| `tools/neon-scale-check/`, `tools/neon-guide-figures/` | same rename; `instances` and `sequence --extras` build the group directly (`RectSpec` keeps the geometry and scale beside the rect so the cases read as before); the CMake detection of `instances` keys on `NeonRectConfig` |

The tools no longer build against a checkout from before the group (they used
to, via the `NEON_SCALE_CHECK_INSTANCES` guard). A "before" number is taken
from that checkout's own tools build, as step 0 did.

### Gate

Release tree, Apple M2 Pro; baseline is the worktree of `1a0d804` from step 0.
Run on the finished 2b tree before it was committed.

| check | result |
| ----- | ------ |
| build, tools on | clean; the one warning is `stb_image_write`'s `sprintf`, as in the baseline; both demos build |
| default config: `check`, `partition`, `shared-buffer`, `clock`, `sequence` | pass |
| default config: `generate --set cover` (306 frames), page images with `--images` (210) and `head.json`, shared-buffer images (144), clock dump (30) | md5-identical to the baseline |
| `neon-guide-figures` (69 figures) | byte-identical to what the baseline commit's own tool writes. 37 of them differ from the images committed in `docs/images/neon-onboarding/` - the committed set was already stale at `1a0d804`, untouched here |
| `instances` (108 cases) | 1728 frames, all byte-identical to N single-rect effects drawn in turn |
| `sequence` default (16 x 90, up to 3 extra rects) | pass: `exact` 0 levels, `normal` 2; 1285 of 1440 frames with extra rects, up to 4 at once; rect isolation 0 failures |
| `sequence --sequences 64 --frames 120 --seed 500 --isolate` | pass: 7680 frames, 5943 with extra rects; `exact` and every `exact-no-*` 0; `normal` 4 (intensity moving, bound 6); rect isolation 0 failures |
| `time` still / hue / intensity, scales 1.0 and 0.5, 11 interleaved rounds | see below: within noise |

The `time` figures need a word. A still frame here is 30-90 us, and every
scene's time sits in one of two bands, about 35-50 us and 80-90 us, in both
builds alike - so a median over rounds lands in whichever band most rounds
hit, and the sum of medians read 1.06 / 1.12 (new / base) on still frames
while a scene's own medians moved both ways by up to 1.8x. The fastest run of
each scene does not have that problem:

| mode | sum of per-scene minima, base -> new (ms), scale 1.0 | scale 0.5 |
| ---- | ---------------------------------------------------- | --------- |
| still | 0.464 -> 0.476 (1.026) | 0.473 -> 0.487 (1.030) |
| hue | 2.514 -> 2.561 (1.018) | 1.901 -> 1.918 (1.008) |
| intensity | 1.433 -> 1.448 (1.010) | 0.917 -> 0.918 (1.000) |

About 1 us per still frame, if it is anything. Nothing on the per-frame path
copies a config: the instances read their own `mCurrentConfig`, the rect is
copied into it only in `OnConfigChanged` (which a still frame never calls),
and `GetPrimaryRectOrDefault` / `GetPrimaryGeometry` return references.

### For step 3

- Nothing in the config is left for step 3 to change: the combine pass reads
  `rects` through `NeonRenderer`, which already hands each instance its rect.
  "Ready while any rect is enabled" (step 2's note) now also has to cover the
  empty group, whose instance 0 is a disabled placeholder.
- Step 5's target index is one field (which rect `GetPrimaryRect()` and the C
  handle address); the empty-group error mapping above is where a target index
  past the end must land too (`EL_ERROR_INVALID_PARAMETER` would then be the
  right code for an index, `INVALID_HANDLE` for an empty group).
- `NeonConfig`'s default has one rect with `enable = true`: a host that
  resizes `rects` to add one gets a rect that is drawn the moment the layer is.

## Step 3 - the combined shared buffer

`SharedBufferId::NEON` keeps its contract word for word and now holds every
rect that draws, back to front, premultiplied over. Built on `01b0761`; the
gate was run in a Release tree on an Apple M2 Pro against a worktree of that
commit.

### What went where

| piece | where |
| ----- | ----- |
| the combine shader: one `texelFetch`, nothing else | `lib/shaders/neon-combine.frag`, listed in `lib/CMakeLists.txt` (both lists) and `shaders.h.in` |
| its program, built lazily | `NeonPrograms::combine`, `EnsureCombineProgram` (the twelfth program; `PROGRAM_COMBINE`) |
| which buffer the slot holds, the combine pass, its skip | `NeonRenderer::updateSharedBuffer`, `registerShared`, `renderCombinePass`; members `mCombined`, `mRegistered`, `mCombineKey` |
| the combined buffer's format tiers | `NeonInstance::MakeSharedBuffer`, so it and `mScaled` cannot differ (`SCALED_FORMATS` stays private to the instance .cpp) |
| each instance's write window | `SharedBuffer::GetWriteWindow()` (the last `BeginWrite` window, `mDirty`) - the only addition to `SharedBuffer` |
| the verification bit | `NeonBypass::COMBINE` (`1u << 8`), in `EXACT` and `ALL` (`0x11f`, `0x1ff`) |

### The shape of a frame

`NeonRenderer::RenderOffscreen` runs every instance's own `RenderOffscreen`
as before, then `updateSharedBuffer`:

1. The instances that drew are the ones whose `mScaled` `IsReady()`. That is
   the buffer's own account (a disabled rect releases it, the layer off,
   `opaqueOnly` or a failed pass mark it not ready), so the renderer keeps no
   second notion of "enabled" that could drift from it. This is also what fixes
   the step-2 defect: a disabled rect 0 no longer hides a drawing rect 1, and
   the empty group (instance 0 a disabled placeholder) is simply "none drew".
2. Two or more: the slot is pointed at `mCombined` and `renderCombinePass`
   draws it. One: that instance's own `mScaled` is registered - whichever
   index it has - and nothing is drawn or allocated, so a one-rect frame is
   byte-identical to `01b0761` (gate below). None: the placeholder (instance
   0's, not ready) is registered.
3. `Render` stays the instances' blits, each from its own `mScaled`. They
   cannot read the combined buffer: the cut and the cutoffs are per rect and
   applied at full resolution in the blit (plan section 4).

The combine pass restores the framebuffer, viewport and scissor it was handed
(`RenderTargetState`, `NoScissorScope`) and hands back the blend state a frame
of this layer leaves (`GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA`): the layer's
`RenderOffscreen` ends with that on every path, not only the combine's.

### Choices the plan did not fix

- **The window is the draw's viewport.** Each rect's write window is drawn by
  setting `glViewport` to it and drawing the NDC quad, so only those texels are
  rasterised and `gl_FragCoord` stays in the buffer's own texel coordinates -
  `texelFetch(ivec2(gl_FragCoord.xy))` reads the same texel it writes. No
  scissor (which would need the host's state handled twice), no vertex data per
  rect, and the same program, vertex array and identity `uMVP` as the emission
  pass. The window is `mDirty`, the window of the LAST write, so for a rect that
  did not redraw this frame it is still the window its image occupies.
- **The skip key is the buffers' versions, not a list of inputs.**
  `CombineKey` is each drawing instance's buffer pointer and `GetVersion()`, in
  z-order, and the viewport. Pointer plus version covers "an instance's version
  moved", "the set or order changed" (a rect added, removed, reordered, toggled)
  and a reallocation; the viewport is in it for completeness (a resize moves
  every version anyway). A key that omits the versions was planted as a defect
  (see the gate): `sequence` `exact` failed 305 frames, `instances` failed from
  frame 1 and `shared-buffer` failed - the three see it.
- **`NeonBypass::COMBINE` is a bit no instance reads.** It lives in
  `NeonBypass` so `sequence`'s existing machinery (`forced` = ALL, the
  `exact-no-*` / `normal-no-*` isolating runs, `--isolate` names) picks it up;
  `BypassName` got its name and the `exact-no-*` loop now tests membership in
  `EXACT` instead of counting up to it (the old bound `<= EXACT` would have
  walked the approximate bits once `EXACT` stopped being a contiguous 0x1f).
  `CLEAR` also applies to the combined buffer (`ForgetContents` before its
  `BeginWrite`): the combined buffer is a shared buffer written through the
  same windowed clear, and its stale-texel failure would look exactly like a
  `CLEAR` one.
- **Release on the way back.** Fewer than two drawing releases `mCombined`
  (`mCombinedLive` says one was attempted, so the idle frame costs a bool).
  Memory for a single rect is therefore exactly what it was; the combined
  buffer's RGBA16F viewport-wide cost (4.1 MB at 1080p and 0.5) appears only
  while two or more draw and is the cost the plan's step 4 weighs against the
  instances' own buffers.
- **Failure.** A combine that cannot draw (the program does not build, no
  format allocates) marks the combined buffer not ready and leaves every rect's
  own frame as it was: a reader sees no neon image, the blits are unaffected.
  The key is invalidated so the next frame tries again; a program that failed
  to build is, as everywhere in `NeonPrograms`, never retried.
- **`Render` without `RenderOffscreen`.** A host that calls only `Render` got
  each instance's own offscreen phase run from the instance. The combine is the
  layer's, so `NeonRenderer::Render` now runs the layer's `RenderOffscreen`
  itself (and not twice: `mOffscreenDone` and the viewport it ran for) - the
  instances then find their phase done.
- **Registration.** `mRegistered` is the buffer the slot holds, `registerShared`
  does `Unregister` then `Register` (the registry refuses a second buffer in a
  held slot) and logs the change once, at INFO. If the registry refused the
  first claim (a second neon in one effect) the layer never touches the slot.
  `Initialize` still claims it for instance 0's buffer, so a reader that looks
  before the first frame finds the placeholder, as before.
- **Dither: unchanged.** The shared buffer is undithered by contract, so this
  step does not decide the dither question; each rect's blit and ring still add
  their own noise to the frame, and two overlapping tails still carry the
  correlated grain measured in step 2 (3-3.8x the noise of one tail, against 2x
  for independent noise). The proposal stands as written there: a per-instance
  offset in `neonDither` (a `uDitherOffset` in the three dithering programs,
  instance 0's 0). The combine does NOT make it moot after all: the frame is
  composited from the blits, not from the combined buffer, and dithering the
  combined buffer would be option 2 of plan section 3.

### Gate

Release, Apple M2 Pro, baseline the worktree of `01b0761`. Logs are compared
with wall-clock lines removed.

| check | result |
| ----- | ------ |
| build, tools on | clean (the `stb_image_write` `sprintf` warning as in the baseline); `edge-lighting-demo` and `edge-lighting-capi-demo` build |
| one rect: `check`, `partition`, `clock` | pass; logs identical to the baseline's |
| one rect: `shared-buffer` | the first 32 lines of the log (every single-rect cell) identical; the 144 buffer images md5-identical; the multi-rect half is new |
| one rect: `generate --set cover` (306 frames) | md5-identical; `diff --max 0`: 0 pixels differ |
| one rect: page images (`--images`, 210 files with `head.json`) | md5-identical |
| one rect: `sequence --extras 0` | pass; log identical but for the bypass masks printed as three hex digits now |
| `PassRecorder` on one rect | no `Pcombine` draw on any recorded frame of the switching steps with fewer than two rects drawing (one rect, rect 0 off, one rect at index 1, none); the single-rect scenes are not recorded, but the one-rect frames and buffers are byte-identical to the baseline's, which has no combine |
| `instances` (108 cases) | 1728 frames byte-identical to N single-rect effects; the shared buffer against the N single-rect buffers combined on the CPU (back to front, premultiplied over, in double): 1728 frames, worst error 0.685 of the half-float tolerance (4e-3 relative + 1e-5), none outside it |
| `shared-buffer`, several rects | 0+3, 9+10 and 1+4+3 (two and three rects) at 1.0 / 0.5 / 0.25, still and hue: ready, line light of the lowest rect 0.960-0.999 of the frame's (bound 0.9), no still frame moves the version or draws a combine, the hue cells redraw (9 of 9) |
| `shared-buffer`, switching | one, two, one, rect 0 off + rect 1 on, two, both off, empty group, rect 1 alone, two: ready as the rects say, 0 combine draws on every held frame, 2 on every change to two rects and 0 on every change to fewer, 0 differing texels against a fresh effect (against the lone rect at index 0 for the single-rect states) |
| `sequence` default (16 x 90, up to 3 extra rects) | pass: `exact` 0 levels, buffer 0; `normal` 2 (buffer 1); rect isolation 0 failures |
| `sequence --sequences 64 --frames 120 --seed 500 --isolate` | pass: 7680 frames, 5943 with extra rects; `exact` and every `exact-no-*` (now including `exact-no-combine`) 0; `normal` and every `normal-no-*` 4 (intensity moving, bound 6) / 2 held |
| planted defect: the combine key without versions | `sequence` fails (`exact` 305 frames), `instances` fails from frame 1, `shared-buffer` fails; reverted |

The `normal` run's buffer column reads 4 where the frame reads 4: the same
frames, the intensity moving (bound 6), as in step 2.

### Cost

`time --mode still|hue|intensity`, one rect, scales 1.0 and 0.5, 9 interleaved
rounds against the baseline, sum of per-scene minima (ms):

| mode | scale 1.0, base -> new | scale 0.5 |
| ---- | ---------------------- | --------- |
| still | 0.492 -> 0.495 (1.006) | 0.527 -> 0.492 (0.934) |
| hue | 1.997 -> 2.052 (1.027) | 1.736 -> 1.774 (1.022) |
| intensity | 1.128 -> 1.120 (0.993) | 0.900 -> 0.892 (0.992) |

Within noise on every mode but hue, where 2% is what a per-frame pass over the
instances (a vector of the drawing ones, a pointer compare) could cost; a still
frame is unchanged at about 0.07 ms a scene.

`instances --time`, min of 5 runs of 300 frames, frame time of one effect
holding N rects (ms), this tree against the baseline's (no combine):

| rects | still 0.5 | hue 0.5 | intensity 0.5 | hue 1.0 | intensity 1.0 |
| ----- | --------- | ------- | ------------- | ------- | ------------- |
| 1 | 0.018 / 0.017 | 0.122 / 0.124 | 0.066 / 0.066 | 0.126 / 0.126 | 0.066 / 0.065 |
| 2 | 0.042 / 0.040 | 0.241 / 0.217 | 0.124 / 0.098 | 0.247 / 0.212 | 0.133 / 0.104 |
| 3 | 0.054 / 0.045 | 0.325 / 0.303 | 0.159 / 0.130 | 0.374 / 0.332 | 0.237 / 0.183 |
| 4 | 0.077 / 0.076 | 0.424 / 0.388 | 0.192 / 0.167 | 0.597 / 0.501 | 0.366 / 0.262 |

The combine costs about 0.02-0.04 ms a frame at 0.5 while rects change (one
draw per rect, in effect the driver's per-draw cost and a reduced-resolution
copy over the glow windows), up to 0.1 ms with four 1.0-scale rects whose
windows are big; it costs nothing on a still frame, which is the point of the
skip (0.077 vs 0.076 at four rects). One rect pays nothing. The runs are noisy
at this scale (the `in turn` column, which is the same in both trees, moves by
up to 0.1 ms between them at 4 rects 1.0 hue), so read these as the order of
magnitude: a hundredth to a few hundredths of a millisecond on an M2 Pro,
against 0.1 ms a rect for the glow itself. Not measured on the AMD Radeon Pro
5300M, where the plan's section 8 risk (one program drawing several targets)
was meant to be timed.

### Surprising

- The first run of the new `shared-buffer` multi-rect half passed with no
  change needed, so it was given teeth before it was believed: the key-without-
  versions defect above fails all three tools.
- `EXACT = 0x1f` had been read as a count by `sequence` (`bit <= EXACT`), not
  as a mask. Adding a ninth bit (`COMBINE`, `0x100`) made `EXACT` 0x11f and the
  loop would have named the approximate bits as exact skips.
- The worst error of the combined buffer against the CPU's combination is 0.685
  of the tolerance, i.e. 2.7e-3 relative: more than one half-float rounding
  (4.9e-4), consistent with the three or four roundings of a blend into a
  half-float target. The tolerance was set before the run and not touched.

### For step 4

- **The combine reads each instance's `mScaled` through its write window.**
  Step 4 shrinks those buffers to the instances' regions: the combine then has
  to map a window in the viewport's texel grid to the region's (a buffer
  offset in the `texelFetch`, still 1:1), and `GetWriteWindow` stays in
  viewport coordinates or gains the region origin - decide there. The single
  rect keeps the viewport-wide buffer it shares, so the registration of the
  drawing instance's own buffer is untouched.
- **`CombineKey` already includes each buffer's identity**, so a region
  reallocation (a new texture, a version bump) redraws the combine without a
  new rule.
- **Memory**: with two or more drawing there are N viewport-wide `mScaled` plus
  the combined buffer (N + 1 buffers). The plan's step 4 takes it down to
  regions plus one; measure the combined buffer's 4.1 MB at 1080p / 0.5 against
  the saving.
- **Dither**: still open, as above.
- **AMD**: time the combine and the N-targets-per-program case on the 5300M.

