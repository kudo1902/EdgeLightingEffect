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

One file per unit, `*-test.cpp`. The comment at the top of each says what it holds
and why; `I<n>` and `V<n>` are items of `docs/records/review-findings.md`. "Mutation"
means the test was seen to fail with that piece of the fix taken out.

### Config

- `config-test` - neon rect accessors, the rect cap, `IsAnyNeonEnabled`, `operator==`
- `config-fields-test` - the field table: ids, paths, ranges, defaults, locators, and
  every field changed through its locator seen by `operator==`. Its `sizeof` checks are
  a first line only; `config-fields-completeness` (`tools/check-config-fields.py`, fed
  by `config-field-paths.cpp`) is the real completeness check
- `config-equality-test` - the derived equality: every leaf changed alone, at two slots
  of every collection, makes two configs unequal. Leaves are told apart by offset, not
  by name (I130)
- `config-sanitize-test` - NaN to the default, infinity and out-of-range to the bound,
  over every collection and type; `SetConfig` stores a finite base and an animated
  overshoot is clamped in the active config only (I118)
- `input-limits-test` - the finite maxima of the field table, `BakeRing`'s clamp, a fade
  across two widths past the cap (I112, I119)
- `shapes-test` - resolving a shape id (0, dangling, empty list), shared and disabled
  shapes, and an erase or a shrink repointing references to the first shape
- `shape-reference-test` - `SetConfig` repoints each of the five kinds of dangling
  reference to 0 and logs once per change (I123); a copied shape gets a fresh id (I130).
  Mutation: no repoint
- `light-ids-test` - stable light ids: a new id is one past the highest, never above
  `INT32_MAX`, an erased top id is reused, duplicates are seen
- `lens-flare-key-test` - every leaf of `LensFlareConfig` moves the flare's reuse key

### The effect and its renderers

- `effect-reentry-test` - with fake renderers that call back into the effect: a stale
  context heals exactly once from either `Render`; structural calls from inside a
  callback are refused and work again after the frame; a renderer belongs to one effect
  (I120, I121). It asserts the refusals only, since what the unfixed code did was
  undefined. Mutations: five
- `pending-config-test` - what a `PendingConfig` hands over: each config once, the
  newest only, moved and never copied, and into an effect
- `pending-config-tsan` / `pending-config-tsan-self-test` - the hand-off between
  threads, one writer and four, in an executable built with `-fsanitize=thread`
  (`pending-config-thread-test.cpp`, no GoogleTest). The self-test passes only when the
  sanitizer reports a race made on purpose. A compiler without the sanitizer, or a
  build already under another one, counts as a skipped gate. Mutations: the lock
  dropped from `Post`, then from `Take`
- `renderer-registry-test` - custom ids, refused registrations, the built-ins and their
  default order, adding and permuting layers by id
- `neon-registry-claim-test` - a neon kept after its first effect died claims the shared
  buffer slot of the second (I121). Mutation: the old claim not released
- `neon-instance-retry-test` - a rect count that failed to build is not retried until it
  changes or the context is lost (I117). The decision only; its use needs GL
- `gl-free-construction-test` - nothing built before the host loads glad calls GL, and
  `Initialize` without glad is refused, naming glad and every layer (I115)
- `color-transition-effect-test` - the effect stamps and clears colour fades; a seek back
  before a fade's start drops it (I130)
- `debug-hue-phase-test` - the debug strip keeps one hue phase per rect (I124). Mutation:
  one shared accumulator
- `field-panel-test` - the demo's panel run headless, in a binary of its own: with
  everything populated and open, every field id of the table is drawn. Plus `MergeEdit`,
  the label helpers, and the shapes and rects: how they are named, who follows a shape,
  the jump to one, and that every field naming a shape is in `GetShapeReferences`

### Time and animation

- `clock-test` - `Clock` (a bad step advances nothing, I118), `WrapPeriod`,
  `GetCyclePhase`, `PhaseAccumulator`, and the phases ~10 days in against a start at 0
- `color-transition-test` - the fade itself, against values worked out by hand
- `modulator-cycle-test` - `Sequence::Append` refuses any stage that reaches the sequence
  and accepts a diamond (I90). A refused sequence is never evaluated: it would not return
- `animation-compose-test` - OVERRIDE, ADD and MULTIPLY per channel, whatever the attach
  order; an overflowing term leaves the channel's value (I130)
- `animation-recipes-test` - the recipes, `SetDuration` refusals, `AlternatingSign`'s
  parity, a NaN or negative step (I111)
- `animation-restore-test` - a stopped `RESTORE` animation writes nothing under a manager
  and restores once when applied standalone (I93)
- `animation-group-settings-test` - a group refuses its own speed, mode, end action and
  duration; a ONE_SHOT of duration 0 completes on its first `Update` (I122)
- `animation-owner-test` - an animation is attached to one manager at a time, and a copy
  of it to none (I92)
- `animation-light-ids-test` - animations follow a light by its id across a reorder, an
  erase and a re-append

### The neon's CPU side

- `neon-geometry-test` - regions, windows, UV maps, annulus covers, ring and lit extents,
  gather scale, and the predicates that skip a pass
- `neon-geometry-limits-test` - the same math at the field table's maxima (every int
  sane), and `GetFilamentExtent` against a double-precision port of the shader (V40)
- `neon-glow-cover-layout-test` - the coverage table's width, split and piece spans, and
  the masks of pieces a moved light dirties
- `neon-ring-field-layout-test` - the ring field's four-strip packing: one layout by hand,
  then invariants over a sweep
- `neon-shade-uniforms-test` - every shading uniform reaches the pass key
- `neon-rect-block-test` - every per-rect value reaches the uniform block, at its std140
  offset (`neon-scale-check uniforms` holds the offsets to the driver). Mutation: a member
  not copied
- `neon-batch-cells-test` - the summed blit draws every lit pixel outside the rings once
- `neon-batch-tiles-test` - crossing tiles cover each crossing pixel once and pack into
  the atlas without overlapping

### The other layers and the GL kit

- `spotlight-strips-test` - no lamp writes more than its share of half an 8-bit step
  outside its strip, against a copy of `spotlight.frag`'s falloff; what a clip narrows,
  and the lamp cap. Mutations: seven
- `droplets-band-test` - the four strips tile the band exactly once (the pass blends, so a
  pixel covered twice composites twice) over rect sizes, radii, sides and bands
- `scaled-target-test` - `ScaledTarget`'s sizes, format list and reuse gate
- `format-tier-walk-test` - a format tier is kept only when it allocates, and a total
  failure goes back to the best one (I116). Mutation: the old latch on failure
- `gl-state-test` - which calls the state cache issues, against a fake driver table
- `pipeline-state-test` - the state presets, modifiers and byte equality
- `gl-context-test` - names and stamps from before a context loss are forgotten, once
- `uniform-test` - a handle's value cache, the null handle
- `version-stamp-test` - stamps, versions and `PassKey` / `PassCache`; versions are 64-bit
  (I130)
- `pass-key-alloc-test` - a reused key allocates nothing (I125). An executable of its own,
  since it replaces the global `operator new`. Mutation: `Clear` freeing its memory
- `mesh-upload-test` - a mesh skips an upload only for byte-identical vertices into a
  buffer that still holds data (I130)

### Helpers and logging

- `color-utils-test` - HSV / HSL, stop blending and sorting, ring sampling
- `geometry-utils-test` - corner-radius clamp, perimeter positions, app to local
- `log-util-test` - levels, sink, last error, failed layers; `FormatString` where
  `vsnprintf` fails (I130)
- `log-util-compiled-out-test` - a line below the compile-time level evaluates nothing (a
  file of its own because that level is set per source file)

Shared by several files: `test-helpers.h` (GL entry points that do nothing, a capture
of the log) and `neon-test-helpers.h` (config builders). `animation-target`, which ctest
also runs, is a mode of `neon-scale-check` and exists only when the tools are built.

Five fixes of I130 have no CPU test because they need GL: `Texture2D::SetParams`
bumping its stamp, the segment table's release after a failed fill program,
`OffscreenCapture::End` after a context loss, the spotlight's dangling-shape latch, and
two shader guards. `TimestampedPath`'s `localtime_r` has none either.

In the neon files a test's expected value comes from the function's own comment,
`docs/guides/internals.md` or a hand computation written beside it - never from the formula
re-implemented. The dirty-piece masks are tested exactly on hand-derived cases, not only
as a subset of the supports: a mask that drops a piece passes every subset check.

## The library inside another project

`host-project-lib`, `host-project-root` and `host-project-standalone`
(`host-project-test.cmake`, plain CMake) configure a small host that sets no C++
standard, build type or log level (`host-project/`): it adds `lib/`, builds and runs;
it adds the root, and must get no demo and no clash with its own `glad`; and `lib/`
alone must default to Release. The first run of `host-project-lib` compiles the library
in a build directory of its own, about 10 s; later runs reuse it.

## Source-rule gates (Python, no GL)

Registered in `tests/CMakeLists.txt` (Python 3 is required, see above), each with a
`-self-test` twin that runs the checker on crafted snippets (every rule failing,
every rule passing) so a checker that stopped checking fails too:

- `shader-rules` / `shader-rules-self-test` - `tools/check-shader-rules.py` over
  `lib/shaders/**/*.{vert,frag,glsl}` and the four `*-tuning.h`: no bare uniform
  array (desktop GL accepts one, the restricted targets do not; block members are
  fine), ASCII only, `invariant gl_Position` in `quad.vert` (the blit and the edge
  ring tile the frame only if their positions agree), no derivative inside the
  flare's `circle()` (its gates make the control flow non-uniform), no sampler type but
  `sampler2D` (the only one the ES prologue gives a precision), and no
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
