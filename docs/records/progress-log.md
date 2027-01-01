# Progress log

Dated entries, newest first: what changed, what was measured, what was decided,
and what is open. Each entry names the commits it covers; the headers under
`lib/include/` stay the source of truth, and the topic documents linked here
hold the detail.

## 2027-01-01 - Performance review: colour changes and two uploads

A performance review of `d6951530` on an M2 Pro. Fixed: I158, I159 and I88
([`review-findings.md`](review-findings.md#items-i158-and-i159-the-2027-01-01-performance-review)).
What a host sees is in
[upgrade notes section 36](../guides/upgrade-notes.md#36-colour-changes-keep-the-glows-fields-2027-01-01).

Release, GPU saturated, medians of five interleaved rounds, in microseconds:

| case | 1080p | 4K |
| ---- | ----- | -- |
| a stop edited every frame, one rect, the frame | 1332 -> 185 | 1224 -> 495 |
| five lamps swinging, `SetConfig` alone | 88 -> 15 | 480 -> 14 |

Most of the first row at 1080p is the upload's wait, which a frame paced at 60 Hz does not
have; the fields alone gave 1.7x at 1080p and 1.5x at 4K in the prototype. Hue frames are
unchanged.

ctest passes 741/741 and every GL gate but `time` and `notch` passes; the 306 images of the
cover set and the 133 presets are identical to a build of `d6951530`, and so are the
spotlight's and the flare's digests. `sequence --scripted` has a new case, stops edited
every frame.

Found and left: the first frame with a second rect compiles seven programs (54 to 63 ms);
eight or more rects under a rotating hue cost 0.6 to 1.3 ms of CPU, by render-pass count;
the lens flare at its default scale of 1.0 is the dearest layer.

## 2026-12-29 - Second audit: two jumps

An audit of `ac5ebcd3` found V48 and V49, both fixed
([`review-findings.md`](review-findings.md#items-v48-and-v49-the-second-2026-12-29-audit)).
What a host sees is in
[upgrade notes section 35](../guides/upgrade-notes.md#35-a-closing-arc-and-the-flare-on-a-collapsed-side-2026-12-29).

ctest passes 720/720 and every GL gate but `time` and `notch` passes; the 306 images of the
cover set are identical to a build of `ac5ebcd3`. 14 of the 133 presets differ, as meant:
each runs `MakeOutlineTracer` or `MakeOutlineCollapse`, and only in frames whose arc is
within a feather (14 px) of closing. A stored preset baseline must be regenerated.

## 2026-12-29 - Audit: a negative animated size, and the empty group's phase

An audit of `b2635f60` found I157 and V47, both fixed
([`review-findings.md`](review-findings.md#items-i157-and-v47-the-2026-12-29-audit)).
What a host sees is in
[upgrade notes section 34](../guides/upgrade-notes.md#34-a-negative-animated-size-and-a-rect-added-to-an-empty-group-2026-12-29).
Both came from comparing an effect with a long history of random edits with a fresh one
given the same config, about 26,000 times.

ctest passes 718/718 and every GL gate but `time` and `notch` was run and passes; all 133
presets and the 306 images of the cover set are identical to a build of `b2635f60`.
`instances` has a new recovery case for V47.

## 2026-12-28 - Audit: animated values past a field's range

An audit of `c1472c7d` found V45, V46 and I154 to I156, all fixed
([`review-findings.md`](review-findings.md#items-i154-to-i156-v45-and-v46-the-2026-12-28-audit)).
What a host sees is in
[upgrade notes section 33](../guides/upgrade-notes.md#33-animated-values-out-of-range-and-a-copied-shapes-id-2026-12-28).
Four of the five need an animation: `SetConfig` clamps a value to its field's range, the
per-frame pass only replaces NaN and infinity.

ctest passes 716/716. `check`, `mirrors`, `sequence` (random and scripted), `instances`,
`spotlight-reuse`, `animation-target`, `shapes`, `host` and `context-loss` pass; all 133
presets and the 306 images of the cover set are identical to a build of `c1472c7d`.
Not changed: an animated value of 1e9 and up can still give NaN pixels.

## 2026-12-27 - Comments cleaned up, and the review's findings fixed

The comments and Doxygen of `lib/`, `tests/`, `tools/` and `cmake/` are shorter: they keep
the rule, the reason and what must change together, and drop history and repetition. The
code with its comments stripped did not move, nor did the generated shaders.

The read that went with it found V44 and I147 to I153, all fixed
([`review-findings.md`](review-findings.md#items-i147-to-i153-and-v44-the-2026-12-27-review)).
What a host sees is in
[upgrade notes section 32](../guides/upgrade-notes.md#32-an-hsv-blend-across-red-and-three-small-fixes-2026-12-27).

ctest passes 710/710. `context-loss`, `shared-buffer`, `wrap`, `check` and
`animation-target` pass; all 133 presets and the 306 images of the cover set are identical
to a build of `9a0a8a1e`, so none of them showed the magenta texel (V44).

## 2026-12-26 - Sampler precision on ES, and one effect per animation

V39 and I92 are fixed and I13 is closed as already fixed
([`review-findings.md`](review-findings.md#v39-i92-and-i13-closed-on-2026-12-26)); what a
host sees is in
[upgrade notes section 31](../guides/upgrade-notes.md#31-an-animation-belongs-to-one-effect-2026-12-26).

- **V39 is set in the generator, not in the shaders**: GLSL 3.30 has no precision
  statement for a sampler, and a new shader could forget it. Desktop sources are
  byte-identical, so no desktop pixel can move; the 30 ES programs compile under
  WebGL2. **Open: the look and the cost on a device**, which the owner checks.
- **New checks**: ctest `shader-preprocessor` holds the ES prologue, `shader-rules`
  refuses a sampler type it does not cover, `animation-owner-test` the attachment.

ctest passes 694/694, and all 133 presets match the build before.

## 2026-12-26 - Positions wrap, and a time that is not finite is refused

An audit of `8262c0e8` found four faults that every gate had passed. Three are fixed
(V42, V43, I145) and the fourth, a group's play state, is left as it is by the owner's
decision (I146):
[`review-findings.md`](review-findings.md#items-i145-i146-v42-and-v43-the-second-2026-12-26-audit).
What a host sees is in
[upgrade notes section 30](../guides/upgrade-notes.md#30-positions-outside-one-lap-wrap-2026-12-26).

- **New gate, `wrap`**: a light moved by whole laps draws the same frame. It failed 58
  times on the tree before. No other gate moved a light outside one lap.
- **In range nothing moved**: the 306 images of the cover set are byte-identical to a
  build of `8262c0e8`, and so are 132 of the 133 presets. The other,
  `rv.arcwipe.restore.0arc`, sets an arc's start to 4, which used to be dark.

ctest passes 687/687 and the GL gates that read these paths pass.

## 2026-12-26 - The second audit's findings fixed

A read-only audit of the merged tree (`7c3ff81a`) found seven faults; all are fixed
(owner: "fix all seven"), one commit each but the first two, which share a guard:
I139 to I144 and V41 in
[`review-findings.md`](review-findings.md#items-i139-to-i144-and-v41-the-2026-12-26-audit).
What a host sees is in
[upgrade notes section 29](../guides/upgrade-notes.md#29-a-host-may-set-up-before-gl-and-leave-gl-state-set-2026-12-26).

- **The two serious ones** were GL calls before `Initialize`, from `OnConfigChanged`
  and `Update`: a crash with glad not loaded, and a neon without its colours, with no
  error, when it was loaded and no context was current.
- **The host's leftovers are cleared rather than documented**: a sampler object where
  a texture is bound, the pixel-transfer state round every upload, allocation and
  readback ([why](../guides/internals.md#what-a-host-leaves-bound)). I83 keeps only
  the question of restoring bindings, which needs a device.
- **New in the `host` gate**: the `left ...` cases, whole frames under each leftover.
  They fail on the tree before.

The 306 images of the cover set and all 133 presets are byte-identical to a build of
`7c3ff81a`; the droplets, compared apart, moved 3 bytes of 44 million by one level.
ctest passes 680/680, every GL gate passes, the 654 unit tests are clean under the
address and undefined-behaviour sanitizers, and 30 new fuzzer seeds, 10 with failing
allocations, show no stale frame. Not timed: the one extra GL call per texture bind.
V41 has no automatic check, since no GPU here shows it.

## 2026-12-26 - The deep review's findings fixed

A read of the whole tree, a config fuzzer and the sanitizers (2026-12-25) found
three ways a host could hang or crash the library and five smaller faults. All eight
are fixed (owner: "fix them all"), each in its own commit: I131 to I138 in
[`review-findings.md`](review-findings.md#items-i131-to-i138-the-2026-12-25-review),
and what a host sees in
[upgrade notes section 28](../guides/upgrade-notes.md#28-bad-input-is-refused-where-it-used-to-crash-or-hang-2026-12-26).

- **The three serious ones** needed unusual input, not a broken host: very bright
  settings that the field table allows (a freeze), a config change between the two
  render phases by a host that drives `NeonRenderer` itself (freed memory), and an
  animation group added to itself (stack overflow).
- **The sum's buffers are allocated before the rects are shaded.** The first plan was
  only to retry a refused allocation. That would have dropped the glow for a frame at
  every retry, since a rect shaded in linear light that nothing can add is not
  drawable. Asking first removes that frame for the original failure too.
- **New gate section**: `instances --recovery-only`, about two seconds. It crashes on
  the tree before I132 and fails when I136's retry is taken out.

Nothing in range moved: the 306 images of the cover set and all 133 presets are
byte-identical to a build of `f97c8cce`. ctest and all the GL gates pass, the
inputs that hung or crashed return, and nine fuzzer seeds with extreme values
(seed 5 is the one that hung) stay within 2 levels of a fresh effect.

## 2026-12-25 - One header root

`lib/internal/` folded into `lib/include/` at the same relative paths and the
`edge-lighting-internal` target removed (owner). No include line changed. The
GL-free rule E2 introduced is now by folder, one regex in `lib/CMakeLists.txt`
that both header gates read; `gl-kit-host` compiles every header in one file.
Found on the way: built standalone, `neon-scale-check` had not compiled since
`config.h` was split (its `Shape` probe read that one file) and dropped
`batch-reference` silently; the probes now search every header. What a host
changes: [upgrade notes section 26](../guides/upgrade-notes.md#26-one-header-root-2026-12-25).

### Fewer headers

99 -> 88 headers, `renderer/neon/` 30 -> 20 (owner: the tree felt fragmented).
The seven `neon-geometry-*.h` parts are three files, the coverage table's four are
one, `mesh-upload.h` and `neon-instance-retry.h` (one function each) sit beside
`NeonDetail::Mesh` and `NeonRenderer`, and `gl/texture.h` is in `texture-2d.h`.
Why: every source included the whole family, so the split cost files and hid
nothing. The include lists copied when the neon sources were split are cut to what
clangd's include checker says each uses, 315 -> 122 lines, and `neon-geometry.h`
takes `neon-rect-types.h` instead of all of `neon-instance.h`. No function body
changed. Cover set byte-identical, ctest 646/646, `check`, `uniforms`, `mirrors` and
`context-loss` pass.

### Fewer sources, and the spotlight's strips on their own

`lib/src` 46 -> 43 files. `neon-instance-ensure.cpp` and `-render.cpp` are back in
`neon-instance.cpp`, `neon-inputs-geometry.cpp` in `neon-inputs.cpp`,
`neon-rect-keys.cpp` in `neon-rect-state.cpp`: small pieces apart from the file they
belong to, each result under 440 lines. The other way, `spotlight-renderer.cpp`
(947 lines, the one source past the 800-line ceiling) gave its strip solve to
`spotlight-strips.{h,cpp}`, GL-free, with the 224-line `buildStrips` cut into five
functions. That made the grid check, until now run by hand, a CPU test: no lamp
writes more than its share of half an 8-bit step outside its strip. Spotlight
digests and the cover set byte-identical, ctest 652/652.

### Tests and tools: same treatment

`neon-scale-check` had its weight in two files. `sequence.cpp` (2455 lines) is now the
runs and their judging (850), with the random sequences, the hand-written ones and the
isolation checks each in a file of their own (`sequence-random.cpp`,
`sequence-scripted.cpp`, `sequence-isolation.cpp`): both kinds of sequence are plain
lists of steps, so one function draws either. `main.cpp` (1210 -> 122) is the log filter
and a table of modes; `generate` and `check` are `page.cpp`, `time` is `time.cpp`, `diff`
is `cover-diff.cpp`. Eighteen headers of one declaration each are one `modes.h`, and the
frame comparison, the hash, the still-frame timing, the buffer probe and `MakeRect`,
which two to five modes each had a copy of, are in `harness` or `instances-common.h`.

The tool no longer builds standalone against another checkout (`-DEL_ROOT`). It took
probes of old headers, a table of renamed ones, a second `config-shapes.h` and some
sixty `#if`s, which every header move had to keep in step. What is lost: today's checks
cannot run against older code. Each older commit still has its own tool, and the README
says how to compare two. `presets diff --legacy-paths` stays: it reads recorded results
from before E1, not old code.

In `tests/`, the GL stubs and the log capture two files each had a copy of are in
`test-helpers.h`, and the README names all files (fourteen were missing), grouped.

### Preset baseline re-recorded

`presets diff` had failed on five `target.*` frame hashes since C3 without anybody
saying so. Cause proven by building the commits on either side: `3b0c5bb8` (glows add)
and `dfe1f4cf` (crossing tiles) moved them on purpose, every config identical. The new
baseline is `gate-baselines/presets`; the pre-E1 one is kept as `presets-pre-e1`.

### Shaders by layer

`lib/shaders/` was 42 files side by side, 27 of them the neon's. They now sit in the
folders `lib/include/renderer/` and `lib/src/renderer/` already use, each chunk with the
programs that include it: `neon/`, `droplets/`, `lens-flare/`, `spotlight/`, `debug/`.
The vertex stage all five layers draw with stays at the top. The generated constant drops
the folder; the generator refuses two programs of one file name.

Two files whose names had stopped being true were renamed: `neon.vert` is `quad.vert`
(`QUAD_VERT_SRC`), since it is every layer's, and `black-rect.frag` is
`neon/neon-fill.frag` (`NEON_FILL_FRAG_SRC`), since the fill has any colour and the code
calls it the fill. Older entries here keep the old names. The 30 generated programs are
byte-identical but for comments naming the two files.

### Documents

- The status lines said "nothing built" of work that is: the redesign plan (phases A to
  F), the batch plan (C1 to C6; C7 needs other GPUs), the multi-rect steps and the render
  kit. The index listed five of them as proposals.
- `review-findings.md`'s open items hold only open ones. I86, I90 and I93 were fixed, I91
  went with the C ABI, I83 is cut to what D4 left, V39 has an entry of its own, and the
  audit's closed items moved under "What is left".
- `docs/perf/` held one file, now in `docs/design/`. The upgrade notes' table of removed
  C functions is a pointer to git.
- `CLAUDE.md` went from 180 KB to 25 KB. It is read whole into every session, and most of
  it was mechanism and measurement. That text moved, unedited but for headings and links,
  to [`internals.md`](../guides/internals.md); what stayed is each rule and a link to its
  section. A rule nobody can find is lost, so the split was checked line by line: every
  old line is in one of the two files, but for the document list (the index has it) and
  the setup steps, which were reworded.

### CMake for a host

The library is only ever used through `add_subdirectory`, and nothing tried it. A small
host failed to compile (no C++17 on the target), compiled the headers at another log level
than the library, and could not configure when it added the root (the demo's paths, a
forced build type). `lib/` alone built at `-O0`. The settings now sit on the target or
behind a top-level check, and three `host-project-*` tests, seen to fail first, hold it.
See [`internals.md`](../guides/internals.md#inside-a-hosts-build).

Smaller things in the same files: one `el_add_python_gate` registers every Python gate,
and the "these gates would not exist" error is built from the ones it skipped instead of a
second hand-kept list; ImGui is one target for the demo and the panel test, so the demo's
warning flags no longer reach it; the unused static GLFW libraries are deleted.

### Header comments

Every header read and its comments cut to what a thing means, its contract,
units, warnings and what must change with it: 7204 -> 5713 comment lines, no
code changed. Corrected on the way: the opaque fill was said to fall back from
its clear to a fullscreen quad (never, since D4), `NeonPrograms` to hold twelve
programs (eighteen), and several comments cited removed documents. Finding ids
are gone from the headers, but for three pointers into the findings document.
Measurements that stood nowhere else moved to
[tuning notes](../design/tuning-notes.md), "Neon geometry" and "Strip rebuild".
Cover set byte-identical, ctest 646/646.

### Source comments

The same for `lib/src/`: 3315 -> 1885 comment lines, no code changed. A comment
there now says the rule, the reason and what must change with it; history and
finding ids are left to git and these records. Eight blocks held a measurement or
a rejected alternative worth keeping whole and moved verbatim to
[source notes](../design/source-notes.md). Cover set byte-identical, ctest
646/646.

### Shader comments

The same for `lib/shaders/`: 3167 -> 1833 comment lines, no GLSL changed (every
file equals its predecessor once comments are stripped). `neon-shade.glsl` points at
[neon-frag notes](../design/neon-frag-notes.md), which already held its history;
the measurements the other shaders carried moved verbatim to the source notes.
`black-rect.frag` still described the fullscreen quad and the depth / stencil
route the fill no longer has; it now says those modes are a clear. Cover set
byte-identical, ctest 646/646, `check`, `uniforms` and `host` pass.

## 2026-12-23 - NeonInstance shrunk

1d99640..92067ec, a pure refactor (the batch plan has the note): one rect's
state is `NeonRectState`, the passes are `NeonPasses` free functions, and the
5946 lines of `neon-instance.{h,cpp}` are 18 files of at most 655. Every output
byte-identical to before; timing unchanged. `cpp-design.html` names the new
functions; CLAUDE.md says where each part went.

## 2026-12-23 - Phase F, C6: sixteen rects

Built (a29742a, 2254d36, 1def351; the plan's C6 note has the detail).
`MAX_NEON_RECTS` is 16 (owner). The backmost four drawing rects sum; each
later one composites over them the pre-C3 way, so a fifth rect no longer
switches the first four back to over-compositing. 1-4 rects unchanged on every
gate; 5-16 within 1 level of the four's effect with single-rect effects drawn
over it. 16 rects: 49.8 MiB at 1080p, 142 at 4K (scale 0.5); hue frame 2.74 ms
at 720p on the M2. Open: C7 (AMD and the device), `NeonInstance` not shrunk.

## 2026-12-23 - Phase F, C5: the multi-rect passes skip what did not move

Built (7bc6e5f, fc695d1; the plan's C5 note has the detail). The crossing tiles
are keyed per rect and the resolve re-sums only the windows of rects whose
buffers changed. Exact: every sequence digest equals C4's, one rect
byte-identical. New `sequence` assertions (failing on C4, passing now) hold a
still frame to no offscreen pass and a still rect's area out of another rect's
redraw. Still frame with two crossing rects 0.128 -> 0.105 ms (CPU 0.112 ->
0.030); one of four rects animating at scale 1.0, 0.477 -> 0.353 ms on hue.

## 2026-12-23 - Phase F, C4: full-resolution light where rings cross

Built (dfe1f4c, ef1b8a5; the plan's C4 note has the detail). Where two rects'
edge rings cross, the ring that draws the pixel used to read the other rect's
light from its reduced window, so that line went soft for a ring's width. Each
rect now shades its ring's crossing pieces at full resolution into a small
offscreen atlas the rings read. Crossings within 1.16 levels of the
full-resolution sum (29-160 with the tiles off); one rect byte-identical; new
default sequence baseline `seq-default-c4.log`. Cost: the tiles redraw every
frame, so a still frame with two crossing rects went 0.095 -> 0.137 ms. Keying
them is the first step of C5.

## 2026-12-22 - Phase F, C3: overlapping glows add before one tone map

Built (7517080, 3b0c5bb, d2e3713, 895b879, 3f4261c; the plan's C3 note has the
detail). With two or more rects drawing in half float, each rect writes its
linear emission, a resolve sums them and tone-maps once into the shared buffer,
the blit and the rings mask each rect's share. The atlases C2a showed buy no
time were not needed: C3 sums the rects' own region buffers. Two mask formulas
were built and rejected on their pictures (a black outline along cut edges, then
a dark column at soft edges); the one kept treats a mask as the chance its rect
is there and is monotone by construction. One rect: byte-identical on every
gate. Several: new `batch-reference` gate, multi-rect `partition`; the five
two-rect presets and the default `sequence` digests move by design (new
baseline `seq-default-c3.log` beside the old). Two to four rects cost 1.6-1.9x
on still frames, 1.02-1.16x hue, 1.26-1.4x intensity. Open: over four drawing
rects fall back to over-compositing, half-float blending on the device, ring
crossings (C4).

Correction to the C2a entry: the shader-outputs page never stretched the
coverage table (its images keep their aspect at CSS width 100%); fe6ac3b caps it
at twice its size instead.

## 2026-12-21 - Phase F, C2a: pass-major offscreen frame, one emission atlas

Built (470a2ba, 48cf85d, with `neon-scale-check render-passes` in 950fb64,
5d313b4, 83b348f): the instances' offscreen work runs pass by pass across the
rects, and the emission tables share one atlas bound once. Byte-identical on
every gate. A profile first put the per-rect CPU in the driver's draws and
render passes; the measurement after shows the render passes are not it (16
rects under hue 2.655 -> 2.642 ms, 83 -> 53 target binds). Decided by the
numbers: the gather / coverage / field atlases (C2b-C2d) are not built for
render passes alone; the open choice is one draw per pass kind versus going
straight to C3. Also fixed: the shader-outputs page drew the coverage table
stretched 3x (4c4cfea); the onboarding figures were regenerated (4b69643).

## 2026-12-21 - Phase F, C1: the per-rect shade values in a uniform block

Built (96dd62c, 76ea31e, 53fc28e; the plan's C1 note has the detail): 21
per-rect values in a std140 `RectBlock` read through one accessor, three
buffers per instance (glow, ring, gather), the pass-level `uMVP`,
`uResolutionScale` and `uBlitOwnsCut` left plain. `uniforms` now checks the
block's layout against the driver; `PassRecorder` reads a rect's size from the
block. Byte-identical on every gate, including `sequence --digest`, cover,
presets and the guide figures against the parent build. Timing unchanged on the
M2, so F0's per-rect CPU cost lives elsewhere. Not done: a device compile, AMD.

Found on the way: the committed `docs/images/neon-onboarding` figures differ
from a fresh `neon-guide-figures` run in 37 files, in the parent build too, so
some earlier change was never followed by a figure regeneration.

## 2026-12-20 - Phase F planned; F0's desktop evidence

Phase F (F9, more than four rects or the notch where hues cross) is planned in
`docs/design/neon-batch-plan.md` (eb218bc): a step F0 that decides on evidence,
the cheaper option per trigger, and the batched neon in stages. F0's desktop
half is built (tools only: `neon-scale-check notch`, `instances --grid N`;
2a1eed6, 0d73815, 5b52978) and its results are the plan's section 3.1.

- The notch: today's over-compositing differs from the summed ideal by up to
  233 levels (red under green), 99th percentile 33-132 levels over the overlap
  on the four scenes. The visible effect is the front glow fogging every back
  line it covers, not only the crossings. At the cores over keeps the front
  tube in front, which the ideal does not: a choice of look (DF3).
- Past four rects (scratch tree with the cap at 16, M2 Pro, 0.5): linear, 0.17
  ms a rect under a rotating hue, CPU-bound (2.8 ms of CPU at 16 rects);
  memory about 2.5 MiB a rect at 1080p, 6 MiB at 4K. 16 rects work with today's
  design; the cost is the question.
- Open: the device run, the AMD 5300M, and the rect count the product needs.
- Decided (owner, same day, DF3): the glows ADD - the summed ideal, so the
  batched neon goes ahead through C3 whatever the count; the count only sets
  the cap in C6.

## 2026-12-20 - The C ABI is removed

The owner deprecated the C ABI during audit batch 2 and asked for it to be
removed once the C++-side batches were done. Gone: `lib/capi` (89 `el_*`
exports), `libedge-lighting-c.dylib` with its export lists and
`-undefined dynamic_lookup`, `demo-capi`, `tools/capi-check`,
`tests/capi-field-parity-test.cpp` and the `exports-dylib` gate (a40bb28);
the gate scripts no longer scan `lib/capi`. The C++ library is the one host
surface. `e366b58` is the last commit with the C ABI, for an FFI host that
needs it; `docs/guides/upgrade-notes.md` section 23 says what a C host does
now. Comments, READMEs and the living docs were rewritten to say what is true
without it (9ce95ce and the docs commits from 1f52236); design, perf and
records docs keep their C text as history. I114 is closed by the removal.

ctest 645 -> 638 (the parity tests, `capi-check`, `exports-dylib`); a fresh
configure and build with tests, tools and `-Werror` has 0 warnings and passes
638/638; `check`, `host`, `uniforms`, `context-loss` and presets (133/0) pass.

Left for the owner: `Config::GetPrimaryRect()` / `GetPrimaryRectOrDefault()`
have no library caller any more (kept as public API), and nothing enforces
`demo-common`'s "no `lib/include`" rule now that its second demo is gone.

## 2026-12-20 - Audit batch 6: warnings, a standalone lib/, the small items

The tree builds warning-free under `-Wall -Wextra` (428f59a..62f51af, I129):
only 16 warnings surfaced, none a bug. `-DEDGE_LIGHTING_WERROR=ON` (default
off) makes a new one fail the build. `lib/` configures alone, with platform
detection in one shared file. The owner chose no `install()`: the library is
consumed in-tree, so the install entries that named nothing are gone.

I130's small items, C++ only (504f275..3823727). One was a real defect: a
colour fade in flight stayed in the active config when the clock was sought
back before its start, so the rect showed the old colours until the clock came
round again (the audit suspected the V34 chase seed; the seed was right). Every
version a key reads is 64-bit now, a mesh or sampler that did not change no
longer bumps its stamp, and a copied shape gets a fresh id. The C-only items
are skipped: the C ABI is deprecated.

Nothing moved: `check`, cover max 0, presets 133/0 through `--legacy-paths`,
`sequence --digest` equal to the baseline, the flare and spotlight digests
equal before and after, `host`, `shapes`, `shared-buffer`, `clock`,
`animation-target`, `context-loss`; ctest 645/645 in Release and Debug.

Of the audit, batch 5 is left: V39 (`precision highp sampler2D` on ES) and
I83's remainder (unpack and pack state, the active unit, VAO and
uniform-buffer bindings). Both need a device to verify.

## 2026-12-20 - Audit batch 4: robustness

Seven items, two by the owner's choice (6ee02fc..53834c0; I116, I117, I120,
I121, I123, I124, I125). No pixel, recorded preset or sequence digest moved:
`check`, cover max 0, presets 133/0 through `--legacy-paths`, `sequence
--digest` equal to the baseline, `host`, `context-loss`, `shapes`,
`shared-buffer`, `instances`, `clock`, `animation-target`; ctest 634/634.

- **Re-entry (I121, refused rather than queued):** a renderer calling
  `AddRenderer`, `SetLayerOrder` or `SetConfig` from its own callback
  reallocated or swapped what the effect was walking; such calls are now
  refused while the effect dispatches. A renderer belongs to one effect at a
  time: another effect refuses it until the first is destroyed, and a neon
  moved that way claims the new effect's shared-buffer slot (part B found it
  still held the old one).
- **Forward shape references (I123, repointed rather than kept):** `SetConfig`
  turns a reference to an id no shape has into 0, which is what already drew,
  so a later grow handing out that id cannot silently retarget the layer.
- **Healing (I120):** a panel host drawing through `Render(fbo, origin, size)`
  alone now notices a lost context.
- **Format tiers (I116):** a total allocation failure no longer leaves a buffer
  8-bit for the session; a tier is kept only when it allocated.
- **A failed rect (I117)** is not rebuilt, failed and destroyed on every frame
  any more.
- **The debug strip's hue (I124)** is the annotated rect's own.
- **Pass keys (I125)** no longer allocate: ~22 -> ~3 `operator new` per still
  frame, counted in the tool. The 3 left are untraced.

What is not tested: I116's and I117's GL wiring (only their pure decisions are
- a driver that refuses allocations, or a real instance failure, would be
needed), and the dangling-id cases of the `shapes` gate and `sequence
--scripted` now test the repoint rather than a renderer's own resolution.

## 2026-12-20 - Audit batch 2: the C++ halves, and the C ABI deprecated

**Decided:** the C ABI is deprecated and will be removed (the owner, asked how
batch 2 should treat the C animation setters). So batch 2 fixed only the C++
halves, and I114 - the C animation and modulator entry points' missing
`catch (...)`, unchecked inner handles and coerced enums - is superseded rather
than fixed. CLAUDE.md no longer claims every C enum goes through
`VALIDATE_ENUM`. Removing `lib/capi`, `demo-capi` and `capi-check` is a later
step, not scheduled. Commits 0764ce8..4a8ae74; no pixel or recorded preset moved
(`check`, cover max 0, presets 133/0 through `--legacy-paths`, `host`,
`clock`, `context-loss`, `animation-target`); ctest 602/602.

- **I122, the group's own settings:** `AnimationGroup` refuses its speed,
  playback mode, end action and duration (the owner chose refusing over
  honouring them: its mode, duration and state are derived from the children,
  and honouring a group-level LOOP or RESTORE over children with their own
  needed rules nobody had asked for). The four setters return `bool`, through
  one hook, `OwnsPlaybackSettings()`. The group now forwards `CaptureBaseline`,
  and a ONE_SHOT of duration 0, which never completed, completes on its first
  `Update`.
- **I90, a sequence containing itself:** `Sequence::Append` refuses a stage
  that reaches the sequence, through a new `Modulator::Reaches` walk, so a
  self, mutual or wrapped cycle can no longer hang every evaluation and leak.
  It also refuses a null stage and a negative or non-finite duration. The one
  C edit: `el_modulator_sequence_append` maps the refusal to an error.
- **I115, a renderer built before glad is loaded:** a built-in's constructor
  called `glGenVertexArrays` through glad's null pointer, before
  `Initialize`'s check - which itself called `glGetString` through another.
  The wrappers now generate names on first use, and the flare and the
  spotlight no longer touch GL in `OnConfigChanged` before `Initialize` (a
  second route to the same crash, found while fixing the first). `Initialize`
  tests the glad pointers first and refuses with an error naming glad. That
  check is the one part with no mutation run: without it the test crashes.

## 2026-12-20 - Audit batch 1: input bounds

No NaN, infinity or value a cast or an allocation cannot take reaches a
renderer any more, and no valid config moved a pixel: `check`, the cover set
(max 0), the presets (133/0 through `--legacy-paths`), the `sequence` digests,
`partition` and `mirrors` all match (5b80e0e..a8b074e; I111, I112, I118, I119,
V40).

- **Finite maxima** where size matters: the colour ring 2048 (the GLES 3.0
  texture minimum; it used to accept 2^31 and allocate 32 GB), lanes 64, px
  lengths 65536, gains 1000, `filamentFalloff` 32. Positions, angles, rates and
  durations stay unbounded: a host may accumulate them, and clamping a finite
  one would change what it draws.
- **Casts** in `neon-geometry.h` clamp to +/- 2^24 in float first, since even
  bounded inputs multiply to 4e11 px.
- **One sanitiser** from the field table, `SanitizeConfig`. `SetConfig` clamps
  fully; the animated config only replaces NaN and infinity. The first version
  clamped the animated config too and moved 7 recorded presets: the outline
  tracer overshoots an arc length to 1.0033 by rounding, which draws (slightly)
  differently from 1.0. Rounding overshoot is the recipes' behaviour, not a bug,
  so animation output is held to finiteness only.
- **Durations**: `SetDuration(0)` on a looping recipe built `Oscillator(1 / 0)`
  and wrote NaN; it is refused now (`SetDuration` returns `bool`), a recipe
  built with 0 takes its default, and an OVERRIDE binding drops a non-finite
  value. A NaN or negative frame delta is 0.
- **The filament**: both reach exponents are capped at 8, exact by
  construction (the reach clamps at 64 sigmas long before 12.55^8), so no GPU
  can overflow them into NaN at the minimum falloff; the CPU extent floors
  sigma at 1e-3 as the shader does.

Commit 33ba596 does not build on its own (it calls a helper the next commit
adds); the history was not rewritten. ctest 585/585.

## 2026-12-20 - Audit batch 3: gates that can fail

The owner chose the gates first, so every later fix runs through checks that
can fail (25707a9..6f6e1ac, I113 and I126 to I128). Every new assertion was
shown failing on a deliberate breakage, then passing once reverted.

- `neon-scale-check` compiles every mode in-tree; its feature probes are for
  standalone builds only, so a renamed symbol cannot drop a gate silently.
- `state-calls` and `spotlight-reuse` can fail. `state-calls` showed that D4's
  "2 -> 0 for the neon alone" was measured with the neon off: the real counts
  are 4 still and 8 hue (all layers 10 / 14), now the ceilings.
- ctest gained `shader-rules`, `no-emdash`, `doc-links`, `animation-target`,
  the clock phase and droplet band tests, and self-tests; a missing Python or
  clang is a configure error unless `EDGE_LIGHTING_ALLOW_SKIPPED_GATES` is set.
  The closure check sees native GL headers, isolation scans the public and C
  ABI roots, and the exports check no longer reads `nm`'s wording.
- `sequence` asserts that skips skip (zero offscreen passes on a frame where
  nothing moved, no coverage bake on a held frame), and a fourth run with
  `NeonBypass::FIELD_REBAKE` holds the reused fields to a fresh bake byte for
  byte - it shows H1 (the field keys without the sample count and block)
  failing at 1 level, which the 2-level judge never could. The random digests
  are unchanged.
- `clock` checks each time-reading layer on its own and that the droplets'
  wrap is seamless; `diff` fails on a broken baseline; `partition` draws
  exactly 0.5 and 1.0.

Still without a gate: the spotlight's strip bound (needs a library hook) and
the flare's ghost radii (need a CPU port of the shader terms). ctest 543/543.

## 2026-12-20 - Deep audit after phase E

A read-only audit of the whole tree at `a39c30a`, in seven passes (skip keys;
C++ lifetime, plus the neon's pass bodies; config and the C ABI; animation;
shaders and their CPU mirrors; GL state and build; gate adequacy). Why: phases
A to E each had a review, but nothing had read across all of them. The report
is [`audit-2026-12-20.md`](audit-2026-12-20.md); its items are I111 to I130,
V39 and V40 in [`review-findings.md`](review-findings.md). No code changed.

What held: no stale frame in any skip key, cache or dirty mask, and no CPU
mirror tighter than its shader term but one (V40, below scale 0.002). What did
not: values the C ABI accepts that the library cannot survive (I111, NaN from
`SetDuration(0)`, reproduced; I112, an unbounded ring size; I119); the C ABI's
animation and modulator half, older than the field table's refusal path (I114,
I115, I122); and gates that cannot fail or are compiled out silently (I113,
I126 to I128). V39 - no `precision highp sampler2D` on GLSL ES - needs a
device. Six batches of fixes are proposed at the end of the report; none is
scheduled.

## 2026-12-20 - E1: shapes own geometry

The outline moved out of the neon rect into `Config::shapes`
(`Shape { id, geometry, enable, glowSide, glowSideSoftness }`, one default shape
of id 1, at most 8); a neon rect names its shape by `shapeId`, and the droplets,
the lens flare, the debug box and (opt in) the spotlight clip name theirs
(66303e3..985e6f7). Why: every layer used to follow the FIRST rect, so none
could follow another outline and `renderer/` outside the neon read neon config;
now only the neon and the debug annotations do. Owner decisions: the side and
its softness live on the shape (two sides of one outline need two shapes); the
debug layer is the one exception, naming the rect it annotates with `debug.rect`
(its strip and dots show only while that rect is drawn, the one frame that moves);
the clip follows a shape only when asked (`clipFollowsShape`, default off) and is
not hidden by a disabled shape; a disabled shape hides every other follower.
An id of 0 or a dangling one resolves to the first shape, and an erase or a
shrinking resize repoints references to 0. Animations bind a shape field by id
(item 0 = the target rect's shape). Field ids 50-58, 132, 608, 609, 707, 816, 902
and 903 are new; 100-104, 121 and 122 are retired; the C ABI is still 89
exports. What a host changes: [upgrade notes section 21](../guides/upgrade-notes.md#21-shapes-own-geometry-e1).
Design, review and limits: the "Built (2026-12-20)" note under E1 in
[`docs/design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md).

**Gates:** every existing frame byte-identical (sequence digests, cover max 0,
presets 133 cases through `--legacy-paths`, flare and spotlight digests against
the parent); 524 ctests pass, new ones `neon-isolation`, its self-test and
`shapes-test`; `neon-scale-check shapes` and a shape case in `animation-target`.
**Review:** one HIGH - a shrinking resize left references dangling and a later
grow retargeted them (61f61ac). Medium, fixed: the D10 fallback and the RESTORE
channel (f2b3253), the debug strip gate (a95fdd6), the isolation check's holes
(7ded50b), the standalone tool build against a pre-E1 checkout (8d0264b),
`--legacy-paths` dropping keys unseen (daf7cf0) and the demos' geometry controls
(985e6f7). c7540a1 is one large commit and 66303e3 alone does not enumerate the
`SHAPES` collection, so the range is not bisectable.

**State:** this completes phase E (E3, E2, E1). Phase F (batched neon) is not
scheduled. Open: no `Scene` rename; the isolation gate is a text scan.

## 2026-12-19 - E2: public, GL kit and internal headers; the host owns glad

The library's headers are split into three roots with unchanged include names:
`lib/include/` (public, includes no GL), `lib/gl-kit/include/` (the GL
wrappers, an opt-in `edge-lighting::gl-kit` target) and `lib/internal/`
(concrete renderers, LUTs, shared buffers, tuning headers; tools and tests
only) (578cd76..968ade1). Owner decisions: the library ships no glad - the
host links and loads its own, and the C dylib binds it from the host process
(`-undefined dynamic_lookup`) - the concrete renderer headers are internal,
and there is no include prefix. The dylib now exports exactly the 89 `el_*`
(4508 before: glad, `_GLVersion` and ~330 C++ internals - the 2026-11-08 leak
is closed). What a host changes: [upgrade notes section 20](../guides/upgrade-notes.md#20-public-gl-kit-and-internal-headers-the-host-owns-glad-e2).
Design and differences: the "Built (2026-12-19)" note under E2 in
[`docs/design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md).

**Review:** no HIGH. Fixed: the kit linked this tree's glad, a second glad
beside the host's, and the glm staging had a fallback that would have handed
hosts glad's and GLFW's headers with no gate noticing (968ade1).

**Gates:** five new ctests (`public-headers-host`, `public-headers-closure`,
`gl-kit-host`, `exports-dylib`, `exports-static`; the dylib and closure gates
failed on the parent). Full set passes, every frame byte-identical: the three
sequence digests, cover at max 0, presets 0 / 133, the flare and spotlight
digests against the parent, the shader strings (one comment since). 507 CPU
tests in Release and Debug, 89 C exports. Both demos launch and the C demo
draws through the dylib with its own glad. `neon-scale-check` standalone
builds against a pre-E2 checkout and this one. Gates one at a time, peak
1.2 GB (`clock`).

**Open:** `578cd76`, `6725fdd`, `32d77cb` do not build and `5baf425` does not
build its tests and tools - bisect past them. ELF / Windows untested. Next:
E1, shapes own geometry.

## 2026-12-19 - E3: shaders are embedded at build time

Phase E started (owner, 2026-12-19: order E3, E2, E1; the GL wrappers to an
opt-in GL kit target in E2; the plan's shape model in E1; a CMake script for
E3). Shaders now name their chunks and tuning headers with `#include "x"`
lines, a `cmake -P` script resolves them at build time into the same
`generated/shaders.h`, and `lib/shaders/shader-list.cmake` is the one list:
adding a shader is one file and one line, and editing a shader, chunk or
tuning header no longer re-runs the configure (62dac57..1849c49). The old
`file(READ)` / `configure_file` / `@NAME@` scheme and its trap - a placeholder
in `shaders.h.in`'s own comment broke the build - are gone; the build now
fails, naming the line, on a missing include, a cycle or a leftover
placeholder (ctest `shader-preprocessor`). Design and differences: the "Built
(2026-12-19)" note under E3 in
[`docs/design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md).

**Gates:** all 24 shader strings byte-identical to the old scheme's (both
version lines), then comment-only changes from the comment sweep; cover at
max 0; `uniforms`, `check`, `host`, `shared-buffer`, `context-loss`, ctest
(502 tests), capi-check and 89 exports pass, Release and Debug without
warnings. Every gate ran one process at a time (peak 345 MB).

**Open:** `62dac57` alone does not build (bisect past it). Next: E2, the
public / private header split and the GL kit target.

## 2026-12-19 - D6: the effect survives a lost GL context

A host whose GL context was lost calls `EdgeLightingEffect::OnContextLost()`,
makes a new context current and calls `OnContextRestored()`; the frames after
it are what a fresh effect with the same config and clock time draws
(ff6ea62..7a9eb8f). No GL call reaches a name from the old context - not even
a destructor's `glDelete`, which would land in the new context and could free
a live object that reused the number. The mechanism is one process-global
context generation (`gl/gl-context.h`): every wrapper forgets a name from an
older generation instead of deleting it, and the renderers reset what they
remember having built. C++ only; the C ABI stays at 89 exports. What a host
sees: [upgrade notes section 19](../guides/upgrade-notes.md#19-the-effect-survives-a-lost-gl-context-d6).
Design and the differences from the plan: the "Built (2026-12-19)" note under
D6 in [`docs/design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md).

**Review:** two HIGHs, fixed. `SetConfig`, `AddRenderer` and `Initialize`
still made GL calls while lost, and a config set then was dropped at the
restore (they are now kept, refused, refused - 4ab52cd); and a second effect
in the process, not told of the loss, drew from empty wrappers - one draw
went through buffer 0 and segfaulted in the driver - so an effect now heals
itself when it sees the generation move (4ab52cd), and `VertexArray` never
draws a buffer with no data (7a9eb8f). Also fixed: restoring an effect that
was never initialised, and the format tiers and coverage-width hysteresis a
fresh effect would not have (825b073).

**Incident:** the new gate's first version compounded the GL names it burns
per context across scenes; a run reached 89 GB on the 16 GB Mac before it was
killed, and the crashing RED runs of the bystander scenes left crash reports.
Fixed (34366ea), and the tool now fails above a 4 GB footprint (ea0da0f). Gates
run one process at a time from now on.

**Gates:** the full set passes and every frame without a loss is
byte-identical: the three sequence digests, cover at max 0, presets 0 / 133,
the flare and spotlight digests against the parent. `context-loss` passes 21
of 21 scenes in about 8 s at a 296 MB peak; on the tree before D6 every scene
failed. Mutations caught: a wrapper's stale check removed, the LUTs' upload
generation ignored, the self-heal disabled. Not caught, so redundant: the
explicit pass-cache and `LazyBake` resets (the stamps already make those keys
miss). 501 CPU tests, 89 C exports.

**Open:** only the Apple M2 was tested; a real context loss on Tizen / EGL
and an ES driver's name reuse are unverified. The C mirror
(`el_effect_context_lost` / `restored`) waits on the hold on new exports.
Phase D is complete.

## 2026-12-17 - D4: the library owns the GL fixed-function state

Every draw applies its whole fixed-function state as a `PipelineState` through
a `GLState` cache that issues only the calls that differ, and
`EdgeLightingEffect::Render` captures the host's state at the start and
restores it at the end (33aa4cc..3524fed). A host's stray cull, mask, blend
equation, depth or stencil test no longer breaks a layer, and the host gets
its own blend state back instead of the library's leftover `SRC_ALPHA` blend.
`SetRestoreHostState(false)` (C++ only) skips the ~16 queries of the capture.
Retired: `ClearClipsLikeDraw`, the coverage bake's host-mask read, the closing
"leave blend on" calls, the `GLUtils` scope guards, and the "caller must
supply cull, mask, equation" contract. A host that masked the effect with a
depth or stencil test loses that (upgrade notes section 18). Design and the
differences from the plan: the "Built (2026-12-17)" note under D4 in
[`docs/design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md).

**Review:** no HIGH. Two MEDIUMs fixed: a renderer driven without an effect
lost the host's scissor between its two phases (it now captures and restores
per call, `GLStateScope`, e303666), and a host's own renderer saw what the
previous layer left (it is now handed the host's state, bfbfd69). Also fixed
in passing: `presets diff` passed having compared nothing when `--ignore` came
before the directories (1479ab6).

**Gates:** the full set passes and default-host frames are byte-identical: all
three sequence digests, cover at max 0, presets 0 / 133, the flare and
spotlight digests against the parent (with and without `--force-8bit`). The
new `host` cases - hostile host state, the switch off, a vandalising host
renderer, each layer driven alone - failed on the parent and pass (28 of 28).
State calls per frame: 21 -> 10 for all layers (`state-calls`). 492 CPU tests,
89 C exports.

**Open:** the capture's cost on a Tizen / ES driver that syncs on state
queries is unmeasured. Next: D6, context loss (C++ only for now).

## 2026-12-17 - D3: one reduced-resolution target

The neon, the lens flare and the spotlight draw their reduced-resolution
buffers through one `ScaledTarget` (`buffer/scaled-target.h`; 1b77fdb..5c91020):
one format list (`ScaledTarget::DefaultFormats`), one size rule, one frame
struct (`FrameCore` / `ScaledFrame`), and for the flare a `PassKey`
(`makeFlareKey`) in place of the hand-written `FlareInputs`. Three copies of
`SCALED_FORMATS`, two walkers and three frame structs are gone; the neon keeps
`ResizeInBestFormat` for its emission, gather and coverage buffers, which are
not scaled targets. Design and the differences from the plan: the "Built
(2026-12-17)" note under D3 in
[`docs/design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md).

**Decided (measured, no owner input needed):** the spotlight gets no reuse
key. An upper bound - skipping its scaled draw on a still frame - saved 12-15%
of a 0.3-0.85 ms frame at scale 0.5 on the M2 (`spotlight-reuse --time`).

**Review:** no HIGH. Two MEDIUMs fixed: the byte key had lost the coverage the
config's derived `operator==` gave a new `LensFlareConfig` field, so the config
part is `AppendLensFlareConfig`, held to the field table by a CPU test
(bce6b82); and nothing drew the RGBA8 fallback, where the flare's and the
spotlight's pass dither themselves, so `--force-8bit` reaches it through a
tool-only `SharedBuffer::SetFormatRefuser` (f7f413c).

**Gates:** the full set passes, byte-identical to the parent: all three
sequence digests (`normal` included), cover at max 0, presets 0 / 133, and the
flare and spotlight per-frame digests of two new modes (`spotlight-reuse`,
`flare-reuse --digest`), since nothing else renders those layers at reduced
scale across builds; the forced-8bit digests were compared with the parent by
hand. 474 CPU tests, 89 C exports.

**Open:** the two digest modes have no stored baseline (a change is judged by
diffing against the build before it). Next: D4, `PipelineState`.

## 2026-12-15 - D2: pass keys

Each neon pass's skip is now a `PassKey` of what it reads, compared byte for
byte in a `PassCache` (bbaade4..81cfabb: the shade uniforms as one X-macro list,
emission, gather, `sequence --scripted` and its cases, pass 1b / 1c, the two
field schedules, the combine, the key-shadow comments, the H1 fix and the
cleanup that deleted `OnlyIntensityMoved` and folded `EmissionBake` into a key).
`applyConfig` no longer clears any reuse; the rule is now that an input added to
a pass joins its `make*Key`, and a shade uniform joins `NeonShadeUniforms`, which
uploads and keys it at once. `SharedBuffer::Release` moves the buffer's version.
The glow coverage table keeps its per-piece dirty masks (they already are the
key). Design and the differences from the plan: the "Built (2026-12-15)" note
under D2 in [`docs/design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md).

**Decision (owner, 2026-12-15):** accept that the shipped renderer now reuses
pass 1b after a change it does not read (the opaque fill, the cutoff feathers
the blit owns, other layers) and that the fields no longer wait a frame after
one. Before D2 any change to `config.neon` / `config.geometry` cleared those.

**Gates:** the full set passes. `forced` and `exact` sequence digests are
byte-identical to the pre-D2 baselines; `normal` moved within its bound (worst
2 levels) and six hue preset frame hashes moved and were re-recorded (baselines
at 46927e8 and 81cfabb; the pre-D2 set is kept as
`cmake-build-release/gate-baselines-9d2ab10`). The cause is proven: restoring
the old clears brings the old digests and 0 / 133 preset diffs back.
`sequence --scripted` adds 98 hand-written cases (off by default).

**Review:** H1 - the field keys first lacked the sample count and the sample
block; fixed in cd4996d. No scripted case could show it failing, since field
reuse appears only in the `normal` run and a stale field stayed within its
2-level bound, so the field keys are guarded loosely; an exact field-versus-
fresh-bake comparison would be the real test and does not exist. M1 - the
claim that `makeShadeKey`'s inputs shadow each other (most single inputs dropped
from it survive a mutation run) was tested with single-input cases (each
cutoff softness alone, `filamentFalloff` alone under a wide glow, GLOW_HOLE /
CORNER_SKIP toggled mid-sequence): all held, no hole; the shadowing is
documented beside the key. M2 - the gather key's viewport had no case: a
width-only change with a rect straddling the edge now fails with it dropped
(84 levels). The whole uniform list plus the mesh stamp, and the emission stamp
in the gather key, are caught by mutation too. Next: D3.

## 2026-12-14 - D5: uniform handles

Every uniform is resolved once after link into a typed `Uniform<T>` handle
(`gl/uniform.h`; the neon's in `renderer/neon/neon-uniforms.h`, held by
`NeonPrograms`), and the string `SetUniform` API is gone (d7f5d5c..960b59c,
2df6dc5, 541b105). A name the compiler removed is a null handle that ignores
writes, so the Tizen `uniform '...' not found` log cannot occur and the
`CutReads` list (I63) is deleted; `Set` takes exactly its type, so no implicit
conversion can change a GL call. The silence has a gate, `neon-scale-check
uniforms`: every program of every layer built, every resolved name found on
the desktop driver, each handle's type equal to the active uniform's, and no
active uniform left unset, except the listed `REMOVED_ON_DESKTOP` /
`UNSET_BY_DESIGN` entries. Review: no bug in the value cache (it is per
program, shared by every rect like the program); the gate was names-only and
the array handle unused - both fixed. Full set: cover and presets identical,
the three full `sequence` digests identical to the baselines, `instances`,
`mirrors` and the rest pass, 89 exports, 464 ctest tests. Next: D2.

## 2026-12-14 - Phase D planned; D1: versioned resources

Plan: `docs/design/render-kit-plan.md` (a4fa54a). Owner's decisions: order D1,
D5, D2, D3, D4, D6 (uniform handles before the keys, so the keys are built on
them once); the host's GL state saved and restored per `Render` with a switch;
context loss C++ only. The Release baselines (9d2ab10) were checked at 5c06fc3
(cover and presets identical) and stand for the phase. D1 (5d944fe, bee0dbb,
2177444, 24b750e): `Stamp` on every resource a pass reads, `PassKey` compared
byte for byte, `PassCache`, the `UniformSet` shape, `GetUploadCount` ->
`GetVersion`. Review fixes: a framebuffer's stamp moves when its storage goes,
offscreen images are marked before their write, 64-bit versions, padded types
refused in a key, real stamps on `UniformBuffer` / `BaseLUT`. Gates: 456 ctest
tests, 89 exports, the fast set, cover and presets identical, reduced
`sequence` digests identical. Nothing reads the stamps yet. Next: D5.

## 2026-12-14 - C4: logging and errors (C++ only); Phase C done

On `feature/neon-multi-rect`; commits b3c3232, fd9f045, 3b6c9ef (review fixes)
and a471c88 (I86). `log-util.h` has a compile-time threshold
(`EDGE_LIGHTING_LOG_LEVEL`, INFO by default outside Debug, arguments of a
compiled-out line never evaluated), a runtime threshold (`SetLogLevel`, clamped)
and a host sink (`SetLogSink`, replacing stdout; `DefaultLogSink` to keep both);
`GetLastError` is the last `LOG_E` on the thread, fed by every existing error
site; `GetFailedLayers` names the layers whose `Initialize` failed. Owner's
decisions: C++ only for now - the three planned C exports (89 -> 92) are held
back - and the sink replaces stdout. So the C ABI compiles `LOG_D` out on every
platform and its per-frame INFO lines are `LOG_D` (I86 fixed). Found by the
planner: F12's "76 `LOG_D`" was stale (13, all C getter echoes), and the
neon-scale-check tools parse stdout, so the default output stayed byte for byte.
Found by the review: a `thread_local std::string` last error is written after
destruction by a `LOG_E` at exit (now a fixed buffer), a level above ERROR could
filter errors (now clamped), and the reentrancy test hung instead of failing.
Gates on the Release build (first step gated there): 426 ctest tests on both
builds, `capi-check`, 89 exports, `check`, `host`. The Release baselines for the
long gates were recorded at 9d2ab10 (`cmake-build-release/gate-baselines/`);
their 2.2 h run was on battery in Low Power Mode, so it says nothing about the
build's speed. Phase C (C1-C4) is complete. Open: the C mirror of C4, and the
`el_effect_add_light` question. See `upgrade-notes.md` section 17.

## 2026-12-14 - C3: time has one owner

On `feature/neon-multi-rect`; commits ae39f82, e085b16, 154155c and 9d2ab10 (the
review fixes). The colour cross-fade, the last thing a renderer timed for itself,
is now data the effect owns: `NeonRectConfig::colorTransition` (the ring faded
from, a `double` clock start time, the duration, a V34 chase flag), stamped in
`refreshActiveConfig` when a rect's stops change and evaluated by the neon and the
debug strip at the frame's clock time (`EvaluateRing`, `GradientRingLUT::Show`).
So a fade pauses with the clock, the debug strip cannot drift from the glow (its
snap-on-re-show rule is gone), and `FrameContext::deltaTime` became
`wallDeltaTime`, read only by the coverage table's idle release. Owner's decision:
an edit made while paused snaps. Found by the planner: the plan's "field idle
release" does not exist, and the fade has two modes (smoothstep, and the chase on
a retarget), which the overlay carries as a flag. Found by the review (HIGH): a
landed fade kept its `from` ring, so moving the clock back showed the old colours
until it passed the fade's start - a landed fade is now cleared, and an edit after
a seek back chases from the ring last drawn. Gates: `clock`'s new fade case fails
on b7c1b77 (136 levels) and passes; everything else byte-identical, the three
`sequence` digests included; 409 ctest tests; mutation tests on the chase, the
paused-edit snap, the double start time, the landing clear, the seek-back seed and
the base strip. Not covered on the CPU: `Show`'s byte guard and the debug strip
(GL; `clock` and `sequence` cover them end to end). Process: from C4 the gates run
on a Release build (`cmake-build-release/`) against baselines recorded at C3's last
commit. Open: C4. See `upgrade-notes.md` section 16.

## 2026-12-13 - C2: renderers come from a registry

On `feature/neon-multi-rect`; commits 9616316 (the registry, `GetRendererId`, the
core and C ABI on ids) and 158e5c8 (the tests and the `core-renderer-free` check),
plus the review follow-up. `EdgeLightingEffect` no longer includes or names a
concrete renderer: `AddRenderer(RendererId)` asks `RendererRegistry`, which
`Instance()` fills from the hand-listed table in `builtin-renderers.cpp`
(a static registrar per file would be dropped by the linker out of the static
library). A built-in's id is its `RendererLayer` bit (the C flag); a host's own
renderer registers once for an id with bit 31 set; `CUSTOM` and `GetLayer` are gone;
the layer calls take one permutation of every registered id; `AddRenderer(ptr)`
refuses an unregistered or duplicate id. Found: every built-in's constructor
creates GL objects, so the CPU test cannot `Create` one (covered by `host`). Gates:
all previous gates byte-identical, 89 exports, 386 ctest tests; mutation tests on
the registry, the default order, the core-include check (all spellings) and the
id-mismatch refusal. Review: no critical or high; the follow-up made the
register-once rule explicit, guarded the custom-id counter, logged a refused
built-in registration and tightened the include check. Open: C3, C4. See
`upgrade-notes.md` section 15 and `architecture-redesign-plan.md` C2.

## 2026-12-10 - C1: renderers take a FrameContext, and the effect draws into a sub-rectangle

On `feature/neon-multi-rect`; commits 23fc81f (C1.1, the shaders subtract
`uViewportOrigin`), b30226d (C1.2 and C1.3, renderers on `FrameContext` and keeping
their own settings, tool probes), 843daa6 (C1.4, restore from the context,
`Render(fbo, origin, size)`, `el_effect_render_to`) and b173e8e (C1.5,
`neon-scale-check host`), plus the follow-up that closed the review. `BaseRenderer`
no longer receives a `Config` per frame and no renderer queries GL for its target:
`RestoreTarget(ctx)` replaces `RenderTargetState` and every per-pass capture, the
opaque fill's `GL_VIEWPORT` query is gone, and a host can place the effect in a panel
of a larger target (C ABI: 89 exports). Five shader `gl_FragCoord` readers on the caller's
target now take the origin (fill, blit cut, the dither shared by blit / ring / ring
field, droplets, flare). Gates: every previous gate byte-identical at origin 0 against
the B6 baselines; `host` (20 cases, four placement modes) exact at an aligned origin
and within one level at an odd one for seven interpolated-uv cases, nothing outside the
region ever touched. Mutation tests: each origin subtraction, a dropped restore and a
negated ring origin fail the matching case. Review: no critical or high finding; the
follow-up added the plain-ring-pass, overrun and wireframe-boundary cases and fixed
stale comments. Open: drawing to the default framebuffer and `el_effect_render_to`'s
success path are not covered by any tool. Detail: C1 in
[`../design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md),
section 14 of [`../guides/upgrade-notes.md`](../guides/upgrade-notes.md) and the `host`
section of [`../../tools/neon-scale-check/README.md`](../../tools/neon-scale-check/README.md).

## 2026-12-09 - B6: one pool of lights, addressed by id

On `feature/neon-multi-rect`; commits f67b4e6 (B6.0), 85c1e47 and 132ca56 (B6a),
2b3c628 and 311cc11 (B6b), 4744a37, f29af4a and 22338f0 (B6c), 750b8e4 and 7bc57b3
(review fixes). The "preserved" segment pool existed only because index-addressed
writers clobbered each other (F6 of the architecture plan); with a stable `id` on
every `Arc` and `SegmentBoost` one pool is enough, so the second pool, its exports
(88 `el_*` symbols now) and its fields are gone. What changed: `util/light-ids.h`;
ids assigned by a generic grow; `el_effect_erase` / `el_effect_find_by_id`;
animations bind and require by id (`RequireLight`, recipes with `id` / `arcId`);
the renderer reads `segmentBoosts` directly (no merged list); `FieldCollection`
renumbered. Gates: sequence digests identical to the B6.0 baselines on all three
command sets, `cover` 0 px, presets 16 intended movers at B6b (segment recipes with
an id above the start count add one light where the old index grew several) and 0 at
B6c besides `field.preserved` -> `field.segment_by_id` (same 120 frames), ctest and
capi-check green, mutation tests for each new piece. Review: no critical or high
defect; the fixes were the arc recipes' hard-coded id, ids above INT32_MAX, and three
tests. Open: an id freed at the top is reused (a held id retargets the next light);
an id-only change re-runs the LUT bakes (CPU only). Detail: the "Built" paragraph of
B6 in [`../design/architecture-redesign-plan.md`](../design/architecture-redesign-plan.md),
and section 13 of [`../guides/upgrade-notes.md`](../guides/upgrade-notes.md).

## 2026-12-08 - I93: a stopped RESTORE no longer rewrites its snapshot every frame

On `feature/neon-multi-rect` (uncommitted when written). A stopped RESTORE
animation used to write its capture-time snapshot into the active config on every
frame until detached, wiping any host edit to the base made after the capture
(finding I93, see [`review-findings.md`](review-findings.md)). The fix splits by
what the target is, signalled by whether `Animation::Apply` gets a composer:
- Under an `AnimationManager` (an overlay rebuilt from the base every frame) a
  stopped RESTORE writes nothing, so the base, host edits and earlier animations
  show through. `AnimationGroup` forwards the composer to its children.
- Standalone (`Animation::Apply(cfg)`, `el_animation_apply`: a persistent config) a
  stop is a one-time restore event: `mRestorePending` is set by `Stop()` and by a
  natural one-shot completion, and the first Apply after it writes the
  `CaptureBaseline` snapshot. Later Applies write nothing. The flag is per
  animation, not per target, and the manager path never touches it.
HOLD_* are unchanged. Docs and the C header comments updated.

Tests: `tests/animation-restore-test.cpp` (17 tests), one test of
`animation-compose-test.cpp` rewritten (it asserted the old clobbering), and a
block in `tools/capi-check`; ctest 354/354. Mutations planted one at a time and
caught: the manager path still restoring (6 tests), the standalone path restoring
every time (4 tests + capi-check), natural completion or `Stop()` not setting the
flag, Stop only arming from PLAYING (Pause then Stop), the `STOPPED` guard in
`Stop()` removed (never-played stop; a group stopped twice), the flag cleared on a
manager frame (mixed contexts), the group not forwarding its composer. Clearing
the flag in `Play()` / `Reset()` is unobservable and was left out.

Presets gate, `presets diff b5c-base i93-after` (Debug): 10 of 133 cases moved -
`endaction.field.restore_after_arcwipe` and the nine `rv.*.restore` cases - each
now showing the base / host edit instead of the snapshot; every other case is
identical. The new baseline is `i93-after`.

## 2026-12-05 - Several neon rects: the step 5 C ABI taken out

On `feature/neon-multi-rect` (uncommitted when written), on top of `7834a3d`;
recorded in [`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md)
("the C ABI half of step 5 taken out"). The owner chose to finish the C++
feature before fixing a C surface: the count, target, per-rect enable and
animation-target calls, `EL_MAX_NEON_RECTS`, `demo-capi`'s rect picker and the
`capi-check` tool are reverted (`06ac150`, `e49617e`, `384c6a5`), and the C ABI
addresses `rects[0]` again as after step 2b. C++ side of step 5 unchanged. D3
stands for when the C calls return.

## 2026-12-05 - Several neon rects: the combine key named buffers by address

On `feature/neon-multi-rect` (uncommitted when written), on top of `d0e3ccc`;
found by the architecture audit of the branch and recorded in
[`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md)
("After step 5"). The combine's skip key held each rect buffer's address and
version; a rect removed and added back with no frame between got a new
instance whose buffer landed at the old address with the same version, so the
combine skipped and the shared buffer kept the removed rect where it was (the
frame itself was right). `SharedBuffer::GetId` (unique per buffer, an atomic
counter) now names a buffer in `CombineKey`. New gate: the fourth part of
`neon-scale-check shared-buffer` (3 -> 2 -> 3, 2 -> 1 -> 2, 3 -> 1 -> 3, no
frame between, against a fresh effect) - 178196-228066 texels off before,
0 after. Single-rect frames do not read the key.

## 2026-12-05 - Several neon rects, step 5: animation target, C ABI count and target, demos

On `feature/neon-multi-rect` (uncommitted when written), on top of `271928c`;
recorded in [`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md)
(Step 5). Nothing in the renderers changed. `Config::GetNeonRect(i)` is the one
place a target index becomes a rect (`nullptr` past the group); animations
(`Animation::SetNeonTarget`, default 0; the presets, `FieldBoundAnimation` and
the demo's `EdgeExpand`) write that rect, and one with no rect writes nothing.
`AnimationGroup::SetNeonTarget` forwards to the children it holds - the first
design did not, which left the Shimmer and Aurora presets unreachable from C.
C ABI, additive only: `el_effect_set/get_neon_count` (0 to `EL_MAX_NEON_RECTS`,
growing appends default rects), `el_effect_set/get_neon_target` (host-side state
on the handle, outside the staging `Config`; `el_effect_capture` re-syncs the
count and leaves it), `el_effect_set/get_neon_rect_enabled` (D9),
`el_animation_set/get_neon_target`; every existing per-rect setter, getter and
read addresses the targeted rect, the layer-wide ones ignore it; a missing rect
is `EL_ERROR_INVALID_HANDLE` for a setter and a default rect for a getter.
Both demos got a rect count, an "Edit instance" picker and the rect's switch.
New gates: `neon-scale-check animation-target` (CPU only) and
`build/tools/capi-check/capi-check` (links only `libedge-lighting-c`); each
failed when a defect was planted (6 and 5 assertions) and passed after the
revert. Gate against `271928c`: `cover` 306 frames 0 pixels differ, 210 page
images md5-identical, `check`, `partition`, `shared-buffer`, `clock`, `sequence`
pass, `instances` 216 cases / 3456 frames at the step-4 figures. Open: AMD not
run; hotkeys of the C++ demo still edit rect 0; step 6 (D1) deferred.

## 2026-12-03 - Several neon rects, step 4: region-sized instance buffers

On `feature/neon-multi-rect` (uncommitted when written), on top of `e232b52`;
recorded in [`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md)
(Step 4). With two or more rects drawing, each instance's own reduced buffer
(`mScaled`) is only the window of the viewport's reduced grid its glow writes
(`GetSubWindow`, its corner and far edge snapped to 32 texels, clamped to the
grid); the combined buffer stays viewport-wide and keeps the contract; one rect
keeps the viewport-wide buffer it shares. The count is derived in
`NeonRenderer::OnConfigChanged` and reaches the instances as
`NeonLayerInputs::regionBuffers`; the layout (`ReducedLayout`) is part of
`reuseOffscreen`. Passes 1b / 1c draw through the grid's own projection with the
viewport shifted by minus the origin (`SharedBuffer::BeginWrite` gained `origin`
and `grid`), the blit reads through a uv map of the window, and the combine
copies with `texelFetch(gl_FragCoord - uSourceOrigin)`; `GetWriteWindow` stays in
grid texels. Memory (neon textures, 1080p, scale 0.5): 4 rects 21.8 -> 13.1 MiB,
4K 82.4 -> 38.6 (-40% / -53%; 2 rects -42% / -49%); one rect unchanged. Frame
time unchanged within noise (`time`, one rect, 7 rounds: 0.94-1.005 of step 3;
`instances --time-only`, 1-4 rects, 5 rounds: within 3% bar bimodal still cells).
Gate: one rect byte-identical (`cover` 306 frames, 210 page images, 162
shared-buffer images, `check`, `partition`, `clock`); `instances` (144 cases,
2304 frames, now with a `move` motion) byte-identical but for 4 frames, 7
pixels, 1 level, at 4 rects, scale 1.0, intensity moving. Investigated further:
two causes. (1) The blit's bilinear read of a window-sized texture through
another uv map rounds one level differently - each rect's buffer, dumped, was
bit-identical in every differing frame; shader-side uv arithmetic (grid uv
shifted by the origin, with or without power-of-two sizes) left as many frames;
at scale 0.35 it is 182 of 1152 frames. (2) The viewport shift: the 32-texel
snap makes pass 1b exact, but pass 1c moves 6 of 9360 rect buffers by two
half-float ulps (origin forced to 0: none). Owner decision (2026-12-05): accept
at most 1 level on frames with two or more rects drawing. `instances` now runs
1.0, 0.5 and 0.35 (216 cases, 3456 frames; PASS, 691 of 3120 multi-rect frames
at 1 level, 15738 px), exact while one rect draws, and checks each rect's
reduced buffer through `PassRecorder` (which now records a draw's viewport and
`uRectSize` and can read back chosen kinds only) texel for texel against the
single-rect effect's, within two ulps, with nothing lit outside the window -
9360 buffers, 6 at two ulps; a window one texel short fails it at once; `sequence` (default and 64 x 120 `--isolate`) `exact`
and every `exact-no-*` 0 levels; new coverage: `x-jump` in `sequence`, a
moving-rect part in `shared-buffer`, `instances --memory` / `--time-only`.
Open: the AMD 5300M for the viewport shift and the N-targets case; the
correlated dither; step 5 (animations, the C ABI, the demos).

## 2026-12-03 - Several neon rects, step 3: the combined shared buffer

On `feature/neon-multi-rect` (uncommitted when written), on top of `01b0761`;
recorded in [`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md)
(Step 3). `SharedBufferId::NEON` keeps its contract and now holds every rect
that draws, back to front, premultiplied over. One rect drawing (whichever
index): its own `mScaled` is registered, no pass, no allocation. Two or more:
`neon-combine.frag` (a `texelFetch` over each rect's write window, blended
`GL_ONE, GL_ONE_MINUS_SRC_ALPHA`) draws a separate viewport-wide `mCombined` in
`NeonRenderer::RenderOffscreen` after every instance's, only when a drawing
instance's buffer version, the set or order of drawing instances or the
viewport changed (`NeonBypass::COMBINE` forces it); the slot is moved with
`Unregister` / `Register` on 1 <-> N and the combined buffer is released below
two. A disabled rect 0 no longer hides a drawing rect 1; an empty group or no
rect drawing is not ready. The frame and the output dither are unchanged
(the correlated dither stays open). Gate: one rect byte-identical to `01b0761`
(`cover` 306 frames, page images, shared-buffer images, `check`, `partition`,
`clock`, `sequence --extras 0`); `instances` 1728 frames byte-identical and
the combined buffer within half-float rounding of the single-rect buffers
combined on the CPU (worst 0.685 of the tolerance); `shared-buffer` gained
multi-rect scenes and the 1 -> 2 -> 1 / rect 0 off / empty-group steps, with a
`PassRecorder` assertion that a still frame draws no combine; `sequence` 64 x
120 `--isolate` `exact` and every `exact-no-*` 0 levels. A planted defect (the
key without versions) fails all three. Cost on an M2 Pro: one rect within
noise, still frames unchanged, the combine 0.02-0.04 ms a changing frame at 0.5
(up to 0.1 ms with four 1.0-scale rects). Open: step 4 (region-sized
buffers), the dither, the AMD timing.

## 2026-12-03 - Several neon rects, step 2b: `NeonConfig` becomes a group of per-rect configs

On `feature/neon-multi-rect`. An owner decision after step 2,
recorded in [`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md)
(Step 2b) and the plan (section 6, D2 / D9 resolved, D10 new). `NeonConfig` is
now `{ enable, resolutionScale, std::vector<NeonRectConfig> rects{1} }` and a
`NeonRectConfig` holds one rect's geometry, its own `enable` and every
per-rect field; `Config::geometry`, `Config::extraNeons` and `NeonRect` are
removed (`GetPrimaryRect`, `GetPrimaryRectOrDefault`, `GetPrimaryGeometry`,
`GetDrawnNeonRectCount`, `IsAnyNeonEnabled` replace the step-2 accessors). The
scale and the layer switch are the group's by type (D2, D9); an empty `rects`
is legal and draws nothing (D10) - renderers read a default rect, animations
do nothing, a C rect setter returns `EL_ERROR_INVALID_HANDLE`. The C ABI is
unchanged in signatures and exports and addresses `rects[0]` (the renderer
toggle and the scale are the group's). Inside `NeonInstance` an internal
`InstanceConfig` adapter keeps the pass code reading `config.neon.X`. NOT
drop-in for a C++ host: `config.neon.X` is `config.neon.rects[0].X`
(`upgrade-notes.md` section 9). Demos and tools were moved by rename;
`instances` and `sequence --extras` build the group directly. The default
config is byte-identical to `1a0d804` again: `cover` 306 frames, page images
and `head.json`, shared-buffer images, clock dump md5-identical; the
`neon-guide-figures` output is byte-identical to the baseline commit's (37 of
the 69 committed images already differ from what the baseline commit's tool
writes, untouched here). Open: step 3, the C target index (step 5).

## 2026-12-03 - Several neon rects, step 2: `Config::extraNeons`, one instance per rect

On `feature/neon-multi-rect`. Step 2 of
[`neon-multi-rect-plan.md`](../design/neon-multi-rect-plan.md) (D2, D5, D7, D8,
D9), recorded in [`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md).
`Config` gained `extraNeons` (`NeonRect`, up to `MAX_NEON_RECTS` = 4 rects in
all, the cap applied in `NeonRenderer` since there is no validation layer);
`NeonRenderer` keeps one `NeonInstance` per rect, each handed only its own
`(geometry, neon)` pair plus the layer inputs (scale from rect 0, `ALL` only on
the backmost enabled rect, `opaqueOnly`), each drawing its own fill, blit and
ring over the one before, back to front. A change to one rect clears none of
another's skip keys (asserted from the draws). The shared buffer is still rect
0's until step 3. With no extras: byte-identical to `1a0d804` (`cover` 306
frames, page images, shared-buffer images, clock dump; `check`, `partition`,
`shared-buffer`, `clock`, `sequence --extras 0` logs identical), `time` within
noise. New `neon-scale-check instances` (108 cases, 1728 frames, one effect of N
rects against N effects in turn: byte-identical) and `sequence` with up to
three moving, added, removed and reordered extra rects plus the isolation
assertion. Found and fixed by the first run: a rect's field first-frame bake was
decided from the SHARED programs' validity (1-2 levels off on a later rect's
intensity frames). Measured and left: the output dither is the same noise in
every layer, so overlapping dark tails carry 3-4x one tail's grain (std 0.8
against 0.4 of a level); N rects cost about N times one. Open: step 3 (the
combined shared buffer), the dither offset, the C ABI.

## 2026-12-03 - Several neon rects, steps 0-1: `NeonInstance` extracted

On `feature/neon-multi-rect`, on top of `1a0d804`. Steps 0 and 1 of
[`neon-multi-rect-plan.md`](../design/neon-multi-rect-plan.md), recorded in
[`neon-multi-rect-implementation.md`](../design/neon-multi-rect-implementation.md).
`NeonRenderer` is now a thin layer over a `NeonPrograms` (the eleven programs,
their failure record, the NDC quad - shared) and one `NeonInstance` (everything
that describes a rect, and every pass): a pure move, no config, shader or
behaviour change. Verified against a baseline worktree of `1a0d804`: `check`,
`partition`, `shared-buffer`, `clock` and `sequence` pass with identical logs;
the `cover` set (306 frames), the page images (210) and metrics, the shared
buffer images (144) and the clock dump (30) are byte-identical; `time` in
`still` / `hue` / `intensity` / `lights` within 0.6% (Apple M2 Pro, median of 7
interleaved rounds). Open: step 2 (config and N instances); the uniform-block
bindings and the per-instance debug names it has to handle are listed at the
end of the implementation document.

## 2026-12-03 - Plan: several neon rects in one effect

Documents only, on top of `dce6d45`. [`neon-multi-rect-plan.md`](../design/neon-multi-rect-plan.md)
proposes 2-4 rects with a neon each and overlapping glows: `NeonRenderer`
split into shared programs plus a `NeonInstance` per rect, each instance's
blit and ring compositing its own complete glow over in z-order, and
`SharedBufferId::NEON` holding every rect combined through a new combine pass
(no pass and no new memory with one rect). Decided: over in z-order first,
screen between rects only if the device shows the notch where two hues cross
(computed: over halves the lower glow there). Open: D1-D9 in section 9 of the
plan - D8 keeps `OpaqueMode::ALL`, a whole-viewport clear, to the backmost
rect, D9 makes `enable` per rect. Section 10 is what the change does to the
features that exist. Nothing built.

## 2026-10-21 - The flare's ray needles are no longer cut in half (V36)

Not committed; on top of `4467d61`, the V32 entry below. The rest of the thirty-eighth
pass of [`review-findings.md`](review-findings.md).

- **The defect.** `lens-flare.frag` gives each of its `N` ray slots a hashed
  length (20 slots at the default `rayDensity`). The primary rays are 0 on the
  slot boundaries, so they never showed the jump between two slots' lengths;
  the sub needles PEAK there, and each half took its own slot's length. Every
  needle was a straight radial seam: up to 1.84 levels at 1080p, 0.64 at
  1000 px from the sun where the haze moves 0.002 a pixel. With V32's dither
  in, it was the only edge left in the haze.
- **Two cures built and compared**, the two the finding named, each in its
  own library, against the build before on six scenes (the default flare with
  the sun at 0.15 and 0.0, the band's rect, `rayDensity` 1.0 and 0.05, and the
  rays turning), rendered undithered into a float target (the probe zeroes
  `uDither` at the upload) on an AMD Radeon Pro 5300M at 1080p:
  - *mean*: the needle on boundary `k` takes the mean of the two slots it
    straddles - constant across it, changing at the slot centres, where it is
    exactly 0;
  - *blend*: the length interpolates linearly between slot centres.

  | | before | mean | blend |
  | --- | --- | --- | --- |
  | boundaries stepping over 2x the steps beside them (top / corner / dense / sparse) | 27 / 21 / 18 / 6 | 0 / 0 / 0 / 0 | 0 / 0 / 0 / 0 |
  | angle-0 boundary at 1000 px from the sun | 0.636 | 0.000 | 0.002 |
  | largest change against before | - | 1.09 levels | 1.08 levels |
  | pixels changed by over half a level | - | 0.32-0.85% | 0.24-0.66% |
  | the flare at 1.0, still (8 interleaved rounds) | 0.813 ms | 0.837 (1.032x) | 0.842 (1.039x) |

  The two differ by at most 0.1 level anywhere - at the needle's peak they are
  the same value. **Kept: mean**, the simpler and symmetric of two
  lookalikes. Both pay one more hash (`sin`) per fragment; the frame at 0.5
  with the rays turning is 1.026x. The primary rays and their hash are
  untouched, so the pattern - which rays are long - is the same.
- **Verified.** The tree's build renders byte-identically to the measured
  *mean* library on all six scenes; `neon-scale-check flare-reuse` (75 frames,
  0 mismatched) and `clock` pass.

## 2026-10-21 - The lens flare is dithered (V32), and its rays have seams (V36)

Commit `4467d61`, on top of `main` at `54a7479`. The thirty-eighth pass of
[`review-findings.md`](review-findings.md): V32 measured and fixed, V36 found.

- **Measured first.** A probe rendered the flare alone over black at
  1920 x 1080 (AMD Radeon Pro 5300M) through both resolution paths into
  RGBA8, and through 1.0 into an RGBA32F target as the unquantised reference:
  the default flare on a 960 x 540 rect at (480, 270) with the sun at
  `perimeterPosition` 0.15, 0.0 and 0.6, the band's 1840 x 1000 rect, and
  `intensity` 0.4. A pixel's plateau is the shorter of the horizontal and
  vertical runs of one 8-bit value through it - roughly the width of its band.
  - The haze has almost no distance falloff, so the flare lights the whole
    frame; with the sun at 0.15, 42% of it is at levels 1 to 16.
  - 1.0 was the reference rounded, nothing else: 35-63% of lit pixels in
    plateaus 32 px or wider, 20-44% in plateaus of 64, the widest 227-585 px.
    Each channel stepped at its own place, so the rings had coloured fringes.
  - 0.5 banded no wider (36-63%). It differed from 1.0 on 6-8% of the smooth
    pixels by at most 2 levels: the RGBA8 buffer's level boundaries,
    bilinear-read, snapped each contour to its 2 px grid - coarser stairs, not
    the diamonds V32 guessed. Its 13-18-level errors on the sun's core and rays
    stay into a float target: resolution, not rounding.
  - The cure, simulated on the CPU before building it: the reference plus the
    neon's noise, rounded, left 0.1-2.5%; the same noise on the RGBA8 buffer's
    bilinear read left 35.7% (against 37.2%) - R7's lesson for this layer.
- **Changed.** The spotlight's V27 split. `lens-flare.frag` dithers its own
  write at 1.0 (`uDither`); below it `mScaledBuffer` is RGBA16F with an RGBA8
  fallback (`SCALED_FORMATS`), drawn undithered, and the flare's own
  `lens-flare-blit.frag` - replacing `blit.frag`, which only the flare used -
  dithers per destination pixel after the bilinear read. Colour only, as the
  neon's: the layer composites premultiplied over, which would cancel noise on
  the alpha against a bright destination. No noise where the colour is an
  exact 0. The noise is `lens-flare-dither.glsl` (`@LENS_FLARE_DITHER@`), its
  amplitude `FLARE_DITHER_STEPS`. `lens-flare.frag` clamps its colour to 1
  itself, since the half-float buffer would keep the core's values above 1 and
  the bilinear read widen the saturated core. `uDither` joins `FlareInputs`.
- **Verified** against the build before, same probe, same GPU:
  - Plateaus of 32 px or more: 0.1-2.5% at 1.0 and 0.1-2.6% at 0.5 (exactly
    the simulation). Pixels whose 9 x 9 box mean - which removes the dither
    and keeps the contours - is more than a quarter level off the reference:
    28-48% -> 0.00-0.05% at 1.0, 30-48% -> 0.02-0.43% at 0.5.
  - 1.0 into a float target moves by the noise alone (|diff| at most 0.5,
    mean -0.0002); its alpha is byte-identical. At 0.5 the alpha moves by at
    most 1 level (the buffer no longer rounds it), the colour by under 1
    level, the dither included - the saturated core no wider.
  - The RGBA8 fallback, forced by refusing RGBA16F allocations: logged once,
    not retried; 1.8-7.4% and 0.16-1.65% - no bands, but diagonal streaks a
    texel wide, the spotlight's fallback trade.
  - An intensity-0 flare writes an exact 0 everywhere on every target, float
    included.
  - `neon-scale-check flare-reuse` (75 frames, 0 mismatched; reuse still
    3.2-4.0x) and `clock` pass.
- **Cost** (wall clock, 8 interleaved rounds, flare alone at 1080p): 1.0
  0.79 -> 0.81 ms (1.03x, still or with the rays turning); 0.5 still frames
  0.200 -> 0.213 ms (1.07x), rays turning 0.430 -> 0.454 ms (1.06x). The
  buffer is 4.1 MB at 1080p and 0.5, from 2.1.
- **Found: V36.** Every ray slot boundary is a seam: the slots' hashed
  lengths jump where the sub needle peaks, up to 1.84 levels at 1080p and 0.64
  at 1000 px from the sun where the field moves 0.002 a pixel. A dither does
  not hide it, and with the bands gone it is the only edge left in the haze.
  Fixed the same day - see the entry above.

## 2026-10-21 - A plan for lighting framed artwork (proposal)

Docs only, not committed:
[`spotlight-art-plan.md`](../design/spotlight-art-plan.md). Nothing in the
library changed.

- **What.** The phase-0 art spotlight mockup (a WebGL page outside this tree)
  previews lamps, smoke and artwork protection on framed art. Its ideas are
  worked out against `SpotlightRenderer` at `54a7479`: art protection in three
  levels (today's `ClipArea`, then residual colour and coverage plus a shade,
  then a cap), mount shadows from a lamp height, smoke read from an RGBA8 noise
  texture inside the beam pass, rays, laser edges, particles, per-lamp flare,
  and an exported config whose sweep is an `Oscillator` on the lamp angle.
- **Found.** The device's compositor decides what protection has to do. The
  alpha-0 bug of 2026-09-17 fits two blend models, straight alpha and
  premultiplied with colour clamped to alpha. Worked by hand and in the plan's
  bench: under straight alpha every part of a beam dimmer than the art darkens
  it, and under either model coloured light strips the art's other channels
  (tungsten at peak 0.7 leaves 83% of a bright pastel strip darker than the art
  even premultiplied). The desktop demo, whose window is opaque, shows none of
  it.
- **Decided.** Nothing yet; the plan's section 8 lists D1 to D7.
- **Open.** Phase 0: a compositor probe in `DebugRenderer` to settle the
  device's model, and a composite view in the demos. The mockup's own source
  is needed for the questions in section 9.

## 2026-10-21 - The glow field's bake no longer culls (V35)

Commit `054811f`, on top of `add_shared_buffer_architecture` at `cdf4a12`;
the finding is the thirty-seventh pass of
[`review-findings.md`](review-findings.md).

- **Found by `sequence`.** Seed 1, sequence 13, frames 69-71 failed `normal`:
  held frames under a rotating hue at scale 1.0 with an outside cutoff, the
  frame within 1 level and the shared buffer 200 levels off. It was one texel,
  on the rounded corner's outside-cutoff guard edge, and `--isolate` named the
  glow field. The shader refactor that split `neon-field.frag` and the tree
  before it failed the same three frames.
- **Cause.** Pass 1f bakes the field onto its own region through that
  region's projection, so a texel's `vPos` there differs from pass 1b's in the
  last bits, and it ran pass 1b's culls itself. On a texel right on a cull's
  boundary it culled where pass 1b kept (alpha 199), and pass 1c, which repeats
  the culls from pass 1b's own `vPos` (I76), kept the texel and composited the
  bake's 0.
- **Fix.** The bake culls nothing (`neonShade`'s `cull`, false under
  `fieldBake`): pass 1c's culls are the only ones the field's pixels get, and
  the ring field's composite needed none, since its masks are exactly 0
  wherever the ring culls. That left `uGlowSide` unread in the bake, so
  `UploadEdgeMaskUniforms` takes what each program reads of the cut
  (`CutReads`) and no longer sends it there, as I63 did for the softness.
- **Verified.** `sequence` 3 failing frames -> 0 (`normal` buffer 200 -> 1).
  On 100 x 150 the same three were `normal`'s only failures in 15,000 frames,
  and after it has none; `exact`'s one failure there, before and after, is
  V29's (sequence 70, frame 45). `check`, `partition` and `shared-buffer` pass.
  The bake now shades the few px between a cull and the quad edge on the frames
  it bakes: `time --mode intensity` on four scenes at 1.0 and 0.5 (M2 Pro)
  moved nothing past run-to-run noise. The `cover` set (306 frames) and the
  210 page images are byte-identical before and after, and the page metrics
  match.
- **Open.** Unchanged: V9, V16, V18, V29, V32, I13, I18, I82, I83, I84, I86,
  I88, I90, I91, I92.

## 2026-10-20 - Three full-tree reviews, and the fixes they led to

Commits `9ee0728` to `f153e1c` on `add_shared_buffer_architecture`; the
findings are the thirty-fourth to thirty-sixth passes of
[`review-findings.md`](review-findings.md), and what a host has to change is
section 7 of [`upgrade-notes.md`](../guides/upgrade-notes.md). Every fix was checked
against a throwaway probe that reproduced it first; the neon changes also
against `neon-scale-check check`, `shared-buffer`, `clock`, `partition` and
`sequence`.

- **Time.** Rate-driven phases are integrated rather than `time * rate`
  (`PhaseAccumulator`, V30, `eb5bc17`): the neon's and the debug strip's hue,
  the flare's rays and the droplets. Animation elapsed time and
  `Modulator::Evaluate` are doubles (I78, `1a4b1ad`). The 210 page images are
  byte-identical before and after; the `shared-buffer` gate's moving-rect
  comparison now uses an effect whose hue rate never changed, since a phase is
  now a function of the rate's history.
- **Animation.** Callbacks may attach and detach while the manager or a group
  walks its list (I77, `9a0b5fd`, was a use-after-free under ASan).
- **Neon.** The light blocks are packed every frame, ungated (V28, `99f9073`):
  `sequence` failed 24 frames before and passes after. The glow field's
  composite repeats pass 1b's discards (I76, `939127f`): `sequence --seed 1`'s
  shared-buffer error 213 -> 1 level, no frame pixel moved.
- **Colour.** HSV / HSL blends toward an achromatic stop keep the other stop's
  hue (V33, `b8551a7`); a colour fade retargeted mid-flight is chased (V34,
  `fead9ea`; one-second drag lag 0.77 -> 0.09).
- **Droplets.** The band is rebuilt when `glowSide` changes (V31, `940ca62`).
- **C ABI.** Calls before init return an error instead of crashing (I79,
  `9ee0728`); non-finite floats and non-positive preset durations are refused
  (I80, `35bc6b9`); `el_animation_destroy` clears its callbacks (I89,
  `d61ff91`).
- **Utilities.** Capture works under a multisampled window and with a host
  pack buffer bound (I85, `df244bf`); uniform lookups no longer build a
  `std::string` (I81, `532a8ed`: 1000 -> 0 allocations over 1000 frames with a
  long name); segment ids never wrap to 0 (`f7c98ef`); the unused contour
  tracer and `PathUtils` are removed (`f153e1c`).
- **Docs.** The seven stale descriptions of the hue phase (I87, `b942c80`), and
  this round: the light blocks in the onboarding guide, the field composite,
  the cross-fade, the hue-space blends and segment ids in the references, the
  upgrade notes.
- **Checked and clean.** No uniform is set while another program is bound
  (instrumented copy of the tree, every gate, all five layers; a deliberate
  misuse logged 2002 lines); degenerate viewports and rects raise no GL error.
- **Open.** I86 (per-frame logging on Linux) and the demos' float frame delta
  were left by decision. New and open from the third pass: a modulator sequence
  that contains itself hangs evaluation (I90), a second `el_effect_init` drops
  the animations and the clock (I91), an animation on two effects runs at
  double speed (I92); and it re-measured I13, the flare's `pow` of a
  negative base below `ghostSize` 0.6. Still open from before: V9, V16, V18,
  V29, V32, I13,
  I18, I82, I83, I84, I88.

## 2026-10-19 - The clock is a double; shaders get bounded phases

Commit `3ee57bf`. `Clock`, `BaseRenderer` and every renderer's time path, four
shaders, `droplets-tuning.h`, and a `neon-scale-check clock` mode.

- **The defect.** `Clock` accumulated `float mTime += deltaTime`, and that
  float went to the shaders as `uTime`: the neon's hue (`si - uTime *
  uHueRotationRate` in the emission pre-pass, the same in `neon.frag`'s
  gradient alpha read and the debug strip), the droplets (`uTime * 0.2 *
  uSpeed`) and the flare's ray spin (`time * rotationRate * 2 pi`). At 60 fps,
  10 s of frames moved the clock 9.375 s after 0.5-2 days of uptime, 18.75 s
  after 3.1-4 days, and 0 s past 2^19 s (~6.07 days): the hue, the drops and
  the rays ran at the wrong speed, then stopped. Edge devices run the effect
  for days. Per-animation elapsed time was never affected (LOOP wraps it).
- **The clock.** `Clock::mTime`, `GetTime` and `SetTime` are `double`, and so
  is the `time` every renderer is handed (`BaseRenderer::Update`,
  `RenderOffscreen`, `Render`) - double rather than a wrapped float because the
  wrap a phase needs depends on its rate, which only the renderer knows. A
  host's own renderer has to change its overrides (`docs/guides/upgrade-notes.md`
  section 6); the C ABI has no clock-time function, so no export changed.
- **The phases.** No shader is handed an absolute time any more; each renderer
  reduces it in double on the CPU (`GetCyclePhase`, `WrapPeriod` in
  `animation/clock.h`):
  - neon and debug strip: `uHuePhase = fract(time * hueRotationRate)` replaces
    `uTime` and `uHueRotationRate` in `neon-emission.frag`, `neon.frag` and
    `neon-lut-debug.frag`. The emission table's key is now the phase itself
    (`EmissionBake::huePhase`; `EmissionInputs` lost `hueRotationRate`, which
    the pass no longer uploads) - still exact, and at rate 0 the phase is 0 at
    every time, as the old key's rate test was. `RenderOffscreen` computes it
    once and hands it to `Render`'s ring pass through `FrameState`.
  - flare: `uRotation = GetCyclePhase(time, rotationRate) * 2 pi`. The shader
    reads it only through `mod(a, 2 pi)` and `sin(a * N / 2)` with N whole, so
    the wrap is seamless.
  - droplets: `uDropTime = WrapPeriod(time * 0.2 * speed, 2048)`. The field is
    not periodic on its own - the trickling layers scroll their grid and hash
    each cell's row - so the shader now hashes the row modulo
    `DROPLET_HASH_ROWS` (3072), the number of rows a 2048 wrap scrolls in both
    layers. The wrap then lands every cell on one with the same hash and
    sub-cell offset, and every `fract(t + n.z)` lines up: no seam. The modulo
    is an identity until a row on screen reaches 3072, late in the first ~2.8 h
    period at speed 1. Rows would repeat on screen only past ~3072 rows of the
    fine layer, ~10,000 px at a 1 px cell (`droplets-tuning.h`).
- **Verified** (Apple M2 Pro, Release). `neon-scale-check check`, `partition`
  (1000 configs, 0 overlap, 0 gap) and `shared-buffer` pass; `generate
  --images` against the build before is byte-identical on all 210 page images
  (they draw at time 0). The new `neon-scale-check clock` sets the clock to
  870400 s (~10.07 days, a whole number of cycles of every phase involved):
  600 frames of 1/60 s advance it 10.000000522 s, exactly their sum (a float
  accumulator: 0 s); the hue phase steps within 5.1e-8 of a cycle of rate / 60;
  30 frames of neon (hue rotating), droplets, flare (rays spinning) and the
  debug strip match the same frames from 0 byte for byte, and the first and
  last differ by up to 154 levels. The same mode built against the library
  before fails all three (clock 0 s, frames up to 174 levels off the run from
  0, first and last within 1 level - frozen). At an ordinary uptime the phases'
  rounding moved from the GPU to the CPU: 120 frames from 0 differ from the
  old build by at most 2 levels on 0.015% of pixels (`clock --dump` + `diff`).
- **Open.** The other time inputs are deltas (`Update`'s `deltaTime`, the
  gradient ring's cross-fade, the glow coverage table's release timer) and
  per-animation elapsed times, which stay float and stay bounded. A
  `Modulator` evaluated on the absolute clock by a host would narrow it to a
  float again; `modulator.h` now says to use an animation's own elapsed time.

## 2026-10-19 - C ABI: enum inputs validated, `OpaqueMode` parity pinned

Commit `b692d63`. `lib/capi` and `FieldBoundAnimation` only; no exported signature
changed.

- **Asked for.** A review found the C boundary sound (no exception escapes,
  handles and indices are checked) with two gaps: `OpaqueMode` was the one
  mirrored enum without parity `static_assert`s, and enum-typed setters stored
  any integer a foreign caller passed and returned `EL_SUCCESS`.
- **Parity.** `capi-internal.h` now asserts all five `OpaqueMode` values against
  `el_opaque_mode_e`. `EndAction` and `AnimationState` convert through switches
  that name every enumerator on both sides (the default arm only catches
  foreign integers), so they stay assert-free, as the comment there says.
- **Validation.** One `isValid(el_*_e)` predicate per mirrored enum a setter
  stores through `static_cast`, each a switch with no default (so `-Wswitch`
  flags a new enumerator), behind `VALIDATE_ENUM`. Out-of-range values now log
  and return `EL_ERROR_INVALID_PARAMETER`, leaving the config untouched, in
  `el_effect_set_winding`, `_opaque_mode`, `_glow_side`, `_blend_space`,
  `_segment_blend_space`, `_preserved_segment_blend_space`, `_arc` (blend
  space), `_spotlight_clip_mode`, and every `el_animation_add_*field` binder
  (config, segment, preserved segment and its stop, arc, spotlight, arc stop,
  segment stop). `el_animation_from_modulator` returns null on a bad field.
- **Negative indices.** `VALIDATE_INDEX` added to `add_segment_field`,
  `add_arc_field`, `add_spotlight_field`, which cast to `size_t` unchecked
  (a negative became ~2^64 and bound a slot that never exists), and to
  `add_arc_stop_field` / `add_segment_stop_field`, which lacked it too.
- **Log once.** `FieldBoundAnimation`'s write helpers logged an error on every
  `Apply` while a binding's index was out of range, i.e. every frame after a
  host shrank a pool. Each binding that can go out of range now carries a
  `mutable outOfRangeLogged`: the first miss logs, later misses are silent, and
  the next successful write re-arms it. Binding structs grew one field; the
  `push_back({...})` aggregate inits are unchanged.
- **Verified.** Both demos and the C library build. Through `ctypes` against
  the built dylib: out-of-range winding / opaque mode (5, -1) / glow side /
  blend space / clip mode / field enums and negative indices return -4
  (`EL_ERROR_INVALID_PARAMETER`); valid values still return 0. No renderer
  output is touched.
- **Open.** `el_animation_set_end_action` and the playback setters still
  coerce an unknown value to the default through their helpers instead of
  rejecting it.

## 2026-10-19 - The neon's reduced buffer shared with the other renderers

`17046b2` - `b4fe8c2`; the review's follow-up (the "Reviewed" item below)
uncommitted. AMD Radeon Pro 5300M.

- **Asked for.** The neon's scaled buffer - line and glow, no opaque fill -
  shared with the library's other renderers, with no extra draw: the buffer
  the neon already renders, handed out as a `Framebuffer`.
- **What changed.** A core registry, `SharedBufferRegistry`
  (`buffer/shared-buffer-registry.h`), owned by `EdgeLightingEffect` and handed to every
  renderer it registers (`BaseRenderer::GetSharedBufferRegistry`). The neon publishes
  `SharedBufferId::NEON` on every frame that draws the glow - its own
  `mScaledBuffer`, the uv map from `gl_FragCoord`, the viewport and a version
  that moves when it redraws - and a reader takes it with `Get` in its Render.
  Internal only: no C ABI, no host accessor. A first version published only
  while a reader requested it; made unconditional the same day, which removed
  the request counting, the demand-change invalidation and a uniform, for no
  measurable cost.
- **The one thing in the shader.** I62 reverted: pass 1b and its field bake
  shade the filament again (`filamentLit` no longer reads `uBlitOwnsCut`), so
  the buffer holds the line; the blit still never reads those texels. The cut
  and the cutoffs stay out of the buffer - only the blit can apply them at full
  resolution - and a reader applies them itself if it wants them.
- **Measured.** Every final frame byte-identical against the build before:
  the `cover` set (306 frames, 1080p and 4K) and all 210 page images. Frame
  time after / before, geometric mean over the twelve scenes: 1.006 / 1.007
  (arc-wipe, 0.5 / 0.25), 0.949 / 1.001 (intensity), 0.983 / 1.000
  (segment-travel) - noise. No memory. `neon-scale-check shared-buffer` (new):
  a probe renderer is handed the buffer on every scene and scale, still and
  through the field's composite (66 of 72 hue cells), with 0.94-1.24 of the
  frame's light on the line, against 0.58-0.89 for a scratch build without the
  filament, which the gate fails. `check` and `partition` pass. Four guide
  figures of intermediate buffers have the line again; re-rendered on the AMD,
  the other 65 left as committed (rendering them here moves nearly all of them
  by the GPU alone).
- **The whole viewport.** The reduced buffer, and so the shared buffer, now
  covers the whole viewport at the scale (`GetViewportRegion`), so a reader's
  uv is `gl_FragCoord.xy / viewport`; it used to be a region round the rect,
  capped at exactly this. The glow's field keeps a region of its own - the
  glow quad's box as a window of the same grid (`GetFieldRegion`,
  `GetSubWindow`) - so it is used where it was (66 of 72 hue cells, as before),
  and a write clears only that window and the last write's (`mScaledDirty`),
  every other texel being 0 already. 4.1 MB at 1080p and 0.5 whatever the rect;
  `mScaledOuter` and `GetBufferRegion`'s viewport cap are gone, unused.
  Measured on the AMD at 4K against the region build: hue frames 1.00-1.01x,
  still frames 1.00-1.03x (12 rounds on the worst scene), arc-wipe frames
  1.01x over the twelve scenes, intensity frames 1.03-1.13x with identical GPU time (the scissored clear
  costs the driver CPU time, and those frames are CPU-bound - with no clear at
  all they ran 0.93x, the old region's full clear being ~7%), a full clear of
  the viewport-sized buffer 1.2-1.65x, which is why the clear is windowed.
  Frames within 1 level of the region build: the blit's uv map and pass 1b's
  projection take other constants, so a few bilinear weights and texel
  positions round differently (306 `cover` frames pass `diff`, max 1; 97 of
  144 buffer dumps texel-identical, the rest within 1 but 2 texels of
  `bounded_band` at 0.75 that sit on a discard boundary past the outside
  cutoff, where the blit masks them to 0). The windowed clear is
  byte-identical to a full clear.
- **Cleaner architecture.** The buffer is now a core object, `SharedBuffer`
  (`buffer/shared-buffer.h`): it owns the GL buffer, its format tier, the
  windowed clear, the version and a ready flag, where `NeonRenderer` held four
  loose members and three methods for them. `SharedBufferRegistry` is two calls -
  `Register` (once, from `Initialize`; a second producer is refused) and `Find`
  (a `shared_ptr<const SharedBuffer>`, which never dangles: a reader holding it
  past the effect's life finds a released, not-ready shell) - with no
  per-frame publish or withdraw (five withdraw sites and a `published` flag
  gone). The registry reaches renderers privately (`friend
  EdgeLightingEffect`), and the frame has two phases: the effect runs every
  layer's `RenderOffscreen` before any layer's `Render`, so a reader sees this
  frame's buffer wherever it sits in the layer order (the gate now checks a
  reader before the neon against one after it), and every layer's offscreen
  work lands before the first draw to the caller's target. `NeonRenderer`'s
  `Render` split at its old phase boundary, with `FrameState mFrame` between
  the two. Byte-identical to the build before (306 `cover` frames, 210 page
  images, 144 buffer dumps); timing within noise (0.99-1.07x at 4K); `check`,
  `partition` and `shared-buffer` pass. The debug inset lost its outline,
  which only ever traced the viewport now.
- **Names.** One noun for one concept: the object is `SharedBuffer`, its slot
  key `SharedBufferId`, and the directory of them `SharedBufferRegistry` (it
  allocates and draws nothing, so not "the buffers"), with `Register` /
  `Unregister` / `Find` and `BaseRenderer::GetSharedBufferRegistry`; files
  `buffer/shared-buffer.h` and `buffer/shared-buffer-registry.h`. They were
  `SharedTarget`, `SharedBuffers`, `Produce` / `Read` - two nouns, "buffer"
  and "target", for the one thing, and the only plural class name in `lib/`.
- **Rechecked.** `core/edge-lighting.h` had started pulling in glad and the
  log macros (through `base-renderer.h` -> `shared-buffer-registry.h` ->
  `gl/framebuffer.h`), which collides with a host's own GL headers; the
  registry now only declares `SharedBuffer`. A probe walking one
  effect through a moved, shrunk, rescaled, resized, off-screen and one-sided
  rect found no stale texel left by the windowed clear (every step within
  0.25/255 of a fresh effect - the gather's reuse, I55), and a reader drawn
  before the neon seeing the previous frame's version, which the two-phase
  frame (above) has since ended.
- **Debug view.** `DebugConfig::showSharedBuffer` (with `sharedBufferInsetSize`):
  `DebugRenderer` draws the buffer as an inset in the bottom-left corner, one
  block per texel (`texelFetch`, `shared-buffer-debug.frag`), and a frame round
  where its map puts it - read through `GetSharedBufferRegistry()`, so it is the first
  internal reader. Toggled from the C++ demo's Debug section; no C ABI setter,
  so the C ABI demo has no toggle.
- **Reviewed.** A review of the branch found two claims the code fell short
  of. No gate exercised the windowed clear's second half, the last write's
  window: every `shared-buffer` cell changes the scale, which reallocates the
  buffer and clears it whole, and no frame shows a stale texel. A scratch build
  that cleared only this write's window left 2790-218880 stale texels (scales
  0.125-1.0, up to 47/255) and passed `check`, `partition` and
  `shared-buffer`. The gate now moves and shrinks the rect at every scale and
  compares the buffer with a fresh effect's texel for texel: 0 here, and the
  scratch build fails at every scale. And "every layer's offscreen work lands
  before the first draw to the caller's target" held for the neon only: the
  lens flare and the spotlight still drew their scaled buffers inside
  `Render`, 4 offscreen clears and draws after the first composite on a frame
  with every layer at 0.5 (counted by hooking `glDrawArrays` /
  `glClearBufferfv`). Both now draw in `RenderOffscreen` and blit in `Render`
  (a `FrameState` between them, and a `Render` with no `RenderOffscreen`
  before it runs that phase itself, as the neon's does): 0 such draws on every
  scene, and 48 captures - flare, spotlight and all-layer scenes at scales
  1.0-0.25, an odd viewport, a host scissor, a reordered stack, a host calling
  `Render` directly, a rotating hue - byte-identical to the build before.
  The spotlight's screen blend, which all three of its draws take, is set in
  one place (`UseScreenBlend`). Plus the stale names it found in comments and
  docs (`GetSubRegion`, `mScaledBuffer` for the neon's buffer).
- **Open.** No renderer but the debug view reads the buffer yet. The buffer is
  the viewport's size whatever the rect's, so a window drag reallocates it on
  every frame, and at scale 1.0 a 4K viewport holds 66 MB of RGBA16F. A reader
  that has to process the buffer offscreen (a blur, a downsample) has no slot
  for it: in its own `RenderOffscreen` it sees this frame's buffer only when
  it sits after the neon in the order, and in its `Render` it splits the
  caller's run. The four figures should be re-rendered on the M2 with the rest
  at the next full `neon-guide-figures` run.

## 2026-10-15 - V27: the spotlight's dark tail below scale 1.0

Uncommitted. AMD Radeon Pro 5300M. V27 in
[`review-findings.md`](review-findings.md) has the detail.

- **Reported.** The spotlight "is not good" at a low `resolutionScale`.
- **Cause.** The neon's R7 again, on the spotlight's own reduced buffer: it was
  RGBA8 and dithered per texel, so the bilinear blit read a tail already
  rounded to one-level plateaus and averaged the noise into texel-wide mottle -
  blocky, diamond-shaped contours at 0.25 and 0.125 where 1.0 is smooth.
- **What changed.** The buffer is RGBA16F (RGBA8 fallback, which keeps the
  in-pass dither); `spotlight.frag` writes it undithered (`uDither`); a new
  `spotlight-blit.frag` dithers once per destination pixel after the read, with
  the noise shared through a new chunk, `spotlight-dither.glsl`.
  `blit.frag` is now the lens flare's alone.
- **Measured.** Tail pixels off 1.0 by over half a level after a 9 x 9 box
  filter, at 0.25: 3,586 -> 49 (wide soft lamp), 6,472 -> 0 (five-lamp fan).
  1.0 byte-identical. Scaled frames 1.04-1.08x at 1080p; the first blit cost
  1.26-1.33x, almost all of it from reading `gl_FragCoord` in a full-viewport
  pass and writing noise over empty pixels - both removed. Buffer memory
  doubles (4.1 MB at 1080p and 0.5).
- **Open.** Unchanged by this and inherent to the scale: small bright features
  (a narrow beam's head) are under-sampled - 24 levels off at 0.25. Only
  measured on the AMD; the device should get one look at 0.25 over a dark
  background.

## 2026-10-13 - Stale documents cleared; V16 re-measured on the M2 Pro

`abd2ece` for the documents. Apple M2 Pro.

- **Documents.** Six records of finished work removed (`architecture-design.md`,
  `multiple-arcs-design.md` and the four comparison documents, with their
  images); four of them were already recorded as removed on 2026-10-09 but
  never deleted. The pages that still described the direct path at 1.0, the
  inline gather, the "optimized" renderers or a field that refuses segments
  were brought up to the code: `emission-prepass.md`'s pass table, the
  guide's Parts 2.1, 5.5, 6 and 7.4, the three neon pages, `implementation.md`.
  `CLAUDE.md` had lost the droplets, lens flare and debug renderers' entries
  in `2bfd098`; restored.
- **V16 re-measured.** Not fixed, but explained. Steady frames are within 1
  level since V24 (`f54372a`, bisected); frames that shade the ring directly -
  every frame of an animation - still read up to 5 levels off at the corners
  (8 at `cornerRadius` 120). The cause is the ring's mesh, which moves with the
  scale: pinning `GetRingWidth` makes the reduced scales match 1.0 exactly.
  Addendum 2 of V16 in [`review-findings.md`](review-findings.md) has the
  numbers and two candidate fixes; neither is built.

## 2026-10-09 (late night) - I63: a uniform the field bake compiles out

`1d9f509`. I63 in [`review-findings.md`](review-findings.md) has the detail.

- **Reported.** On Tizen: `uniform 'uGlowSideSoftness' not found` on
  `NeonRenderer.Field`.
- **Cause.** The field bake returns at the grade, before the one-sided cut,
  which is the uniform's only reader, so an optimising compiler drops it; the
  shared upload still set it. Harmless, and as old as the bake; Apple's GL
  keeps the uniform, so it never showed on the Macs.
- **What changed.** `UploadEdgeMaskUniforms(..., cutSoftness)`: the bake alone
  is not sent it.
- **Measured.** Byte-identical frames, `check` identical, nothing logged on the
  AMD. Every neon program's uploads audited against what its variant reads; no
  other uniform is dead anywhere. Open: confirm on the device.

## 2026-10-09 (late night) - V26: one corner of a one-sided glow

`d07140f`, on top of V25. AMD Radeon Pro 5300M. V26 in
[`review-findings.md`](review-findings.md) has the detail.

- **Reported.** With `GlowSide::INSIDE`, the top-left corner was not sharp
  while the other three were - for some rects, not all.
- **Cause.** Every edge ramp was sized by `fwidth(d)`. On a sharp corner's
  vertex pixel the 2x2 quad can hold both outside neighbours, so `fwidth` reads
  2 and the ramp doubles: that one pixel came out at 0.84 (the opaque fill's
  at 0.75). The quad's parity decides which corners, so it moved with the
  rect's position.
- **What changed.** `sdRoundBoxFwidth` in `neon-sdf.glsl` - the SDF's analytic
  gradient against the position's derivatives - in `neon.frag`,
  `neon-field.frag`, `neon-blit.frag` and `black-rect.frag`.
- **Measured.** Random rects' four corners agree within the dither (up to 40
  levels before; the fill 64 -> 0) for an inside glow, an outside glow, an
  inside cutoff at softness 0 and the fill, at 0.25-1.0. Two-sided scenes
  byte-identical; `check` identical, `partition` passes; five guide figures
  move by 1 level. Cost +0.005-0.008 ms on still frames of the one-sided
  scenes at 0.5 (`glow_inside` 0.090 -> 0.098), nothing measurable elsewhere.

## 2026-10-09 (night) - V25: an arc's end on a sharp corner

`4b8e699` (the header comments in `f809b8f`), on top of `fb6f06f`. AMD Radeon
Pro 5300M. V25 in
[`review-findings.md`](review-findings.md) has the detail.

- **Reported.** The arc wipe, started from position 0: the tail parked on the
  top-left corner was asymmetric, with a hard cut.
- **Cause.** The filament read one coverage per fragment, at its NEAREST
  perimeter point, and inside a sharp corner that map jumps across the
  diagonal - fragments nearer the unlit edge dropped the lit edge's light, so
  the end ramp's inside half was cut along the diagonal. The same at every end
  passing within the filament's reach of a corner tighter than that reach.
- **What changed.** The filament is a max over the outline's pieces (four
  straights, four corner arcs), each at the fragment's distance from it and the
  coverage at its own nearest point (`filamentPieceDistance`, `perimeterAt`,
  `filamentCover` in `neon.frag`); `perimeterPosition` is gone.
- **Measured.** The corner ends symmetric and soft; changes confined to the
  corners' boxes (up to 132 levels there). Uniformly lit rings, a ring with a
  translucent stop and a segment on a corner byte-identical; `check` identical
  to the build before, `partition` passes, all 69 guide figures
  byte-identical; direct against field within 1; an end swept through a
  corner in 0.5 px steps never pops. No measurable cost: `time` geometric
  means 0.94-0.99 after / before on still, arc-wipe and segment-travel at 1.0
  and 0.5, inside the 1.13x round-to-round spread.
- **Open.** On a rect smaller than twice the filament's reach a lit edge's
  filament now crosses the interior rather than stopping at the spine -
  correct, but a visible change on tiny rects with a fat soft line. Nothing
  timed on the M2 Pro. The onboarding guide and the reference pages still
  describe the nearest-point read.

## 2026-10-09 (evening) - The glow coverage table at the resolution each light needs

[`neon-glow-cover-resolution-plan.md`](../design/neon-glow-cover-resolution-plan.md)
built in `498ed6f`, its documents in `fb6f06f`, on top of `14ef6c7`. AMD Radeon
Pro 5300M; I59-I62 in
[`review-findings.md`](review-findings.md) and the plan's section 11 have the
detail.

- **Tooling (step 0).** `neon-scale-check` gained the frames of the original
  report: `time --mode lights --arcs N --segments M`, `--mode resize`,
  `--set cover` / `--scene` / `--scales`, `--gpu` / `--passes` (per-pass timer
  queries through `PassRecorder`) and the first frame's time; `generate --set
  cover` (17 animated scenes, the plan's prototypes among them) and `diff`,
  the plan's criterion as an exit code.
- **Found on the way.** `GL_TIME_ELAPSED` on this GPU reads 3.6-4.0x the
  wall-clock time of the same frames, steadily: every timer figure measured
  here before (`neon-animation-perf-analysis.md`, the plan's sections 2 and 6)
  is a ratio, not milliseconds. The band's "4.0 ms" eight-segment frame is
  1.05 ms.
- **What changed.** The table's layout is a parameter stored with it (I59,
  byte-identical); its width follows the rect and the halo width, 256-1024
  columns (I59); the segments are baked into a narrow table of their own and
  copied in by a fill pass, `neon.frag` unchanged (I60); each bell is cut at
  4.24 sigma instead of 5 (I61); pass 1b no longer computes the filament the
  ring always redraws (I62, byte-identical).
- **Measured.** Wall-clock at 0.5 with every light changing length: the band
  with eight segments 1.05 -> 0.61 ms (1.72x), four arcs and four segments
  0.87 -> 0.63 (1.38x); the 960 x 540 rect with eight segments 1.44 -> 0.92
  (1.57x); arcs alone 1.05-1.10x; still, hue and resize frames unchanged. In
  timer units every row landed on the plan's estimate. Memory 1.0 MB -> 0.25-0.69
  MB for a default glow (1.0 still for a thin glow on a large rect), plus
  64-125 KB of segment table. Every step within 2 levels and 99.9% of lit
  pixels within 1 of the step before; `check` and `partition` pass throughout.
- **Decided.** The plan's 8-node rule was built and NOT taken: alone it read 3
  levels off a long, bright segment, under the criterion. Overhangs and the
  criterion itself (the plan's decisions 1 and 2) unchanged.
- **Open.** Nothing timed on the M2 Pro; the 8-bit fallbacks at the new widths
  unmeasured.

## 2026-10-09 (later) - V24: the gap between the edge ring and the blit

`f54372a`, on top of `063603f`. Measured on an AMD Radeon Pro 5300M. V24 in
[`review-findings.md`](review-findings.md) has the detail.

- **Reported.** A gap between the ring band and the lit area outside it.
- **Cause.** Not the partition (`partition` passes) but the ring's field: its
  bake drew the ring mesh into the TRANSPOSED side strips, where a ring edge
  snapped onto a pixel centre goes to the other side of the fill rule, so the
  composite drew pixels whose texel was never baked - a 1 px dark seam the
  height of a side strip, on ~1% of configs, at every scale.
- **What changed.** `renderRingFieldPass` draws the layout's whole box per
  strip (`mRingField.box`), clipped by the strip's viewport, so every texel is
  baked whatever the rasteriser does with an edge.
- **Measured.** Direct-vs-field pixels over 8 levels 303 -> 2 on 400 random
  configs (the 2 are an unrelated corner pixel, unchanged); 1-level flips
  0.87% -> 0.91% of lit pixels; directly shaded frames byte-identical; `check`
  and `partition` pass; the bake frame no slower.
- **Open.** Two single pixels at a nearly square corner differ 10-17 levels
  between the ring shaded directly and its field, before and after this change.

## 2026-10-09 - The references follow V23 and R7

`063603f`, with the two entries below. Apple M2 Pro.

- **The comparison page** (`docs/pages/neon-resolution-scale-comparison.html`) was
  regenerated as `tools/neon-scale-check/README.md` describes: `542dad4` built
  in a scratch tree, `generate --mode hue` three times per build interleaved,
  one image run, `update-page.py`, the images copied over. `542dad4`'s metrics
  reproduced the page's exactly. `check` passes again, drift 0 on all twelve
  scenes.
- **What the page now shows.** Every reduced scale p99 1 against 1.0 (max 2,
  but `small_rect`: 3 at 0.25, 10 at 0.125). With the hue rotating every scale
  costs about the same, 0.13-0.18 ms, since the fields serve that frame below
  1.0 too; only `small_rect` gains clearly from a lower scale there (2.0x at
  0.25). Its notes, lede and two findings were rewritten - they described the
  2026-10-06 tree, before I47-I58.
- **The guide's figures** were rerun: 58 of 68 moved (the dither touches every
  final frame). `docs/pages/neon-shader-outputs.html` names the reduced buffer's
  new format and the blit's dither.
- **Open.** The dither's cost on the target GPU; the guide's prose is still
  stale since I44.

## 2026-10-08 (night) - R7: the output is dithered

`063603f`, on top of V23. Measured on an Apple M2 Pro. R7 in
[`review-findings.md`](review-findings.md) has the detail.

- **Reported.** "Many banding circles" on the same capture: the glow's dark
  tail rounds into one-level plateaus up to 17 px wide outside and 32 inside,
  concentric round the corners.
- **What changed.** `neonDither` (`neon-grade.glsl`, `OUTPUT_DITHER_LSB`):
  +/- half a level of interleaved gradient noise on the colour of the blit, the
  edge ring and the ring field's composite - the three writes to the caller's
  framebuffer. And `mScaledBuffer` is RGBA16F (RGBA8 fallback,
  `SCALED_FORMATS`): with an 8-bit buffer the plateaus are baked in before the
  blit, and the dither alone left the rings (measured).
- **Image.** Widest plateau 17 -> 7 px outside, 32 -> 10 inside; block means
  unchanged (-0.01 levels). Reduced scales moved closer to 1.0. `partition`
  passes; the field composite within 1 level of direct.
- **Cost.** ~+0.01 ms a still frame at 1080p at every scale (timer query; the
  dither, most likely by defeating framebuffer compression), +0.02 at 0.5 and
  +0.13 at 1.0 on the reported 3600 x 2126 frame (the half-float read). The
  reduced buffer's memory doubles (1.6 -> 3.2 MB for 800 x 500 at 1080p at 0.5).
  Unmeasured on a Mali tiler.
- **Open.** Whether that cost is acceptable on the target is the owner's call;
  `OUTPUT_DITHER_LSB` 0 turns the dither off. (`check`'s references were
  regenerated on 2026-10-09.)

## 2026-10-08 (evening) - V23: the bloom fades out instead of stopping on a crease

`063603f`, on top of `457ec75`. Measured on an Apple M2 Pro. V23 in
[`review-findings.md`](review-findings.md) has the detail.

- **Reported.** A demo capture (1800 x 1063 rect, glowRadius 5, bloom 0.52,
  scale 0.125): no smooth transition where the glow ends - a hard-edged dark
  rectangle `reach` (340 px) inside the line, a rim the same distance out.
- **Cause.** The bloom's pedestal lands it on 0 at `reach` with its slope still
  on. Inside, nothing hid that crease; outside, the quad-edge fade did, but
  starting at 0.8 of the margin it steepened the tail before flattening it.
- **What changed.** Each piece's bloom (straights and corner arcs) is faded by
  its own distance, both sides, from `BLOOM_FADE_START_FRAC` (0.5) of `reach` -
  the latest start that does not steepen the tail - floored at a cutoff's end
  as the quad-edge fade is (`neon.frag`, `neon-tuning.h`).
- **Image.** At most 6 levels, in the bloom's outer half. Reduced scales against
  1.0 within their bounds (max moved by 1 in three cells); the field composite
  within 1 level of direct shading; `partition` passes (seeds 1, 7).
- **Cost.** Arc-wipe frames 0.967x at 1.0, 0.973x at 0.5; still frames
  unchanged.
- **Open.** `check` failed at 1.0 on five scenes (drift 3-6 against the
  committed images, bound 2) until the references were regenerated on
  2026-10-09 (above).

## 2026-10-08 (later) - D3: the fields take segment configs

On top of `d54465a`. Measured on an Apple M2 Pro, 1920 x 1080. I58 in
[`review-findings.md`](review-findings.md) has the detail.

- **What changed.** The hue-invariant fields (pass 1f / 1c, and the ring's 1r /
  2r) now serve configs with segments. `neon.frag` is linear in both hues, so
  the bake puts the arc hue on red and the segment hue on green and writes
  `Fa` and `Fs` in one draw into an RG16F field (R16F as before without
  segments, `GetFieldFormat`); the composite adds `segColHue * Fs` behind
  `uFieldSegments`. The intensity gain scales `Fa` only.
- **Measured.** `segments` hue frames 2.09x at 0.5 (3.20x at 1.0, 1.58x at
  0.25), still frames 1.5-2.1x; every other scene unchanged (geomean 1.00 hue,
  1.01 still).
- **Image.** Configs without segments byte-identical (all `neon-scale-check`
  images in five modes, the 68 guide figures). Segment configs within 1/255 on
  hue and still frames, within 2 while an intensity falls (I56's bound).
  `check` and `partition` pass.
- **Cost.** Memory on segment configs only: 0.84 -> 1.7 MB for the glow's
  field at 0.5 for a 960 x 540 rect, ~0.27 -> ~0.54 MB for the ring's.
- **Not covered.** A travelling segment still changes the config every frame,
  so neither field holds there (as for arcs); still measured on the M2 only.

## 2026-10-08

Commits `ae59629`, `61c3bda`, `51f8825`, `f4ab7df`, `daf0ff4` on
`improve_neon_perf`, on top of `6042866`. Measured on an AMD Radeon Pro 5300M,
1920 x 1080.

### NeonRenderer structure - no pixel moved

Verified after every step against the build before it: `neon-scale-check check`
(output identical), `partition` (seeds 1 and 7, 0 px overlap, 0 px gap) and the
68 guide figures (byte-identical).

- **One way to build a program.** Every program goes through `ensureProgram`
  (fragment source, optional define, `PROGRAM_*` failure bit, `BLOCK_*` mask of
  the uniform blocks to bind, the log line's consequence); a failed build is
  logged once and never retried. `setupShaders` and `buildNeonProgram` are gone;
  `Initialize` builds only the emission program. The opaque fill is built the
  first time a fill draws through its shader (`ensureFillProgram`), so a host
  with no fill, or one a clear stands in for, never compiles it.
- **One way to allocate a buffer in the best format.** `ResizeInBestFormat`
  replaces three copies of the format walk; `resizeEmissionBuffer` and
  `resizeGatherBuffer` are gone, with the emission walk's dead "resume from the
  buffer's own format" branch. The fallback path was checked by forcing an
  invalid first format in every list: the old and new code log the same
  messages and draw identical frames.
- **Names that say what the code does.** `ensurePathPrograms` ->
  `ensureGlowPrograms`, `renderNeonPass` -> `renderShadePass`, `renderOpaqueFill`
  -> `renderFillPass`, `mBlackRectShader` -> `mFillShader`, `mNeon*Shader` ->
  `mGatherShader` / `mShadeShader` / `mRingShader` / `mFieldBakeShader`,
  `currentEmissionInputs` / `currentGatherInputs` -> `getEmissionInputs` /
  `getGatherInputs`, and eight `.cpp` helpers to the `Get*` rule
  (`docs/records/naming-review.md` S8): `GetCircumscribedBox`, `GetInscribedBox`,
  `GetScaledExtent`, `GetRegionProjection`, `GetRegionUVMap`, `GetAnnulusArea`,
  `GetGlowCoverPieceStart`, `GetGlowCoverPiecesTouching`. Function casing was
  already right everywhere.
- **State grouped by resource.** 58 top-level members down to 41:
  `Mesh` (a vertex array and its count), `NeonDetail::Annulus` /
  `BufferRegion` / `UVMap` (shared with the `.cpp` helpers), `EmissionBake`,
  `GatherCache`, `ShadeLimits`, `LightBlocks`, `EmissionTable`,
  `GlowCoverTable`, `GatherTarget`, `GlowField`, `RingField`, `OffscreenState`
  (`mOffscreen.reusable`, `.viewport`). `mGlowArea` became `GetAnnulusArea`;
  `uploadNeonUniforms` takes a `ShadeLimits`.
- **Ordered by role.** The header groups methods (types, programs, buffers,
  CPU-side inputs, geometry, skip keys, uniform uploads, then the passes in the
  order `Render` runs them) and members (the same roles, then one group per
  offscreen buffer); the `.cpp` defines the methods in the header's order.
- **Doxygen everywhere.** Every type, method, member and `.cpp` helper carries
  a doc comment. Stale comments found on the way were fixed: `ArcBlockData`'s
  `.w` (the `PackArcFlags` bitmask, not `hasStops`), `mOffscreen`'s
  (it is set every frame, and is reused at every scale), the `emitCover`
  comment in `neon.frag` (it feeds the filament only), and a `gl-utils.h`
  comment naming a removed pass.

Two measurements made on the way: **`mOffscreen.reusable` is still needed**
after the gather got its own cache - without it a still frame is 4.2x slower
at 0.5 (3.1-5.5x over the twelve check scenes), 10.3x at 1.0 - and the
**offscreen phase is P0 -> P0b -> P1a -> P1f -> (P1b or P1c) -> P1r**, then
the fill, the blit and (P2c or P2r).

### Docs

- `docs/pages/neon-shader-outputs.html`: the dataflow figure redrawn as one lane in
  frame order, with the two per-frame choices (P1b or P1c, P2c or P2r) side by
  side; the sections reordered to match.
- `docs/pages/neon-renderer-reference.html`: Fig 4 (one frame's draw sequence)
  redrawn as one column of today's schedule - the old chart compared the
  removed 1.0 path with the reduced one and named `NEON_READS_GATHER`.
- Stale "two resolution paths" wording fixed in CLAUDE.md, `implementation.md`
  and the reference page; `implementation.md`'s "where to change what" rows
  pointed the gather loop at `neon-common.glsl` (it is `neon-gather.frag`'s).
- Every rename above followed in CLAUDE.md, `implementation.md`, the onboarding
  guide, the outputs page and the reference page. The history documents (plans,
  reviews, findings) keep the names of their time.

### Performance - frame rate while arcs or segments change length

Reported: the frame rate drops when several arcs or segments change length every
frame. Attributed per pass (scale 0.5, a 960 x 540 rect): a config change
re-runs the coverage bake and re-shades P1b and the ring; the CPU is under
0.25 ms. Two exact changes, both byte-identical (the three gates above, plus 33
animated captures aimed at the changed code):

| change | measured |
| ------ | -------- |
| `filamentLit` (`f4ab7df`): `neon.frag` skips the filament's pointwise inputs - `sPos`, the stop alpha, `emitCover`, `segCoverPt` - wherever the filament is exactly 0 | P1b no longer grows with the light count: 8 arcs 1.90 -> 1.20 ms, frame 3.82 -> 3.07 ms; 8 segments on a rotating hue 2.74 -> 2.44 ms |
| per-type coverage re-bake (`daf0ff4`): `dirtyArcPieces` / `dirtySegmentPieces`; a piece only one light type dirtied integrates that type and writes its channels under `glColorMask` | arcs over still segments: bake 1.35 -> 0.35 ms, frame 3.96 -> 2.79 ms (1.42x) |

`neon-scale-check time` (`still`, `arc-wipe`, `segment-travel`, three
interleaved rounds against the build before): no regression.

The deeper study is `neon-animation-perf-analysis.md`:
cost by frame type (still 0.42 ms, rotating hue 0.9, 8 arcs moving 3.1, 8
segments 5.4), fragments and visible share per pass (no area is wasted - the
blit's 1.64M pixels are 96% visible), where the time goes inside the shading
(the analytic pieces are over half of it), a ranked list of what is left, and
what was ruled out.

### Decided

- **Keep the name `Annulus`** for `NeonDetail::Annulus` (offered `HollowBox`).
- **Approximate options not taken** for light animation, offered with numbers:
  narrower bell support + 8-node bake (8 segments 5.40 -> 3.91 ms, <= 2 levels
  on ~3% of pixels), 8 nodes alone (<= 3 levels on 9.4%), half-rate soft glow,
  cached per-piece re-shade. Kept on record in the analysis document.

### Open

- ~~**A two-channel field for segment configs**~~ - built the same day (I58,
  the entry above).
- **A lower `resolutionScale` for animated content** (no code): 8 arcs moving
  3.07 -> 2.29 ms at 0.25, <= 3 levels.
- **Measure on the target**: which frames production draws, half-float render
  targets, fill rate, the CPU.
- The onboarding guide's direct-path / scaled-path passages still predate I57;
  they need a proper rewrite rather than a wording fix.
