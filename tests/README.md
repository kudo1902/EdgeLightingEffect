# Tests

CPU unit tests for the library, built on GoogleTest (vendored in
`external/googletest`, see `external/googletest/VENDORED.md`).

## Run

```bash
cmake -S . -B build -G Ninja -DEDGE_LIGHTING_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The option is OFF by default and nothing of GoogleTest is configured without it.

**The Python and clang gates are required.** With tests on, a configure that
finds no Python 3 interpreter, or no clang for `config-fields-completeness`,
FAILS with a message naming the gates it would drop. Why: a gate that is not
registered prints nothing, so a box without Python used to report a green ctest
with the symbol-table, header-closure, isolation, shader-rule and doc-link
gates simply absent. For a box that cannot have them, configure with
`-DEDGE_LIGHTING_ALLOW_SKIPPED_GATES=ON` (default OFF): the same condition is
then a `WARNING` naming the dropped gates, and the configure goes on.

## Rule: no GL context

A test never creates a window or a GL context, and never calls a function that
touches GL. The binary links `edge-lighting` and, as any host that includes
GL headers does, this tree's glad; calling any `gl*` function would crash. Test only headers and
units that compute, not draw.

## What is tested

One file per unit, `*-test.cpp`:

- `animation-restore-test.cpp` - `EndAction::RESTORE` (I93): a stopped RESTORE animation writes nothing under an `AnimationManager` (base, host edits and earlier animations show through) and restores once, as an event, when applied standalone; groups, one-shot completion, Play / Reset
- `animation-group-settings-test.cpp` - an `AnimationGroup` refuses its own speed, playback mode, end action and duration (the setters return false and change nothing: they are the children's), a plain animation still accepts them, `CaptureBaseline` reaches every child, and a ONE_SHOT of duration 0 completes on its first `Update` (once) while a LOOP of duration 0 keeps playing (I122)
- `modulator-cycle-test.cpp` - `Sequence::Append` refuses a null stage, a bad duration and any stage that reaches the sequence (self, mutual pair, through a `Multiplier` / `Adder` / `Remap`) and accepts a diamond; it never evaluates a refused sequence, which would not return (I90)
- `effect-reentry-test.cpp` - I120 and I121, with fake renderers whose callbacks call back into the effect and GL entry points stubbed to no-ops (`SetRestoreHostState(false)` so `Render` needs no state queries). The three-argument `Render` and the two-argument one each heal a generation moved by `GLContext::Lost()` exactly once (count of `OnContextLost` / `OnContextRestored`). From inside `Update`, `RenderOffscreen`, `Render` and `OnConfigChanged`, `AddRenderer`, `SetLayerOrder`, `SetRendererOrder`, `SetRestoreHostState`, `SetConfig`, `OnContextLost` are refused: asserted by return value, renderer count, the config and the lost counter, then accepted again once the frame is over. A renderer in one effect is refused by another, free after the first effect is destroyed, and not left owned after a failed `Initialize`. The refusals are asserted rather than exercised: the unfixed `AddRenderer` mid-loop is undefined behaviour, so the fakes add only when the vector has spare capacity (three renderers, capacity 4) and reorder with the current order. Mutations: heal removed from the three-argument `Render` (the two heal tests fail), the dispatch check removed (six fail), the registry check removed (two), the destructor's clearing removed (one), the clear after a failed `Initialize` removed (one)
- `shape-reference-test.cpp` - I123: `SetConfig` repoints each of the five kinds of reference (rect `shapeId`, `droplets.followShape`, `lensFlare.followShape`, `debug.shape`, `spotlight.clipShape`) naming an absent id to 0, leaves 0 and valid ids, keeps the audit's scenario (ref 5, grow by three) on the first shape, and logs once per change, not per `SetConfig` of the same config. Mutation: repoint removed (four fail)
- `format-tier-walk-test.cpp` - I116. The format-tier walk (`WalkFormatTiers`, shared by `SharedBuffer::BeginWrite` and the neon's `ResizeInBestFormat`) with a fake allocate callback per tier: top-tier success stays at tier 0; a lower tier that succeeds is latched and the next walk resumes there; a TOTAL failure leaves tier 0 and the next success lands on tier 0; two tiers kept apart (the coverage table's main and segment buffers) do not affect each other. Mutation: the old latch-on-total-failure (tier = last) fails three. The GL calls around the walk are not reached on the CPU.
- `neon-rect-block-test.cpp` - C1. The neon's per-rect uniform block (`renderer/neon/neon-rect-block.h`): every `NEON_SHADE_UNIFORMS` member moves the packed bytes of `PackNeonRect` except the three pass-level plain uniforms (`uMVP`, `uResolutionScale`, `uBlitOwnsCut`), so an uploaded per-rect value cannot be missing from the block; equal values give equal bytes (the upload skips a repeat); members land at their std140 offsets. The offsets are also `static_assert`s in the header, and `neon-scale-check uniforms` holds them to the driver's. Mutation: `PackNeonRect` not copying a member fails the first test
- `neon-instance-retry-test.cpp` - I117. `ShouldRetryInstances`: the same failed count is not retried, any other is, and a cleared record (context loss) retries. Mutation: always retry fails one. Only the decision is tested; the renderer's use of it (record on failure, clear in `OnContextLost` / `OnContextRestored`) needs GL to reach.
- `debug-hue-phase-test.cpp` - I124. `DebugRenderer::Update` runs without GL while the strip is hidden: rects at 0.1 and 0.4 per second, 100 s, `debug.rect` 0 -> 1 gives rect 1's own phase (`GetStripHuePhase`); a rect that was absent starts fresh when it appears, as a new neon instance does. Mutation: one shared accumulator fails both.
- `pass-key-alloc-test.cpp` - I125, its own executable (it replaces the global `operator new` to count). A retained `PassKey`, cleared and rebuilt to the same length 100 times, allocates 0 times; a fresh one allocates on every build (the control). Mutation: `Clear` releasing its capacity fails the first.
- `neon-registry-claim-test.cpp` - I121 follow-up. A neon the host keeps after its first effect died claims `SharedBufferId::NEON` in the second effect's registry (`ClaimSharedSlot`, the registry step of `Initialize`, called directly because the rest of `Initialize` compiles shaders); claiming twice changes nothing. Mutation: the release of a claim in another registry removed fails the first.
- I130 (small items), each with a test that fails when its fix is removed: `mesh-upload-test.cpp` (the neon mesh skips an upload only for byte-identical vertices into a buffer that still holds data - memcmp, never a hash; a lost context uploads again), `version-stamp-test.cpp` (the shared buffer view's, `Texture2D`'s and `Framebuffer`'s version getters are 64-bit), `log-util-test.cpp` (`FormatString` returns a fixed string where `vsnprintf` returns -1, instead of throwing), `animation-compose-test.cpp` (a sum or product that overflows leaves the channel's value), `color-transition-test.cpp` (`EvaluateRing` of a non-finite time returns the target), `color-transition-effect-test.cpp` (a fade in flight is dropped when the clock is sought back before its start, rather than showing the old colours until the clock comes round), `shape-reference-test.cpp` (a copied shape gets a fresh id, once-logged, the original keeps its followers) and `config-equality-test.cpp` (the equality derivation lists a leaf by its offset in its owner, not its member name: changing every table leaf alone, at two slots of every collection, makes two configs unequal). GL-bound fixes with no CPU test: `Texture2D::SetParams` bumping its stamp, the segment table release on a failed fill program, `OffscreenCapture::End` after a context loss, `TimestampedPath`'s `localtime_r`, the spotlight's dangling-shape latch, and the two shaders (`neon-emission.frag`'s `textureLod`, `lens-flare.frag`'s `atan(0, 0)` guard; the flare digest is identical)
- `gl-free-construction-test.cpp` - nothing built before the host loads glad calls GL (I115). Counting stubs on the glad pointers assert 0 generations and 0 deletions for an unused `VertexArray` / `UniformBuffer` / `Texture2D` (also moved) and for `AddRenderer` of every built-in; a null-pointer test (glad never loaded in this binary, skipped otherwise) requires `Initialize` to return false with an error naming glad and every layer in `GetFailedLayers`. A mutation of the first kind fails by count; one of the null-pointer path would crash, so it is not mutation-tested. Tests that call `Initialize` on fake renderers install stubs for the entry points `Initialize` checks (see `log-util-test.cpp`'s `FakeGladScope`)
- `clock-test.cpp` - `Clock` (a NaN, infinite or negative step advances nothing, I118), `WrapPeriod`, `GetCyclePhase`, `PhaseAccumulator`; and (`ClockPhaseTest`, I128) the CPU half of `neon-scale-check clock`: the hue phase steps by rate/60 every frame ~10 days in, the phases at the 870400 s start equal those from 0, droplet time wraps at `DROPLET_TIME_PERIOD / (DROPLET_TIME_SCALE * speed)` clock seconds at every speed and moves every frame
- `spotlight-strips-test.cpp` - the spotlight's strips (`renderer/spotlight/spotlight-strips.h`) against a copy of `spotlight.frag`'s falloff: no lamp writes more than its share of half an 8-bit step outside its strip, over fourteen lamps, an eight-lamp rig and a KEEP_INSIDE clip at four angles; plus what the clip narrows, lamps that draw nothing and the lamp cap. Each of seven mutations of the solve (3% narrow, no widening, tint ignored, floor not shared, short bloom, short reach, clip feather ignored) fails at least one
- `droplets-band-test.cpp` - the droplets' four strips (`renderer/droplets/droplets-band.h`, lifted out of `droplets-renderer.cpp` unchanged): pairwise disjoint (the pass blends, so a double-covered pixel composites twice), area equal to outer box minus hole, every sampled point of the band covered exactly once and none inside the hole, over four rect sizes x corner radius 0, 24 and huge x the three glow sides x three bands; plus the one-quad degenerate case, position independence (a rect off screen) and the 1 px band floor
- `color-utils-test.cpp` - HSV/HSL conversions, stop blending, sorting, ring sampling
- `geometry-utils-test.cpp` - corner-radius clamp, perimeter positions, app-to-local
- `config-test.cpp` - neon rect accessors, rect cap, `IsAnyNeonEnabled`, `operator==`
- `config-fields-test.cpp` - the `Config` field table: ids / paths / ranges, every field changed through its locator must be seen by `operator==`, defaults in range, out-of-range indices, owners and locators, and a `sizeof` first-line tripwire per struct (macOS arm64 sizes; the real completeness check is the `config-fields-completeness` ctest running `tools/check-config-fields.py`, with `config-field-paths.cpp` printing the table for it)
- `neon-geometry-test.cpp` - the neon's region / window / UV helpers, annulus covers, ring and lit extents, gather scale, clamps, field / unread predicates
- `neon-glow-cover-layout-test.cpp` - glow coverage table width, split, piece spans, and the arc / segment dirty-piece masks
- `neon-geometry-limits-test.cpp` - the region and ring-field math at the field table's maxima and at boxes up to FLT_MAX (every int sane, none INT_MIN / INT_MAX), `ClampToIntRange`, and `GetFilamentExtent` against a double-precision port of the shader's filament sigma and reach (V40; the port is uncapped, so it also holds the exponent cap exact)
- `animation-recipes-test.cpp` also holds (I111) `RecipeDurationTest` (a recipe refuses `SetDuration(0)` and keeps the old value, a hook-free animation accepts it, an OVERRIDE NaN writes nothing), `AlternatingSignTest` (half period 0, t = 1e300, parity against the integer rule) and `AnimationUpdateTest` (a NaN or negative step leaves the elapsed time)
- `config-sanitize-test.cpp` - `SanitizeConfig` / `NeedsSanitizing`: NaN to the default, infinity to the bound, clamping, over every collection, vector components, ints, idempotence and read-only ids; and the effect: `SetConfig(NaN)` stores a finite base, an animated overshoot is clamped in the active config only, a NaN delta leaves the clock finite (I118). Each assertion was shown to fail by a deliberate breakage of the code it guards
- `input-limits-test.cpp` - the finite maxima of the field table (every px length 65536, every multiplier 1000, ring 2048, lanes 64, falloff 32; positions and rates still unbounded), `BakeRing`'s clamp, and a fade across two widths past the cap (I112, I119)
- `neon-ring-field-layout-test.cpp` - the edge ring field's four-strip packing: one hand-computed layout, and invariants over a sweep (box, hole, strip texel count, atlas, the conservative-hole contract)
- `field-panel-test.cpp` - the demos' table-driven panel run headless (its own `field-panel-test` binary: ImGui's core sources, no GL; ImGui context with a font atlas, no window): every collection populated, every node forced open, every enable on, and every field id of the table must have been drawn (`FieldPanel::GetDrawnFieldIds`); plus `MergeEdit` and the label helpers
(`neon-scale-check animation-target` is CPU only and registered with ctest by `tools/neon-scale-check/CMakeLists.txt` when the tools are built; it is not part of this binary.)
(`neon-test-helpers.h` holds the config builders both neon files share.)

The two neon files test `renderer/neon/neon-geometry.h`, `neon-geometry-glow.h`,
`neon-geometry-regions.h` and `neon-glow-cover-layout.h`. A test's expected value comes from the
function's own comment, `CLAUDE.md` or a hand computation written beside it -
never from the formula re-implemented - and the dirty-piece masks are tested
exactly on hand-derived cases, not only as a subset of the supports, since a
mask that drops a piece passes every subset check.

## Source-rule gates (Python, no GL)

Registered in `tests/CMakeLists.txt` (Python 3 is required, see above), each with a
`-self-test` twin that runs the checker on crafted snippets (every rule failing,
every rule passing) so a checker that stopped checking fails too:

- `shader-rules` / `shader-rules-self-test` - `tools/check-shader-rules.py` over
  `lib/shaders/*.{vert,frag,glsl}` and the four `*-tuning.h`: no bare uniform
  array (desktop GL accepts one, the restricted targets do not; block members are
  fine), ASCII only, `invariant gl_Position` in `neon.vert` (the blit and the edge
  ring tile the frame only if their positions agree), no derivative inside the
  flare's `circle()` (its gates make the control flow non-uniform), and no
  absolute-time uniform (`uTime`, or any `...Time` name outside the allow-list in
  the script, each entry with its reason). Comments are stripped first. It fails
  if it finds fewer than 30 files. `neon-scale-check uniforms` is the runtime
  twin for the array rule (it fails on an active uniform of size above 1).
- `no-emdash` / `no-emdash-self-test` - `tools/check-no-emdash.py`: no U+2014 in
  any text file `git ls-files` lists (`external/`, `.codegraph/` and binaries
  skipped; its `ALLOWED` map is empty today). It fails, rather than passing,
  when git cannot list the files, and when fewer than 200 text files are checked.
- `core-renderer-free` / `core-renderer-free-self-test` - core (`core/`, `config/` and
  `buffer/` under `lib/src` and `lib/include`) names no concrete renderer
  and includes only the renderer interface headers. Its comment stripper is
  string-aware (a `//` or `/*` inside a string literal is not a comment, as in
  `check-neon-isolation.py`); the self-test holds that, plus the include and
  name rules.
- `neon-isolation` scans `lib/src` and `lib/include`, and catches `::neon` member-pointer forms such as `&Config::neon`.
  The one allow-list entry added is `lib/include/config/config.h`, which defines
  the neon types; every other mention in those roots (`config-fields.h`, the
  animation headers) is a comment, which the check ignores, so no
  further file needed an entry. The self-test covers the member pointer and the
  allow-list.
- `public-headers-closure` takes the full dependency list (`-M`) as well as
  `-MM`: a public header reaching a native GL header (`OpenGL.framework`,
  `OpenGLES.framework`, or a `GL/`, `GLES*/`, `EGL/`, `KHR/` directory) fails,
  where `-MM` left system headers out and the two host builds cannot see it
  (include guards make it harmless there; a glad host then dies with "gl.h
  included before glad").
- `exports-static` - `tools/check-exports.py --static`: the static library defines no
  glad symbol and holds no glad archive member (undefined `glad_gl*` references are
  expected: the host supplies glad).
- `doc-links` - `tools/check-doc-links.py`: every relative link, anchor and
  `docs/` path. `KNOWN_BROKEN` in the script holds the one pair forgiven
  (`docs/records/progress-log.md` -> `../design/spotlight-art-plan.md`, with its
  reason); any other broken link fails, and the script notes an entry that is no
  longer broken so it gets removed.

## Test-quality notes

- `color-transition-test.cpp` checks the fade against hand-computed values
  (smoothstep 0.15625 / 0.84375 at a quarter / three quarters; the chase's
  `1 - e^-1`, `1 - e^-1.5`, `1 - e^-3`) and properties (starts exactly at the
  from ring, monotone, bounded, lands exactly, a chase resumed from its own
  mid-value lands where an uninterrupted one does), never the formula
  re-implemented.
- A check that is followed by a call through the same pointer is an `ASSERT_*`
  (`config-fields-test.cpp`, `findById`), so a null fails the test instead of
  crashing the binary.
