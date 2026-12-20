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

## Rule: no GL context

A test never creates a window or a GL context, and never calls a function that
touches GL. The binary links `edge-lighting-internal` (the library, its
internal headers and, as the host, this tree's glad) only for the pure CPU code; calling any `gl*` function would crash. Test only headers and
units that compute, not draw.

## What is tested

One file per unit, `*-test.cpp`:

- `animation-restore-test.cpp` - `EndAction::RESTORE` (I93): a stopped RESTORE animation writes nothing under an `AnimationManager` (base, host edits and earlier animations show through) and restores once, as an event, when applied standalone; groups, one-shot completion, Play / Reset
- `clock-test.cpp` - `Clock`, `WrapPeriod`, `GetCyclePhase`, `PhaseAccumulator`
- `color-utils-test.cpp` - HSV/HSL conversions, stop blending, sorting, ring sampling
- `geometry-utils-test.cpp` - corner-radius clamp, perimeter positions, app-to-local
- `config-test.cpp` - neon rect accessors, rect cap, `IsAnyNeonEnabled`, `operator==`
- `config-fields-test.cpp` - the `Config` field table: ids / paths / ranges, every field changed through its locator must be seen by `operator==`, defaults in range, out-of-range indices, owners and locators, and a `sizeof` first-line tripwire per struct (macOS arm64 sizes; the real completeness check is the `config-fields-completeness` ctest running `tools/check-config-fields.py`, with `config-field-paths.cpp` printing the table for it)
- `capi-field-parity-test.cpp` - the C ABI's field enumeration, `el_field_info` and `el_collection_info` against the C++ table (links `edge-lighting-c`; calls only the introspection exports)
- `neon-geometry-test.cpp` - the neon's region / window / UV helpers, annulus covers, ring and lit extents, gather scale, clamps, field / unread predicates
- `neon-glow-cover-layout-test.cpp` - glow coverage table width, split, piece spans, and the arc / segment dirty-piece masks
- `neon-ring-field-layout-test.cpp` - the edge ring field's four-strip packing: one hand-computed layout, and invariants over a sweep (box, hole, strip texel count, atlas, the conservative-hole contract)
- `field-panel-test.cpp` - the demos' table-driven panel run headless (its own `field-panel-test` binary: ImGui's core sources, no GL; ImGui context with a font atlas, no window): every collection populated, every node forced open, every enable on, and every field id of the table must have been drawn (`FieldPanel::GetDrawnFieldIds`); plus `MergeEdit` and the label helpers
(`neon-test-helpers.h` holds the config builders both neon files share.)

`lib/src` is on the test target's private include path, which is how the two
neon files reach the internal headers `renderer/neon/neon-geometry.h` and
`renderer/neon/neon-glow-cover-layout.h`. A test's expected value comes from the
function's own comment, `CLAUDE.md` or a hand computation written beside it -
never from the formula re-implemented - and the dirty-piece masks are tested
exactly on hand-derived cases, not only as a subset of the supports, since a
mask that drops a piece passes every subset check.

## Source-rule gates (Python, no GL)

Registered in `tests/CMakeLists.txt` when Python 3 is found, each with a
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
