# Architecture redesign: plan

Status: **phases A to F built, 2026-12-06 to 2026-12-23**; each step carries a
"Built" note, and phase F has a plan of its own, [`neon-batch-plan.md`](neon-batch-plan.md),
where only C7, the measurements on other GPUs, is left. Proposed 2026-12-05, written on top of `132af58`
(`feature/neon-multi-rect`, multi-rect steps 0-5 built, the step 5 C ABI taken
out again). It comes from a read-only audit of the whole library; no figure in
it was measured for this plan - line counts are `wc -l` on that commit, and
every other number is quoted from the document or header it names. Each step
in section 5 says what it has to show before it counts as done.

The owner's brief for this plan: **backward compatibility is not a
constraint.** The C++ API, the C ABI, `Config`'s shape and the demos may all
change. What may NOT change without a decision is what the neon looks like:
every step is a refactor gated byte for byte unless it says otherwise, and
the few that move pixels say which and why.

## 1. Why

Nothing in the library is broken. What has run out is room: each new field
or optimisation now costs edits in four to six places and a GPU harness run
to prove nothing moved. Three shapes cause most of that:

- **One struct, mirrored by hand.** `Config` is restated field by field in
  its `operator==` chains, 185 C entry points, five animatable-field enums
  and two demo UIs that are forks of each other.
- **One renderer carrying its own build system.** The neon decides what to
  redraw through seven hand-keyed skip mechanisms, and bounds its geometry
  with CPU copies of shader maths that no test ties to the shader.
- **Several things solved more than once.** The reduced-resolution target
  three times, time twice (the clock and the renderers' own `deltaTime`
  cross-fades), segments twice (two pools), the frame's inputs twice
  (`OnConfigChanged` and every frame call).

The plan removes those shapes in an order where each step is small, gated,
and leaves the tree shippable.

## 2. What stays

These are sound and the plan builds on them rather than replacing them:

| piece | why it stays |
| ----- | ------------ |
| two-phase frame (`RenderOffscreen` for every layer, then `Render`) | keeps a tiler's run on the caller's target unbroken |
| `PhaseAccumulator`, `double` clock time | a phase that never loses precision and never races a moving rate |
| `SharedBuffer` / `SharedBufferRegistry` | read-only to readers, safe past its producer, a process-unique id since `fd4f7d1` |
| the C ABI's staging config | a setter can never change a frame mid-render |
| tuning headers shared by C++ and GLSL | one source for every constant both sides read |
| the emission pre-pass keyed on what it BINDS (`getEmissionInputs`) | already the model section 5, phase D generalises |
| `neon-scale-check` and its gates | the reason a redesign of this size is safe at all |

## 3. Findings

Ranked by what they cost per change. "Evidence" is where to look; "cost" is
what a contributor pays today.

| # | finding | evidence | cost today |
| - | ------- | -------- | ---------- |
| F1 | `Config` is mirrored by hand | `config.h` 1384 lines, 15 `operator==`; `el-effect.cpp` 2921 lines, 185 `el_effect_*`; `AnimatableField`, `SegmentField`, `ArcField`, `SpotlightField`, `ColorStopField` in `field-bound-animation.h`; `demo/src/debug-ui.cpp` 1876 and `demo-capi/src/debug-ui.cpp` 1835 lines | a field is 5-7 edits; a field missed in `operator==` silently stops rebuilds (CLAUDE.md, Conventions) |
| F2 | the neon's skip logic is hand-keyed | `NeonInstance::RenderOffscreen` (`neon-instance.cpp:2317`, ~400 lines) combines `isEmissionTableStale`, the coverage dirty masks, `mOffscreen.reusable`, `GatherInputs` + `AnnulusCovers`, two `LazyBake`s, `CombineKey`, `NeonBypass`; `applyConfig` (~390 lines) derives dirtiness from field lists | "add an input and it belongs in `getGatherInputs`" is a rule only `sequence` enforces |
| F3 | CPU mirrors of shader maths with no test | ~2100 lines in an anonymous namespace (`neon-instance.cpp:19-2148`): `GetGlowInnerReach`, `GetCornerArcBound`, `GetGlowBoundTerms`, `GetGlowCoverPieceSpans`, `IsPerimeterUnread`, ... | a drifted mirror clips a faint tail silently; nothing CPU-side is unit-testable; there is no test target |
| F4 | the reduced-resolution target exists three times | `SCALED_FORMATS` + walk in `lens-flare-renderer.cpp:69/548`, `spotlight-renderer.cpp`, the neon via `SharedBuffer`; `FrameState` in all three | a fix to one (V27's dither) is made three times or not at all |
| F5 | renderers keep time of their own | `mGradientLUT.Tick(deltaTime)` (`neon-instance.cpp:2284`), `DebugRenderer`'s own ring; `mGlowCover.unreadSeconds += deltaTime` | the cross-fade runs while the clock is paused; a frame is not a function of (config, clock time), so a seek or a capture differs |
| F6 | animations are bespoke and overwrite | 17 subclasses in `neon-animations.h` (950 lines) each hard-code a field; `FieldBoundAnimation` already does it generically; `Apply` writes into the config, last writer wins by attach order | `segmentBoosts` + `preservedSegmentBoosts`: a second pool exists only because index-addressed writers clobbered each other |
| F7 | the renderer contract delivers config twice and the target never | `base-renderer.h`: `Update`, `RenderOffscreen`, `Render` each take `const Config &`, and `OnConfigChanged` does too; the neon ignores the frame copy; target FBO implicit; sub-viewport unsupported (documented there); `edge-lighting.cpp` includes every concrete renderer for `CreateRenderer` | a new layer edits the core; a host cannot draw into a sub-viewport |
| F8 | geometry belongs to the neon | since step 2b `RectGeometry` lives in `NeonRectConfig`; droplets, flare, debug and spotlight follow `GetPrimaryRect()`; droplets read the neon's `glowSide` (`droplets-renderer.cpp:57`) | with several rects, "the rect" is an arbitrary choice of rect 0 |
| F9 | multi-rect is N copies of a single-rect pipeline | one `NeonInstance` per rect, each with its own tables, gather, field buffers, blit and ring, plus `neon-combine.frag` | memory and draws scale with N; step 6 (D1, screen between rects) needs yet another intermediate |
| F10 | GL state is managed ad hoc | passes call `glDisable(GL_BLEND)` / `glBlendFunc` themselves, phases force blend on at the end; host must supply cull, depth, mask, equation; no context-loss path anywhere in `lib/`; uniforms set by string name | a host's state leaks in (measured: alpha write mask zeroes the emission pass); a lost context on Tizen is unrecoverable |
| F11 | the public include tree is the whole library | `target_include_directories(edge-lighting PUBLIC include)` and `target_link_libraries(... PUBLIC glad)`; `neon-instance.h` is 1989 lines of public header | GL header collisions (the workaround comment in `shared-buffer-registry.h`); every internal change is an API change |
| F12 | logging cannot be filtered or routed | `log-util.h`: every call formats into a `std::string` and writes `std::cout`, no level threshold, no host sink; 76 `LOG_D` in `el-effect.cpp`; errors are a `bool` plus a log line; `Initialize` silently drops a failed renderer the host still holds | a UI polling getters floods stdout and allocates per frame |
| F13 | shader assembly is configure-time substitution | `@NAME@` chunks via `configure_file`, 3 edits per new shader, any shader edit re-configures, a placeholder in a `shaders.h.in` comment breaks the build | friction on every shader change |

## 4. The target

Layers, lowest first. An arrow means "may include"; nothing points up.

```
  host  ->  public API: edge-lighting.h, scene.h (was config.h), animation.h, el-*.h
               |
            core: Effect, Clock, AnimationManager, SharedBufferRegistry,
                  RendererRegistry, FrameContext, field table (scene-fields.h)
               |
            renderers: neon/, droplets/, flare/, spotlight/, debug/
               |            each a self-registering BaseRenderer
            render kit (private): ScaledTarget, versioned Resource, PassKey,
                  PipelineState, ShaderProgram (pre-resolved uniforms), Mesh
               |
            gl (private): RAII wrappers, glad
```

Five ideas carry it:

1. **One field table.** Every leaf field of the scene has a descriptor: id,
   path, type, range, default, and the dirty domain it belongs to. Equality,
   validation, the C get / set, animation bindings, the demo UI and the
   config reference's table are generated from or driven by it.
2. **Versioned resources, keyed passes.** Every GPU-side input (uniform block,
   texture, mesh, uniform set) carries a version that moves only when its
   bytes change. A pass declares what it reads; its skip key is the tuple of
   those versions. `applyConfig` stops deciding what is dirty; the uploads do.
3. **Time has one owner.** Renderers draw from (scene, clock time) only. The
   colour cross-fade becomes an animation overlay; idle-release timers read
   clock or wall time explicitly through `FrameContext`.
4. **The frame is a value.** `OnConfigChanged(scene)` is the only way
   settings arrive; `Update(const FrameContext &)`, `RenderOffscreen` and
   `Render` take `FrameContext { targetFbo, viewportOrigin, viewportSize,
   deltaTime, clockTime }`.
5. **Shapes own geometry.** The scene is a list of shapes; the neon, the
   droplets and the fill are decorations of a shape; the flare and the
   spotlight name the shape they follow.

## 5. Steps

Six phases. Inside a phase the steps are ordered; phases B and C can run in
parallel once A is in. Every step ends with the gates of section 6 and its
own "done when".

### Phase A - a test foundation (F3)

**A1. A CPU test target.** Add GoogleTest, vendored at `external/googletest/` (see its
`VENDORED.md`; the owner's choice), behind `EDGE_LIGHTING_BUILD_TESTS`, a `tests/` tree and `ctest`.
First tests: `Clock`, `PhaseAccumulator`, `SegmentUtils`, `ColorUtils`,
`GeometryUtils`, `Config::GetNeonRect`. Done when `ctest` runs headless on
macOS with no GL context.

**A2. Lift the neon's pure helpers out of `neon-instance.cpp`.** The pure
part of the anonymous namespace (lines 19-2148) becomes
`lib/src/renderer/neon/neon-geometry.h` (bounds, extents, layouts, regions,
eligibility) and `neon-glow-cover-layout.h` (the coverage table's layout,
spans and dirty pieces), as `inline` functions in `NeonGeometry` - header-only,
so every call site can still inline them and the move cannot change codegen.
What touches GL (format tables, `ResizeInBestFormat`, `UploadEdgeMaskUniforms`,
...) stays in the .cpp. No logic changes; functions keep their names. Done
when the tree is byte-identical on `cover` and `check`. (Built: 4976 -> 3157
lines; the ~1100 left beyond the plan's first estimate of ~2900 are the GL
formats and the bake code.)

**A3. Test the mirrors against the shader.** (Built; each shortcut also records
whether it ENGAGES per case, from the same `NeonGeometry` predicates the renderer
calls, and fails under a quarter engaged or, for the hole and the corner skip,
with no engaged case moving a pixel - a predicate broken to always-false or a
renderer that stopped taking the shortcut both fail.) Each shortcut a CPU
mirror lets the renderer take - `GetGlowInnerReach`'s hole, `GetCornerSkip`,
`IsPerimeterUnread`, `IsGlowCoverUnread` - has a `NeonBypass::SHORTCUTS` bit
that turns it off (in none of `EXACT`, `APPROXIMATE`, `ALL`). `neon-scale-check
mirrors` renders a grid of configs at scales 1.0, 0.5 and 0.35 with and
without each bit and compares frame and shared buffer frame against frame
(1 level for the hole and corner skip, 1 level and a pixel cap for the
perimeter, 1 for the cover), and holds the dirty-piece masks
(`GetGlowCoverPieceSpans`) to `NeonBypass::GLOW_COVER` byte for byte over swept
arcs and segments. This replaced the first idea, the shader term read back from
a one-pass render: comparing two whole frames tests the thing that matters (did
the shortcut move a pixel) without a second implementation of the shader term.
Honest sensitivity: it fails when a mirror's distance is ~10% short for the hole (0.9: 3 levels)
and ~25% for the corner skip (0.75: 4), and a predicate whose threshold moves
to 0.99; it does NOT fail on a 1% drift, which the bounds' own rounding
allows (the documented margin is half a level) - the target "fails with a
planted 1% drift" was unrealistic. It also found that `IsPerimeterUnread` is
not strictly byte-identical (up to 11 pixels of one level in a frame on an M2 Pro, one
half-float ulp in the buffer) and that a coverage table kept across configs
differs from a fresh one by 3 levels (width hysteresis).

**A4. Unit-test the layouts.** `GetRegionLayout`, `GetSubWindow`,
`GetBufferRegion`, `ComputeRingFieldLayout`, `GetGlowCoverSplit` and the
dirty-piece masks get CPU tests of their invariants (windows inside the grid,
snaps on `REGION_ORIGIN_SNAP`, strips tiling the ring, a moved arc dirtying a
subset of the full mask). Done when each has a test that fails on a planted
off-by-one. (Built.) 140 tests in `tests/neon-geometry-test.cpp` and
`tests/neon-glow-cover-layout-test.cpp` caught 14 of 15 planted bugs; the 15th
(`hi - lo >= 1` for `>`) is equivalent. The last piece lifted
`ComputeRingFieldLayout` into `neon/neon-geometry.h` (`RingFieldLayout` moved to
`NeonDetail`) and tests it in `tests/neon-ring-field-layout-test.cpp`: one
hand-computed 1080p ring plus box / hole / strip-count / atlas /
conservative-hole invariants over a sweep with half-integer centres, pixel-centre
hole edges and clipped rings. 10 planted bugs (hole bound off by one on either
side, `rows` swapped, the box slack dropped on either side, `>1` loosened, atlas
width without the hole's height, wrong side strip, origin sign) are all caught;
two survived the first sweep and got their own tests.

### Phase B - one field table (F1, F6)

**B1. The descriptor table (Built.)** `config-fields.h` (`lib/include/core/`, with the table in `lib/src/config/config-fields.cpp`; named for `Config`, which is not renamed to `Scene` until a later phase) declares one descriptor per
leaf field (id, dotted path such as `neon.rects[].glowRadius`, type, min,
max, default, dirty domain) and an accessor pair. Hand-written first. C++17
cannot enumerate a struct's members, so no `static_assert` can prove the
table covers them; coverage is a test instead: one that sets every field
through the table and checks `operator==` sees the change, and one that
round-trips every field through the C ABI (B3). A member with no descriptor
is still caught by review only - the cost R2 accepts. Done when every field of
`Config` has a descriptor and both tests pass.

Built: 108 descriptors over every leaf of `Config` (the 14 structs below it,
from `NeonConfig` to `ClipArea`; a `Cutoff` or `ColorStop` is described once
per place it sits), each with a `FieldId` (explicit numbers, a block per
layer), dotted path, type (derived from the member's declared type by the row
macro, never written), collection (which vector it sits under, so a path up to
three deep is addressed by `FieldIndex{rect, item, stop}`), owner (the struct
that directly holds the leaf, `FieldOwner`; there is no advisory "dirty
domain" - D2 defines who reads what), valid range (`min` / `max`, doubles so
an int and the uint32 id are exact), useful range (`softMin` / `softMax`) and
three locators generated from the same row: `locate` / `locateConst` (the leaf
inside a `Config`, `nullptr` for an index out of range) and `locateIn` (the
leaf inside its owner object, what B2's per-struct `operator==` is written
over). No default column: the default is what `locate` reads from a
default-constructed `Config`. The preserved segments' colour stops needed a
collection of their own (`PRESERVED_STOPS`; gone since B6) beyond the seven named above, and
`enumCount` is written by hand beside a `static_assert` on each enum's last
enumerator. `tests/config-fields-test.cpp` holds the table hygiene checks, the
field-coverage test (every descriptor, first and second element of each
collection, changed through `locate`, must make the `Config` and the struct
that holds it compare unequal - it found no `operator==` gap), the
default-in-range check, and the locator checks: distinct addresses, an address
that depends on exactly the indices the collection uses, no cross-talk between
fields, collection and owner agreeing with the path, `locateIn` agreeing with
the whole-`Config` locators. Completeness (R2's accepted gap) has two layers:
a `static_assert(sizeof(...))` per struct, which catches most additions but not
one that fits in padding, and the `config-fields-completeness` ctest
(`tools/check-config-fields.py`), which dumps `config.h`'s record layouts with
clang, expands them to leaf paths and types and fails on any the table lacks
or has extra - that one is the real check. The C ABI round-trip half of the
coverage moves to B3: the C ABI's generic surface it would exercise does not
exist yet.

**B2. Generate equality.** `operator==` for each sub-struct is written over
the table (a fold over its descriptors), so a field with a descriptor cannot
be missing from equality. Done when the field-coverage test passes and
`sequence` is byte-identical.

(Built.) `operator==` of each of the 15 structs is declared in `config.h` and
defined once in `lib/src/config/config-equality.cpp` as `FieldsEqual(owner, a, b)`:
the leaf descriptors owned by the struct (a member named by several rows, as a
`Cutoff`'s or a `ColorStop`'s, once), then its `FieldChild` rows. The table
gained those rows (`GetFieldChildren`; 20 of them: Config's five layers,
`rects`, a rect's geometry / four cutoffs / four vectors, the arc, segment and
(until B6) preserved segment's stops and segment, the spotlight's lamps and clip area) and
`FieldOwner::CONFIG`. Leaves are compared by their C++ type's own `==` (a float
or glm vector as floats, so NaN != NaN and -0 == +0; bool, int, uint and enum
as bytes) over runs of adjacent leaves found once per owner (offsets read from
a probe `Config` through `locateIn`). Completeness now also fails on any
direct member of any struct in `config.h` that is neither a leaf descriptor of
that struct nor a `FieldChild` (checked with a planted leaf, struct member,
vector member and a dropped child row). `tests/config-equality-test.cpp` holds
it to the hand-written operators frozen at 5166b2c: 24 seeds x 2000 random
config pairs (1.68M struct pairs, every struct type, NaN / -0 / reassigned
values, vector resizes, drops, swaps and reversals), no difference, plus the
explicit cases. Cost, Release, one comparison: a default `Config` 34 -> ~170 ns,
a populated one (4 rects, 8 arcs, 8 segments, stops, 8 lamps) equal 289 ns ->
~1.5 us (5x; a first version calling `locateIn` per leaf was 3.9 us). Per
frame that is 0.01% of a 60 fps budget; the cost is in per-run dispatch, not
the compare.

**B3. A generic C ABI.** Replace the per-field functions with
`el_effect_set_f32 / get_f32`, `_i32`, `_bool`, `_vec4` taking an
`el_field_e` and, for indexed paths, the indices (`rect`, `arc`, `segment`,
`stop`). Collections get `el_effect_resize(effect, EL_COLLECTION_ARCS, rect,
n)`. Validation (range, finiteness, enum range) comes from the descriptor,
in one place. The rect target the step 5 build put on the handle becomes the
`rect` index argument here - the parameterised form the multi-rect plan's D3
chose, applied to every collection. Keep `el_effect_create / init / update /
render / capture`, the animation and modulator handles, and the layer order
calls. Done when `demo-capi` runs on the new surface and a regenerated
`capi-check` (removed with the step 5 C ABI in `747b004`; brought back here,
headless, linking only `libedge-lighting-c`) round-trips every
field. Expect ~185 entry points to become ~15.

(Built.) B3a added the generic surface, B3b ported `demo-capi` to it and removed the per-field functions and `el-deprecated.*`; the exported `el_*` symbols went from 282 to 96, and B4a added `el_field_enum_name` (97) (165 per-field functions and 22 shims gone; the 96 left at B3b were `el-field.h`'s 18, the 22 lifecycle / clock / layer-order / animation-attachment / preserved-pool calls of `el-effect.h` (the three preserved-pool calls went in B6c, 88 exports now; the pool's lookup, `el_effect_find_preserved_segment`, was added after the first review), and the animation and modulator calls). See `upgrade-notes.md` section 11.

(B3a built.) The additive half: `lib/capi/el-field.{h,cpp}`, no export removed or
changed. Typed `el_effect_set_` / `get_` `bool`, `i32` (INT, UINT
and ENUM), `f32`, `vec2`, `vec3`, `vec4` (12 exports), `el_effect_get_count`,
`el_effect_resize`, `el_field_count`, `el_field_at`, `el_field_info`,
`el_collection_info` (the last added so a host can read a cap) - 18 new exports in all; the
enumerators are `EL_CFG_<FieldId name>` (the `EL_FIELD_*` names are the animation
fields'), with `el_field_type_e` and `el_collection_e` mirrors, one parity
`static_assert` each and `tests/capi-field-parity-test.cpp` for the counts. Review fixes: `FIELD_UNBOUNDED` is exactly FLT_MAX;
`FieldDescriptor::readOnly` (only the preserved id); `field` and `collection`
are plain `int32_t` parameters; a NULL index is refused on a field in a
collection; refusals log at ERROR for caller errors and WARN for an
out-of-range value or size; the introspection structs have a documented,
asserted layout (`usesRect` / `usesItem`, `readOnly`). Result
codes appended: `EL_ERROR_TYPE_MISMATCH` (-7), `EL_ERROR_OUT_OF_RANGE` (-8),
`EL_ERROR_NOT_SUPPORTED` (-9: rect != 0, resizing the rect group or the preserved
pool). The collections live in the C++ table as `CollectionInfo` (count, resize,
cap; unit-tested): `MAX_NEON_RECTS`, `MAX_ARCS`, `MAX_SEGMENT_BOOSTS`,
`SPOT_MAX_LAMPS`, and `MAX_COLOR_STOPS` = 128 for the four stop vectors (nothing
in the library bounds them, so the cap is a chosen C-boundary limit); grown
elements are the collection's default element: value-initialised, except a
colour stop, which is position 0 and colour (1, 1, 1, 1) in all four stop
collections (the old ABI's seed; a zero stop renders as dark).
`tools/capi-check` is back, links only `libedge-lighting-c`, headless (the staging
calls touch no GL, so no window is made and they work before `el_effect_init*`),
and is a ctest: every field set and read back at its first and last element, and
every refusal. B3b (port `demo-capi`, remove the per-field functions and
`el-deprecated.*`) is built, above.

B3 also adds what B1 left out: the collections' sizes and caps (`MAX_ARCS`,
`MAX_SEGMENT_BOOSTS`, `MAX_NEON_RECTS`, `SPOT_MAX_LAMPS`, and 128 for colour stops)
as part of the collection description. And it makes the C ABI REFUSE values it
accepts today, because validation now comes from the descriptors' `min` / `max`.
The old ABI did not clamp these: it stored any finite value, and the renderers
clamped, floored or broke on it. Now refused: neon or lens-flare `resolutionScale`
above 1 or below 0.001; `spotlight.resolutionScale` outside 0.125..1;
`debug.sharedBufferInsetSize` outside 0.1..1; `numSamples` 0 or above 128;
`gradientLutSize` below 4; `lanes` below 1; `bandWidth` below 1; `droplets.amount`
outside 0..1; geometry `width` / `height` below 1; `cornerRadius` below 0;
`filamentFalloff` below 0.001; `throwLength`, `apertureWidth` and `bloomRadius`
below 1; `colorTemp` outside 1800..8000; `beamAngle` above 170; `spreadFalloff`
above 2; lamp `softness` outside 0..1; `rayDensity` above 1; `Arc.length` above 1;
`ColorStop.color` outside [0, 1] in every component, alpha included (the stops
are baked into an RGBA8 LUT); `ghostTint`, `opaqueColor` and `wireframeColor`
components outside [0, 1]; and the id of a light (B3: the preserved segment's, since B6 an arc's and a segment's), now read-only
identity (every set is `EL_ERROR_NOT_SUPPORTED`, range 1..INT32_MAX). The new
count caps are refusals too, all uncapped before: more than `MAX_ARCS` arcs,
`MAX_SEGMENT_BOOSTS` segments, `SPOT_MAX_LAMPS` lamps or 128 stops in a vector. The
refusal applies only at the C boundary, never to C++ writers (animations,
presets); no shipped preset, demo slider or tool sets such a value (grepped when
B1 was reviewed), but a C host that does gets an error where it got the value
stored.

**B4. One demo UI.** Both demos draw their widgets by walking the table
(sliders from type and range, collections as lists); hand-written panels
remain only for compound tools (the stop editor, presets). `demo-capi`
reaches the table through `el_field_info(field, &info)` so it still cannot
see `lib/include`. Done when both demos show every field and the two
`debug-ui.cpp` files lose their duplicated panels. Decide there where the
table's soft ranges and the demos' sliders differ: `resolutionScale` soft min
0.25 against the demo's 0.125, `filamentFalloff` 0.001 against 0, the rect and
lamp `position` (one range for x and y in the table, per-axis in the demo), and
`lensFlare.size` soft min 0 against 0.1.

(B4a built, 2026-12-06.) The table now carries what a generic UI needs and the
C ABI exposes it; the panel itself is B4b. Each `FieldDescriptor` gained
`help` (one ASCII sentence with the unit, from config.h's doc comment; the C++
demo's tooltips folded in), `hint` (a `FieldHint`: `NONE`, `COLOR` for a
colour in [0, 1], `COLOR_HDR` for the three colours that may exceed 1 - the lens
flare colour, the ghost colour (its values above 1 brighten the ghosts) and a
lamp's tint -
and `APP_POSITION` for the three app-pixel positions) and `enumNames` (the five
enums' display names, lengths pinned by `static_assert`). No `APP_LENGTH` or
`ANGLE_DEGREES`: the demos draw a width, a height or an angle with the same
slider as any other float, so no widget needs telling. `el_field_info_t` grew
`help` and `hint` (size 56 -> 72, offsets in el-field.h) and
`el_field_enum_name` is the one new export. Soft-range decisions, by the rule
"a demo's range wins when narrower AND deliberate (a comment, a measured reason
or the hard limit), else the table's stands": `neon.resolutionScale` and
`lensFlare.resolutionScale` soft min 0.25 -> 0.125 (the comparison page
measures to 0.125; both demos slide there; `spotlight` already did);
`lensFlare.size` soft min 0 -> 0.1 (below about 0.1 the sun's core and glow vanish while the haze and rays remain, so 0.1 is the demos' useful floor); `filamentFalloff`
stays 0.001 (the demo's 0 floor is B4b's change); positions keep one range and
`APP_POSITION` tells the UI to range each axis itself. Mismatches where the
table stands (no demo comment or measurement for the narrower range):
`hueRotationRate` and `droplets.speed` (demos 0..2 and 0..4, table -2..2 and
-4..4: a negative rate reverses the motion and both are legal, `lensFlare.rotationRate`
already shows -2..2), `colorTransitionDuration` (demos 0..2, table 0..10), and
`demo-capi`'s geometry (width 100..1600, height 100..1200, corner radius 0..200
against the table's 3840, 2160, 1080, which the C++ demo uses).

(B4b built, 2026-12-06.) `demo-common/src/` (compiled into both demos, ImGui and
the standard library only) holds `FieldPanel`, which walks a `FieldBackend` in
table order: a header per top-level path component, a node per struct, each
collection a list with Add / Remove last, labels from the path, tooltips from
`help`, widgets from type, range, `enumNames` and `hint`, typed values clamped
to `[min, max]` before any set. `demo/` backs it with the C++ table (every value is
shown from the active config), `demo-capi/` with `el_field_info` and the generic
get / set calls on rect 0. Coverage is a self-check that logs a field neither
drawable nor skipped (the skip list is empty). `debug-ui.cpp` went from 1876 to
849 lines (C++) and 1780 to 651 (C ABI); all demo sources (`demo/src`,
`demo-capi/src`, `demo-common/src`) from 6735 to 6414 before the follow-up. Follow-up (adds panel-hooks.cpp, 149 lines with its header; the shared animation row, colour picker and background section; `debug-ui.cpp` files end at 595 and 468 lines, the three demo dirs at 7161 against 6735 before B4b): a per-element
Remove (arcs, segments, lamps, stop lists), `panel-hooks.cpp` (Add seeds and the
three trap notes through `SetAddSeed` / `SetNote`), upper-case acronyms in labels. The arc seed is 0.25 of the perimeter in BOTH demos: a change from the C++ demo's old full-ring arc (the library default length is 1.0); the C ABI demo already used 0.25. The panel's runtime record (`GetDrawnFieldIds`) and `tests/field-panel-test.cpp` back the static self-check. Soft-range decisions
the panel made: `filamentFalloff` slides from the table's 0.001 (the demo's 0 was
below the field's floor), positions slide each axis over the viewport.

**B5. Animations over the table.** `FieldBoundAnimation` binds by
descriptor id; the 17 preset subclasses become recipes (a function returning
a configured `FieldBoundAnimation` or group). `Animation::Apply` writes
channel values, and `AnimationManager` composes per channel with a declared
mode (`OVERRIDE`, `ADD`, `MULTIPLY`), in attach order only for `OVERRIDE`.
Done when every preset renders byte-identically to the subclass it replaces
(a new `neon-scale-check presets` mode: each preset, 120 frames, against the
old build through the standalone-against-another-checkout path) and
`animation-target` passes.

*B5a built (2026-12-06):* the gate exists before anything changes -
`neon-scale-check presets generate DIR` / `presets diff A B`
(`tools/neon-scale-check/src/presets*.cpp`, README section `presets`): 119
cases (all 17 classes, the demo presets, `FieldBoundAnimation` bindings,
composition, end actions, seeks, speed, targets, structural presets), 120
frames each, recording the active config from the field table (exact float
bits) and a frame hash. The baseline from the pre-B5 library is in
`/private/tmp/claude-501/s/198896304316/scratchpad/b5-base` (session scratch
directory, not in the repo); if it is lost, regenerate it from commit
`0ac61869bb550c5809b2e5500f03f1f1db237d2f` (check it out, build with tools ON, run
`presets generate`), or from any later commit whose `lib/` is unchanged by B5.
B5c swaps each subclass for its recipe in the `Make*` factories of
`presets-cases.cpp` and diffs against that baseline.

*B5b built (2026-12-06):* binding by field id and composition per channel; the
17 preset subclasses are untouched (B5c). `FieldBoundAnimation` has ONE binding,
`Bind(FieldId, FieldIndex, component, modulator, ComposeMode)`; a channel is a
FLOAT leaf, or one component of a VEC2 / VEC3 / VEC4 leaf, and a bool, int, uint,
enum or read-only leaf is refused at `Bind`. Removed: `AnimatableField`,
`SegmentField`, `ArcField`, `SpotlightField`, `ColorStopField`, the eight
`Add*Field` methods and the eight `Get*Bindings()` views, and in the C ABI
`el_config_field_e`, `el_segment_field_e`, `el_arc_field_e`,
`el_spotlight_field_e`, `el_color_stop_field_e` and the nine
`el_animation_from_modulator` / `el_animation_add_*field*` functions, replaced by
`el_animation_bind(anim, field, index, component, mod, mode)` over the generic
surface and `el_compose_mode_e`; the exported symbols are 89 (97 - 9 + 1). New:
`animation/channel-compose.h` (`ComposeMode`, `ChannelKey`, `LocateChannel`,
`ChannelComposer`), `lib/src/animation/channel-compose.cpp`,
`tests/animation-compose-test.cpp`, a bind round trip and every refusal in
`tools/capi-check`. Decisions: (1) the rect of a field under the neon rects is
the animation's neon target, never `index.rect` (the one-rect-per-animation rule
and `animation-target` are unchanged); (2) the two PRESERVED_* collections keep
being addressed by stable id in `index.item` until B6 gives every light one (B6b did: ARCS, SEGMENTS and their stops are by id, the PRESERVED_* collections are gone);
(3) the apply path is the table's own `locate`, so a new float leaf is bindable
with no code (the old `writeScalar` switch is gone). The composition formula is
`value = (v + sum(ADD)) * product(MULTIPLY)`, `v` being the channel after every
direct and OVERRIDE write: OVERRIDE (and the preset subclasses' direct writes)
applies at once in attach order, because "last wins" is an order; ADD and
MULTIPLY are collected in a `ChannelComposer` the manager installs for its
`Apply` and resolved after the last animation, so they cannot depend on it (the
terms are summed and multiplied in ascending order, so not even float rounding
does). The collector reaches `FieldBoundAnimation::ApplyAt` through a
thread-local scope rather than a new parameter, so the virtual `Apply` /
`ApplyAt` signatures, `AnimationGroup` and the 17 subclasses did not change; B5c,
which changes the subclasses' `ApplyAt` anyway, replaces the thread-local with
an explicit composer parameter. Outside a manager (`Animation::Apply` on a
Config, `el_animation_apply`) ADD / MULTIPLY apply at once in binding order -
as does an animation applied to any Config other than the manager's own target
(a scratch copy inside a subclass's `ApplyAt`): the scope records the target
Config, and a write to another one never reaches the outer composer. The
composer is a local of `Apply`, so a manager holds no per-apply state and
stays read-only under `Apply`. A NaN or infinite ADD / MULTIPLY term is dropped
and logged once per binding (the order-independence claim is for finite terms). A
RESTORE saves one float per OVERRIDE binding at its own channel (it used to
snapshot whole vectors, which also undid unbound edits and resizes); an ADD /
MULTIPLY binding restores nothing, it simply stops contributing. Verified by
`presets diff` against the B5a baseline: all 119 cases identical. Two cases that
only exist with `Bind` record the new RESTORE semantics on purpose
(`endaction.field.restore_after_arcwipe`, `endaction.field.restore_arc_appended`),
so the baseline B5c compares against is `b5b-base` (the 119 old cases plus those
two; `presets diff b5-base b5b-base` shows only them as only in B). Frame hashes
depend on the build type (a Release build differs in 5 `target.*` hashes with
identical configs): regenerate and compare with the baseline's build type; the
config dump is build-type independent.

*B5c built (2026-12-06):* the 17 preset subclasses are recipes and
`neon-animations.h` is deleted - B5 is done. `lib/include/animation/animation-recipes.h`
(+ `lib/src/animation/animation-recipes.cpp`) has one `Make*` function per class,
with its constructor's parameters and defaults, returning a
`std::shared_ptr<FieldBoundAnimation>`; the four `*Curve` adapters are four
recipes of `Bind(field, mod)`. `presets diff b5b-base b5c-out`: all 121 cases
identical, the config bits and the frame hashes. The pieces, and why:

- **Two new modulators** (`animation/recipe-modulators.h`), the only places no
  existing one is bit-identical. `AlternatingSign(base, halfPeriod)` is
  `HueRotationReverse`'s `floor(t / half) & 1` flip: a SQUARE `Oscillator`
  reduces time to a cycle phase first and rounds a flip on the boundary the
  other way. `ArcWipeProfile(START | LENGTH, ...)` is `ArcWipe`'s three-phase
  timeline (the expressions copied verbatim, so even float contraction is the
  same); the wipe sets two channels of one arc from one timeline, so it is two
  modulators over the same arguments. Every other preset is an `Oscillator` or an
  `Ease` bound to a channel (the segment recipes hold length and boost with a
  `Constant`, as the subclasses re-wrote them every frame).
- **`FieldBoundAnimation::RequireElements(collection, parent, minCount, seed)`**
  for the structural presets: before the bindings write it grows a vector to at
  least `minCount` elements (the collection's default element, then each
  `SeedValue` write - `SegmentTravel` seeds length and boost, so an intermediate
  slot is lit like the driven one, as before), never shrinks, never touches an
  element that exists, and applies in attach order like a direct write. Only the
  growable collections (arcs, segments, the three stop vectors, lamps) are
  accepted. RESTORE and HOLD_* keep what the subclasses did: a requirement
  snapshots its collection WHOLE at `CaptureBaseline` and restores it whole
  (a closure over a typed copy, `snapshotOf`), and a binding inside a required
  collection is "covered" and saves no float of its own; every other binding
  keeps B5b's per-channel restore.
- **`FieldBoundAnimation::SetDurationRebuild`** and `SetBindingModulator`: a
  recipe whose modulator depends on its duration (the sine's frequency, an
  ease's length, the wipe's phases) installs a hook `SetDuration` calls, so the
  demo's Duration slider retimes a preset exactly as `OnDurationChanged` did.
- **The explicit composer** (replaces B5b's thread-local): `Animation::Apply(cfg,
  ChannelComposer *)` is the virtual; `Apply(cfg)` is the nullptr form;
  `ApplyAt(cfg, elapsed, composer)`; `AnimationGroup` forwards it;
  `AnimationManager::Apply` passes its local composer. `GetActiveFor`, `Scope`
  and the two `thread_local`s are gone. nullptr means "apply ADD / MULTIPLY at
  once", so an animation that blends through a scratch Config passes nullptr for
  it and cannot leak into the outer frame (the review's repro, still a test).
- **Behaviour that changed** (none in a gate case): a preset is now an ordinary
  `FieldBoundAnimation`, so `el_animation_bind` accepts one (it was refused as
  "not field-bound"; a group still is); a rect past the group is silent for the
  arc / segment / stop bindings too; RESTORE of a recipe that was never
  `CaptureBaseline`d writes nothing (the subclasses wrote 0.0, or an empty
  vector, which darkened the neon); a preset's `SetDuration` hook is installed
  after construction, so `SetDuration` back to the constructed value is a no-op
  as it was. The C ABI lost nothing (89 exports; 88 since B6c). `EdgeExpand` stays a demo-only
  `Animation` subclass: its arcs depend on the rect's geometry, which a
  modulator cannot see.

**B6. One pool of lights.** Arcs and segments get a stable `id` each;
`segmentBoosts` and `preservedSegmentBoosts` merge into one id-addressed
collection, and so do the arcs. Animations address a light by id, not slot.
`SegmentUtils::FillEffectiveSegments` and the preserved pool go. Done when
`sequence` and `cover` are byte-identical on configs with no preserved
segments, and a test shows two animations on two segment ids never clobber.

(Built, 2026-12-09; commits f67b4e6 .. 7bc57b3.) Why one pool is enough: F6's
second pool existed only because index-addressed writers clobbered each other, so
the cure is to address by identity, not to keep two lists. B6.0 (f67b4e6) prepared
the tools (`sequence --digest`, `presets diff --ignore`, baselines); B6a (85c1e47,
132ca56) gave `Arc` and `SegmentBoost` a stable `id` with `util/light-ids.h`, erase
and find-by-id in `CollectionInfo`, `el_effect_erase` / `el_effect_find_by_id`, and
the preserved pool stayed; B6b (2b3c628, 311cc11) made animations address lights by
id (`ChannelKey`, `RequireLight`, recipes with an `id`); B6c (4744a37, f29af4a,
22338f0) removed `PreservedSegment`, `preservedSegmentBoosts`, `util/segment-utils.h`,
`FillEffectiveSegments` / `mEffectiveSegments` (the renderer reads `segmentBoosts`
directly; `PackSegmentBlock`, `SegmentLUT::Bake` and `GetGlowEmissionBound` clamp to
`MAX_SEGMENT_BOOSTS`), the PRESERVED_* field ids and collections (`FieldCollection`
renumbered, C enum values shifted), the three preserved exports (88 now) and the
B6a exemption in `check-config-fields.py`; the review fixes (750b8e4, 7bc57b3) gave
the arc recipes an `arcId` and capped ids at INT32_MAX.
Decisions (section 5 of the B6 plan): id 0 is anonymous and never matched; a new id
is the highest + 1, capped at INT32_MAX (then the lowest free); duplicates are not
enforced (`HasUniqueIds` checks); `RequireLight` is separate from `RequireElements`,
which now refuses ARCS and SEGMENTS; the shader cap sits on `segmentBoosts` alone, in
list order; a find miss is `EL_ERROR_OUT_OF_RANGE`.
Gates: `sequence --digest` identical to the B6.0 baseline on all three command sets;
`cover` 0 px; presets: 16 intended movers at B6b (the segment recipes with an id above
the start count add one light where the old index grew several), 0 at B6c besides
`field.preserved` becoming `field.segment_by_id`, which draws the same 120 frames;
ctest and capi-check green, mutations caught. The review found no critical or high
defect. Open trade-offs: an id freed at the top is reused, so a held id or binding
retargets the next light added; an id-only change re-runs the LUT bakes (CPU only).
Upgrade notes: section 13 of `docs/guides/upgrade-notes.md`.

*From the B5c review, since fixed (2026-12-08):* I93 in `docs/records/review-findings.md` - nothing in the effect calls `CaptureBaseline`, so a stopped RESTORE animation wrote its capture-time snapshot every frame until detached and wiped a later host edit (`rv.arcwipe.restore.2arc`). Fixed: under a manager (an overlay rebuilt from the base) a stopped RESTORE writes nothing; standalone (a persistent config) it restores once per stop. The presets baseline after the fix is `i93-after` (scratchpad; ten RESTORE cases moved against `b5c-base`), which was `b5c-base` (the 121 `b5b-base` cases plus 12 new: the eleven `rv.*` moved-base cases and `compose.group.add_multiply`).

### Phase C - the frame contract (F5, F7, F12)

**C1. `FrameContext`.** `BaseRenderer::Update`, `RenderOffscreen` and
`Render` take `const FrameContext &` and no `Config`; `OnConfigChanged` is the
only place a renderer receives settings, and each keeps what it needs. The
target FBO and viewport origin are in the context and restored from it, not
queried. Done when every gate is byte-identical and a new
`neon-scale-check host` mode (added in this step: the effect drawn under a
host's conditions) draws it into a sub-viewport of an FBO at a non-zero
origin - which needs every `gl_FragCoord` reader to subtract `uViewportOrigin`; list
them in the step's notes.

(Built, 2026-12-10; commits 23fc81f (C1.1, shaders), b30226d (C1.2 and C1.3,
renderers and tools), 843daa6 (C1.4), b173e8e (C1.5) and the follow-up that
closed the review.) Decisions taken, each the plan's recommendation: ONE
`FrameContext` (`renderer/frame-context.h`: `targetFbo`, `viewportOrigin`,
`viewportSize`, `deltaTime` as a float, `clockTime` as a double), handed to
`Update` too, where the target fields are zero; `Render(w, h)` stays and queries
the bound FBO ONCE, then calls the new `Render(fbo, origin, size)`, which binds
the FBO and sets the viewport; the C ABI gains `el_effect_render_to` (89 exports;
`el_effect_render` untouched); `RenderTargetState` and every per-pass capture are
deleted in favour of `RestoreTarget(ctx)`; the effect installs no scissor of its
own (a host scissor is the host's, and the opaque fill's clear intersects the
context rectangle with it); offscreen caches stay keyed by size, never origin.
The `gl_FragCoord` readers that draw the caller's target subtract
`uViewportOrigin` (`neon-fill.frag`; `neon-blit.frag`; `neonDither` in
`neon-grade.glsl`, which the blit, the edge ring and the ring field's composite
share; `droplets.frag`; `lens-flare.frag` on its direct path, its scaled buffer
drawing at 0); the passes that draw their own buffer (emission, glow coverage,
gather, pass 1b, the field bakes, the combine) read `gl_FragCoord` against that
buffer and take none. Gates: every previous gate byte-identical at origin 0
against the B6 baselines (sequence digests, `cover` at 0 levels, presets), plus
`host`: 20 cases at an aligned origin (128,64), an odd one (173,91), an origin
alternating every frame, and the odd origin under a host scissor, each region
against the origin-0 reference, the prefill untouched outside it (the 1 px ring
included), FBO and viewport restored, and a probe renderer checking the context.
**Tolerance:** an aligned origin is byte-exact in every case. At an odd origin
seven cases (the one-sided cut, the plain ring pass, the translucent ring, the
scaled flare, both spotlight scales, all layers) may differ by one level inside
the region: they draw through an interpolated uv and the GPU interpolates in
window coordinates, where the rounding depends on the origin's parity (the same
property the neon's `REGION_ORIGIN_SNAP` exists for). Nothing outside the region
is ever tolerant. Mutation tests: removing each `uViewportOrigin` subtraction in
turn, a dropped restore, and a negated origin on the plain ring pass each fail
the matching case, so the aligned (exact) mode is what carries them; a CONSTANT
offset added to the origin is invisible by design, since the reference and the
host shift together. Review: no critical or high finding; the follow-up added the
cases the review found missing (the plain ring pass, a rect and droplets
overrunning the frame, the wireframe on the frame boundary), corrected stale
comments and a capi-check comment. Not covered: drawing to the default
framebuffer (the tool's hidden window has no framebuffer it can read back
reliably), and `el_effect_render_to`'s rectangle refusals and success path, which
need GL and no tool calls the C export. See `upgrade-notes.md` section 14 and the
`host` section of `tools/neon-scale-check/README.md`.

**C2. A renderer registry. BUILT 2026-12-11 / 2026-12-13** (commits 9616316,
158e5c8, plus the review follow-up). Renderers are created by id from
`RendererRegistry` (`renderer/renderer-registry.h`), so `edge-lighting.cpp`
includes no concrete renderer. `RendererLayer` (now in `renderer/renderer-id.h`)
stays an enum of the five built-ins, whose `RendererId` is the layer bit and so the
C ABI's flag; `CUSTOM` is gone and a host's renderer gets an id `0x80000000 | n`
from `Register` / `AllocateId`. `GetLayer` became `GetRendererId`; the layer calls
cover customs as one permutation; `AddRenderer(ptr)` refuses an unregistered or
duplicate id. **Decision: a hand-listed table, not a static registrar per
translation unit** (the original wording of this step): the built-ins are listed in
`lib/src/renderer/builtin-renderers.cpp` and registered by
`RendererRegistry::Instance()`, because an object file of a static library nothing
references is dropped by the linker, registrar included, and forcing it needs
`--whole-archive` / `-force_load` per consumer (CMake 3.24's
`$<LINK_LIBRARY:WHOLE_ARCHIVE>`; we declare 3.15, and Tizen's toolchain differs). A
new built-in is one line there, its enumerator, its CMake source and, only for a C
flag, one `el-types.h` constant. **Done-when check:** ctest `core-renderer-free`
(`tools/check-core-renderer-free.py`) fails if `lib/src/core`, `lib/include/core`
or `lib/capi` includes any renderer header outside an allow-list (any include
spelling) or names a concrete class. **Finding:** the plan assumed renderer
constructors touch no GL; every built-in's does (its `VertexArray` members), so the
CPU registry test checks ids and order but never `Create`s a built-in, and
`neon-scale-check host` covers creation. **Gates:** every previous gate
byte-identical (check, three sequence digests, cover `--max 0`, presets, instances,
shared-buffer, partition, mirrors, clock, flare-reuse, animation-target, host),
89 exports, ctest 386 with the registry tests (duplicates, default order, id
parity, custom add / permute / refuse, an id-reporting mismatch, the id counter's
limit) and mutation tests (a duplicate accepted, the default order swapped, a core
include in each spelling, the mismatch check removed). **Review:** no critical or
high finding; the follow-up documented why an unregistered / duplicate id is
refused, made the process-wide, register-once rule explicit, guarded the id
counter, made a refused built-in registration loud, and widened the include check.
See `upgrade-notes.md` section 15.

**C3. Time has one owner.** The gradient cross-fade becomes an overlay the
neon's config owns as data (`colorTransition { from, to, startTime,
duration }`, set by the effect when the stops change and advanced by clock
time), and `DebugRenderer` reads the same overlay rather than baking its own.
Idle release (`GLOW_COVER_RELEASE_SECONDS`, the field idle release) reads
`FrameContext::clockTime` or an explicit wall-time member, named as such.
Pixel change: a cross-fade now pauses with the clock. Done when `clock` gains
a case (pause mid-fade, resume, compare with an unpaused run offset by the
pause) and every other gate is byte-identical.

**Built (2026-12-14):** ae39f82 (`ColorTransition`, `BakeRing`, `EvaluateRing`),
e085b16 (the effect stamps the overlay, the neon and the debug strip read it,
`deltaTime` renamed `wallDeltaTime`), 154155c (`clock`'s fade case,
`time --mode stops`) and 9d2ab10 (the review fixes). As built it differs from
the paragraph above in three ways. `to` is not stored: it is the rect's own
stops, so there is one copy of them. The overlay carries a `chase` flag,
because a retarget in flight approaches the target exponentially (V34) and a
`{from, to}` pair cannot say that. And there is no "field idle release": the
fields are released by config and `LazyBake` state only, so the one timer was
the coverage table's, which now counts `wallDeltaTime` - a paused effect should
still free a table nothing reads, and a release is invisible (the table is
re-baked whole when next read). Owner's decision: an edit made while the clock
is paused snaps, a fade in flight freezes. The overlay is outside the field
table (derived state, and a ring is no `FieldType`), stripped by `SetConfig`,
and cleared once landed - the review found that a landed fade kept its `from`
and showed it again after the clock moved back. Gates: `clock`'s fade case
fails on b7c1b77 by 136 levels and passes; every other gate byte-identical,
the three `sequence` digests included (they drive cross-fades and chases);
409 ctest tests; animated-stop frames cost nothing measurable
(`time --mode stops`). See `upgrade-notes.md` section 16.

**C4. Logging and errors.** `log-util.h` gets a compile-time threshold
(`EDGE_LIGHTING_LOG_LEVEL`, default `INFO` in Release) so `LOG_D` compiles to
nothing, a runtime threshold, and a host sink (`SetLogSink(fn)`, and
`el_set_log_callback` in C). `Initialize` reports which layers failed
(`GetFailedLayers()`), and the C ABI gains `el_get_last_error`. Done when a
Release build has no `LOG_D` call sites left in the binary (`nm` / strings
check) and the C demo routes logs through the callback.

**Built (2026-12-14), C++ only:** b3c3232 (thresholds, sink, last error,
`GetFailedLayers`), fd9f045 (tests), 3b6c9ef (review fixes) and a471c88
(I86). The owner held back the C half - `el_set_log_callback`,
`el_set_log_level`, `el_get_last_error` (89 -> 92) - until the multi-rect
feature settles, so there is no C log control and the C demo is unchanged;
instead the C ABI compiles `LOG_D` out on every platform and its two per-frame
INFO lines (`el_animation_update` / `apply`) are `LOG_D`, so nothing a C host
calls every frame logs. The threshold is a cache option applied to every
target in the tree, not a PUBLIC definition: a host gets the `NDEBUG`
fallback. The sink replaces stdout (owner), with `DefaultLogSink` to keep both.
F12's "76 `LOG_D` in `el-effect.cpp`" was stale by then: 13 `LOG_D` in the
library, all C ABI getter echoes. Done-when as built: a Release library has no
`LOG_D` (compile-time test: a TU at WARN evaluates only the kept lines'
arguments), the default output is byte-identical (pinned by a test, since the
tools parse it), 426 ctest tests, 89 exports, `check` and `host` pass. Review:
no critical or high; the follow-up made the last error a fixed buffer (a
`thread_local std::string` written by a `LOG_E` at exit is a destroyed
object), clamped the level, and documented the sink's lifetime.

### Phase D - the render kit (F2, F4, F10)

Phase D is where pixels are most at risk; every step is byte-identical
unless stated, gated by `sequence` (with and without bypasses), `instances`,
`shared-buffer`, `partition` and the `cover` diff at `--max 0`.

**D1. Versioned resources.** `UniformBuffer` and `BaseLUT` already count
uploads that changed their bytes; extend the same `GetVersion()` to
`Texture2D`, `Framebuffer` attachments, `Mesh` and a new `UniformSet` (a
value struct of a pass's plain uniforms, hashed). No behaviour change yet.

**Built (2026-12-14):** 5d944fe (`Stamp`, `PassKey`, `PassCache`, the
`UniformSet` shape), bee0dbb (`GetUploadCount` renamed `GetVersion`), 2177444
(stamps on `Texture2D`, `Framebuffer`, the neon's `Mesh` and offscreen images)
and 24b750e (review fixes). As built it differs from the paragraph above:
`PassKey` compares bytes and never hashes (owner's decision; see
`render-kit-plan.md` section 7), and only `UniformBuffer` counted changed-bytes
uploads - `BaseLUT` moves on every `Upload`. The review found a framebuffer
whose storage went without its stamp moving (it moves now on release and on a
failed resize), images marked after a clear rather than before, and padded
types accepted into a key. No frame moved: cover and presets identical to the
baselines, reduced `sequence` digests identical to a4fa54a's, 456 ctest tests.

**D2. `PassKey`.** A pass declares its inputs as a list of versioned
resources plus its `UniformSet`; `PassKey` is their versions and the hash.
Move the neon's passes onto it one at a time, in this order, removing the
hand-written key each one replaces: emission (`EmissionInputs`), gather
(`GatherInputs` - `AnnulusCovers` stays as the region-reuse rule on top),
coverage table (the dirty masks stay as the PARTIAL-rebake rule; only the
"anything to do?" decision moves), pass 1b (`mOffscreen.reusable`), combine
(`CombineKey`). Each move is its own commit with `sequence --isolate` run.
`NeonBypass` bits map to "ignore this pass's key". Done when `applyConfig`
no longer clears any reuse flag and the gates are byte-identical.

**Built (2026-12-15):** `bbaade4` (the shade pass's uniforms as one X-macro
list, `neon-shade-uniforms.h`, that the upload and the key both read),
`8afe88a` (emission), `aa4b8eb` (gather, naming the emission table by its
`ProducedImage` stamp), `b13c42a` + `4a2fb06` (`sequence --scripted`, the cases
a key must see - written BEFORE the keys they judge), `ca39cfc` (pass 1b /
1c), `33388b6` (the two field schedules), `eb72f0f` (combine: `mCombineCache`),
`46927e8` (the key shadows written beside the keys), `cd4996d` (review H1) and
`81cfabb` (`OnlyIntensityMoved` deleted, `EmissionBake` folded into a key).
Differences from the plan above: (1) the glow coverage table keeps its
per-piece dirty masks as its key - they already are the key (owner decision),
so only the emission, gather, shade, field and combine moved; (2) the
`LazyBake` state machine stays (settle for a frame, the I56 intensity gain);
only its invalidation now comes from the field keys (`makeFieldKey` /
`makeRingFieldKey`: the shade inputs minus intensity, hue, mvp, layout and
split, plus `appendFieldInputs`), which is why `OnlyIntensityMoved` fell out;
(3) the gates are NOT byte-identical for the shipped renderer, by the owner's
decision (2026-12-15): `applyConfig` no longer clears anything, so pass 1b is
reused after a change it does not read (the opaque fill, the cutoff feathers
the blit owns, other layers) and the fields no longer wait a frame after one.
The `normal` sequence digests and six hue preset frame hashes moved within the
bound (worst 2 levels); `forced` and `exact` stayed byte-identical to the
pre-D2 baselines (kept as `cmake-build-release/gate-baselines-9d2ab10`), and
restoring the old clears brought the old digests and 0 / 133 preset diffs
back, which proves the cause. `SharedBuffer::Release` now moves the buffer's
version. (4) Review finding H1: the field keys first lacked the sample count
and the sample block, and no scripted case could show it, because field reuse
only appears in the `normal` run and a stale field stayed within its 2-level
bound; the fix follows the rule that a field key holds everything its bake
reads except hue and intensity. The field keys are therefore guarded loosely;
an exact field-versus-fresh-bake comparison would be the real test and does not
exist. Most single inputs dropped from `makeShadeKey` also survive mutation
because others shadow them (documented in the code); the whole uniform list
plus the mesh stamp together is caught.

**D3. `ScaledTarget`.** One component owns: a format tier list, the buffer
(over `SharedBuffer`, which already has tiers and windowed clears), the
region and its uv map, the blit with its dither, and a `PassKey` for reuse.
The flare and the spotlight move onto it first (their reuse already matches
the model - `FlareInputs`), then the neon's `mScaled`. Done when
`SCALED_FORMATS` exists once and `flare-reuse` plus the neon gates are
byte-identical.

Built (2026-12-17), `1b77fdb`..`5c91020`: `ScaledTarget`
(`buffer/scaled-target.h`) is a `SharedBuffer` plus a `PassCache` and nothing
else; `ScaledTarget::DefaultFormats()` is the one list (RGBA16F with
`holdsSubLevels`, then RGBA8), `SizeFor` the one size rule, and `FrameCore` /
`ScaledFrame` the one frame struct. The flare (`a96afd4`) keys its reuse with
`makeFlareKey`, a `PassKey`; the spotlight (`92a170b`) and the neon's `mScaled`
(`857e936`) moved onto it; the three walkers, format lists and frame structs
went with them. Differences from the plan above: (1) the blit is NOT in it -
each layer reads its buffer differently (the neon's cut and cutoffs, the
spotlight's `vPos` position, the flare's dither) - nor is the region and its
uv map, which is neon geometry; (2) the neon uses the target's format list,
`Begin` overload and `FrameCore` but not its `PassCache`: its buffer is written
by several passes keyed in `mOffscreen.cache` since D2; (3) the spotlight got
no reuse key: skipping its scaled draw on a still frame (a hack, an upper
bound) saved 12-15% of a 0.3-0.85 ms frame at 0.5 on an M2, not enough for a
key whose staleness would be silent (`spotlight-reuse --time`); (4) a byte key
lost what `FlareInputs` had for free - the config's table-derived
`operator==` covering a new field - so the config part is
`AppendLensFlareConfig` (`lens-flare-key.h`, `bce6b82`), held to the field
table by `tests/lens-flare-key-test.cpp`, which perturbs every
`LENS_FLARE` leaf and fails if the key does not move. Byte-identical: every
gate, all three sequence digests (`normal` included), cover at max 0, 0 / 133
presets, and the flare and spotlight per-frame digests against the parent
build - two new modes, `spotlight-reuse` and `flare-reuse --digest`, since
`check`, `host` and cover never render either layer across builds. The RGBA8
tier, where the flare's and the spotlight's pass dither themselves, is reached
with `--force-8bit` (`f7f413c`, a tool-only `SharedBuffer::SetFormatRefuser`)
and was compared by hand against the parent with the same refusal patched in:
identical. Mutations caught: `holdsSubLevels` ignored (only by the two digest
modes - every other gate compares a build with itself), a flare key input
dropped (`flare-reuse`), `SizeFor` rounding (two CPU tests and the spotlight
digest).

**D4. `PipelineState`.** A value (blend enable / func / equation, colour
mask, cull, depth, scissor) applied whole before each draw through a small
cache of the current state. Replaces every `glDisable(GL_BLEND)` /
`glBlendFunc` pair in the renderers and the "phases leave blend on" rule.
The host's state is captured once per `Render` and restored at the end,
which also retires the "caller must supply cull, mask, equation" contract.
Done when `neon-scale-check host` passes with a hostile host state (alpha mask off,
`GL_MAX`, culling on, depth on) - today it would not.

Built (2026-12-17), `33aa4cc`..`3524fed`: `PipelineState`
(`gl/pipeline-state.h`, a memcmp-able value with presets and `With*`
modifiers) applied through `GLState` (`gl/gl-state.h`, a cache over a
`GLStateDriver` table the CPU tests fake), reached through
`FrameContext::glState` and `GLStateScope` (`EnterGLState(ctx)` at the top of
each phase). Every renderer migrated; the effect captures the host's state
once per `Render` and restores it (`SetRestoreHostState`, C++ only, default
on). Retired: `ClearClipsLikeDraw`, the coverage bake's host-mask read, every
closing "leave blend on" call, the three `GLUtils` scope guards and the "caller
must supply" contract. Differences from the plan above: (1) the host's scissor
is an INPUT, not just state to give back - composites onto the caller's
framebuffer are clipped by it, offscreen passes ignore it, as they did; (2) a
renderer driven without an effect captures and restores per call (review
finding: a per-call fallback cache otherwise lost the host's scissor between
the two phases); (3) a host's own renderer is handed the host's captured state
before each call, not what the previous layer left (review finding), and the
cache forgets after it; (4) GLES has no polygon mode, so it is not a field;
depth func, stencil func / op and the like are neither changed nor captured
(listed in the header). Default-host frames byte-identical on every gate; the
new `host` cases (hostile blend, `GL_MAX`, masks, cull, depth and stencil
never-pass, a tiny scissor; switch off; a vandalising host renderer; each layer
driven directly) failed on the parent (81 FAIL lines) and pass. State calls
per frame fell (21 -> 10 for all layers, 2 -> 0 for the neon alone, plus 16
capture queries; `state-calls`). Mutations caught: capture skipped, one
renderer's `Apply` dropped, the `Forget` after a host renderer removed, the
scope's restore dropped. The capture's cost on a Tizen / ES driver that syncs
on queries is unmeasured; the switch is the way out if it shows.


**D5. Uniform handles.** `ShaderProgram` resolves each uniform a pass uses
once, after link, into a typed handle; `SetUniform("uName", ...)` by string
goes. A uniform the compiler removed resolves to a null handle that ignores
writes, which retires the `CutReads` exception list (I63). Done when no
string uniform lookup remains in a frame path and Tizen's
`uniform '...' not found` log cannot occur by construction.

**Built (2026-12-14):** d7f5d5c (`Uniform<T>`, `ShaderProgram::Resolve`, the
`neon-scale-check uniforms` gate), one commit per renderer (25c56be spotlight,
d0aa8c3 neon combine, 178db14 debug, c613abc droplets, 61a1338 lens flare,
c58e3bd / 7bc9941 / d7bc550 the neon by pass - `CutReads` deleted in 7bc9941),
960b59c (the string API deleted), and two review fixes: 2df6dc5 (the unused
array handle deleted) and 541b105 (`uniforms` also compares each handle's type
with `glGetActiveUniform` and fails on an active uniform nothing sets - which
found `uViewportOrigin` declared but deliberately unset in pass 1b). Handles
live with their program, so with several rects the value cache follows the
program's real state. A misspelt name, a wrong type and a dropped resolve each
fail `uniforms` (mutation-tested). No frame moved: cover and presets identical,
the three full `sequence` digests identical to the baselines, `instances` and
`mirrors` pass, 464 ctest tests.

**D6. Context loss.** `BaseRenderer::ReleaseGL()` and the effect's
`OnContextLost()` / `OnContextRestored()`: every GL object is dropped
without GL calls, programs and buffers rebuild on the next frame through the
existing lazy `Ensure*` paths, versions reset so every `PassKey` misses. Done
when `neon-scale-check host` destroys and recreates the context mid-run and the next
frames match a fresh effect.

Built (2026-12-19), `ff6ea62`..`7a9eb8f`: `GLContext::Generation()` /
`Lost()` (`gl/gl-context.h`, one process-global counter) and `GLName`, a name
plus the generation it was made in. Every wrapper that owns a GL name
(`Framebuffer`, `Texture`, `VertexArray`, `UniformBuffer`, `ShaderProgram`,
and through them the LUTs, meshes and shared buffers) forgets a name from an
older generation the first time anything asks - `IsValid` false, never a
`glDelete`, from a destructor either - and makes a fresh one on its next
creating use; `Stamp::renewIfLost` gives it a new id, so every `PassKey`
naming it misses. `BaseRenderer` gains `OnContextLost()` (default no-op) and
`OnContextRestored()` (default `Initialize()`); the neon, the flare and the
spotlight reset every "already done" they hold (pass caches, `LazyBake`s,
program-built and failed-program flags, coverage layout, masks and width
hysteresis, frame state, format tiers), and the droplets and debug layers
need nothing, since their `Initialize` rebuilds on stale wrappers. The effect's
`OnContextLost()` / `OnContextRestored()` are C++ only (no C export: the hold
on new exports stands). Differences from the plan above: (1) the
generation, not a per-wrapper `Abandon` list, is what makes a name stale - the
plan's own recommendation (item 5b), and nothing can be left off a list; (2)
while lost the effect is inert (`Update` and `Render` return at once, the clock
does not run), `SetConfig` keeps the config without notifying the renderers
and the restore hands them the latest, and `Initialize` / `AddRenderer` are
refused, since each creates GL objects (review finding H1: a config set while
lost uploaded with no context and the restore then re-uploaded nothing); (3)
an effect that was NOT told notices the moved generation at its next
`Update`, `Render`, `SetConfig` or `AddRenderer` and rebuilds itself (H2:
otherwise a second effect in the process drew from empty wrappers, and one
draw went through buffer 0 and faulted in the driver); (4)
`VertexArray::DrawArrays` skips a draw whose buffer holds no data, so no path
can make the driver read attrib offsets as client pointers; (5) the gate is
its own mode, `neon-scale-check context-loss`, not cases in `host`: 21
scenes, each restored frame and the shared buffer byte-identical to a fresh
effect, before and after a config change, a resize and a layer toggle, with
every glad entry point the library names wrapped to fail on a GL call or a
delete while lost and on a delete of a name the new context did not make. The
gate's own first version burned names that compounded across scenes (89 GB
on a 16 GB Mac before it was killed); it now has a footprint guard
(`phys_footprint`, 4 GB by default). Limits: one generation per binary (the
static library and `libedge-lighting-c.dylib` each hold their own), and a
host must report the loss before it creates any GL object in the new context,
or the library declares those stale and leaks them (forgotten, never deleted).

### Phase E - shape of the scene and the package (F8, F11, F13)

**E1. Shapes own geometry.** `Scene { shapes[], neon, droplets, flare,
spotlight, debug }`; a `Shape` is `{ id, geometry, enable }`; the neon's rect
configs reference a shape id; droplets, flare and spotlight clip name the
shape they follow (default: the first). `glowSide` moves to a shared shape
property the droplets may read. Done when no renderer outside the neon
includes the neon's config and the gates are byte-identical on single-shape
scenes.

Built (2026-12-20), `66303e3`..`985e6f7`, with owner decisions the paragraph
above did not have. `Config` keeps its name (no `Scene`), and `Config::shapes`
is `std::vector<Shape>` (default one shape of id 1, `MAX_SHAPES` = 8). A `Shape`
is `{ id, geometry, enable, glowSide, glowSideSoftness }`: the side moved with
the geometry, not "to a property the droplets may read", because the droplets'
band and the glow must read the same side of the same outline (two rects with
different sides on one outline now need two shapes; two rects may share one).
`NeonRectConfig` lost `geometry`, `glowSide` and `glowSideSoftness` and gained
`shapeId`; `droplets.followShape`, `lensFlare.followShape` and `debug.shape` name
the shape a layer follows, `spotlight.clipFollowsShape` (default off) and
`clipShape` let the clip take a shape's position, size and corner radius while
keeping its own softness and mode. 0 is "the first shape", a dangling id
resolves to it and is logged once per change, an empty list resolves to a
default shape (`Config::ResolveShape`, `GetShapeOf`; `GetPrimaryGeometry` is
gone). `Shape::enable` false hides every follower (neon rects, droplets, flare,
debug box) EXCEPT a spotlight clip that follows it, so lamps never suddenly
unclip; the neon's effective enable is layer AND rect AND shape and feeds the
drawn count, the `OpaqueMode::ALL` owner and `IsAnyNeonEnabled`. Ids are
identity as for lights (B6): an erase or a shrinking resize repoints every
reference to a dropped id to 0, so erasing the first shape moves every
0-reference to the new first shape. The one named exception to "no layer
outside the neon reads neon config" is the debug layer (owner decision): its
colour strip, stop dots and hue need a rect's stops, blend space and hue rate,
so `debug.rect` names the rect it annotates and they show only while that rect
is drawn - the one place a frame moves (the old gate, any rect on, drew the
strip for a rect that was off). Animations bind a shape field with the shape id
in `index.item` (0 = the shape of the animation's neon-target rect, nothing
written when that rect does not exist; a negative id refused at `Bind`), channel
keys are canonicalised to the real id so two routes to one shape share a
channel, and RESTORE writes back through the channel it captured. Field table:
`SHAPE_*` 50-58, `NEON_RECT_SHAPE_ID` 132, `DEBUG_SHAPE` 608, `DEBUG_RECT` 609,
`DROPLETS_FOLLOW_SHAPE` 707, `LENS_FLARE_FOLLOW_SHAPE` 816,
`SPOTLIGHT_CLIP_FOLLOWS_SHAPE` 902, `SPOTLIGHT_CLIP_SHAPE` 903, a `SHAPES`
collection (resizable and erasable through the generic calls, addressed by
`index.item`); 100-104, 121 and 122 are retired. The C ABI is still 89 exports.
Gates: ctest `neon-isolation` (`tools/check-neon-isolation.py`: every source
under `lib/src` and `lib/internal` outside an allow-list - the neon files,
`debug-renderer.cpp`, `config*`, `edge-lighting.cpp`, `lib/src/animation/` -
fails if it names neon config in code) and its `--self-test`;
`tests/shapes-test.cpp`; `neon-scale-check shapes` and a shape case in
`animation-target`; `presets diff --legacy-paths`, which maps the old rect
geometry and side paths onto `shapes[]` and requires the keys E1 added to hold
their defaults (frame hashes are never rewritten). Every existing frame is
byte-identical: sequence digests, the cover set at max 0, presets 133 cases at
0 differences through `--legacy-paths`, flare and spotlight digests against the
parent; 524 ctests pass. Review: one HIGH - a shrinking resize left references
dangling and a later grow reused the id and retargeted them (`61f61ac`: one
`BeforeResize` repoint shared with the erase). Medium, all fixed: a shape
binding with no neon-target rect fell back to the first shape instead of
writing nothing, and RESTORE re-resolved the key it wrote through
(`f2b3253`); the debug strip gate (`a95fdd6`); the isolation check scanned only
three name prefixes and its allow-list had unused entries (`7ded50b`, now every
source plus a self-test); the standalone tool build broke against a pre-E1
checkout (`8d0264b`, `tools/common/config-shapes.h` with a CMake probe and
`EL_TOOLS_PRE_SHAPES`); `--legacy-paths` first dropped the new keys unseen
(`daf7cf0`, now checked at their defaults); both demos still read the first
shape for the rect's geometry (`985e6f7`). Not bisectable: `c7540a1` is one
large commit, and `66303e3` alone does not enumerate the `SHAPES` collection.
Limits: no `Scene` rename; the C ABI still addresses only `rects[0]` of the
neon (shapes are addressed by item); a shape no rect names draws nothing in the
neon but is followed by other layers; and `neon-isolation` is a text scan, so it
catches a named type or member, not a value smuggled through a template.
This closes phase E; phase F is unscheduled.

**E2. Public and private headers.** `lib/include/edge-lighting/` holds the
public API only (effect, scene, fields, animation, modulator, renderer base
for custom layers, shared-buffer reader interface); everything else moves to
`lib/src/` or a `lib/internal/` include dir marked `PRIVATE`. glad becomes
`PRIVATE`; a custom renderer gets GL through its own loader. Done when a
host test that includes the public headers alongside `<OpenGL/gl3.h>`
compiles, and `nm` shows no glad symbols exported from either library (the
open glad leak from the 2026-11-08 review).

(Since 2026-12-25 there is one root: `lib/internal/` and the kit's are folded
into `lib/include/`, and GL-free is a rule by folder. See upgrade notes 26.)

Built (2026-12-19), `578cd76`..`968ade1`, with three owner decisions the
paragraph above did not have: the library ships NO glad at all (the host owns
and loads it); the concrete renderer headers are internal; no
`edge-lighting/` prefix (include names unchanged, only the roots moved). Roots:
`lib/include/` public and GL-free (plus `config/capacities.h`,
`buffer/shared-buffer-view.h`, `core/gl-context.h` moved from `gl/`),
`lib/gl-kit/include/` the opt-in `edge-lighting-gl-kit` (INTERFACE, headers
only, no glad of its own), `lib/internal/` reached through
`edge-lighting-internal` (tools and tests). The C dylib links
`-undefined dynamic_lookup` and an export list, so it exports exactly the 89
`el_*` (4508 before) and binds glad from the host process at load; the static
library defines no glad symbol. `config.h` stopped including `neon-tuning.h`
(the capacities are `EdgeLighting::` constants held to the shader macros by
static_asserts); `SharedBufferRegistry::Find` returns a GL-free
`SharedBufferView`; `GLStateScope` left `base-renderer.h`. Five ctests guard
it (`public-headers-host`, `public-headers-closure`, `gl-kit-host`,
`exports-dylib`, `exports-static`); the first two failed on the parent.
`neon-scale-check`'s standalone mode finds headers in all three roots and
still builds against a pre-E2 checkout. Every frame byte-identical (full gate
set, both reuse digests against the parent). Review fixes: the kit linked this
tree's glad (a second glad beside the host's) and the glm staging could fall
back to handing hosts `external/include` (968ade1). Not bisectable:
`578cd76`, `6725fdd` and `32d77cb` do not build, and `5baf425` does not build
its tests and tools. Limits: ELF and Windows are untested (the ELF export map
and `-rdynamic` need are written, not run), and a host renderer can no longer
produce a shared buffer.

**E3. A shader preprocessor.** A build-time custom command (a small Python or
CMake script) resolves `#include "x.glsl"` and the tuning headers in each
`.vert` / `.frag`, emits one generated header, and tracks per-file
dependencies, replacing `configure_file` and the `@NAME@` chunks. Done when
adding a shader is one file plus one line in a list, editing a shader does
not re-configure, and the generated sources are byte-identical to today's.

Built (2026-12-19), `62dac57`..`1849c49` (owner: E3 first, then E2, then E1;
a CMake script, so no Python joins the library build): `lib/shaders/shader-list.cmake`
is the one list of programs, and `lib/shaders/generate-shaders.cmake`, run with
`cmake -P` from an `add_custom_command`, resolves each program's
`#include "x"` lines (chunks under `lib/shaders/`, tuning headers under
`lib/include/`) into `generated/shaders.h`, same variables and namespace, so
no C++ file changed. All 24 strings were byte-identical to the configure-time
scheme's for both version lines (`330 core` built; `300 es` generated into
scratch, since a Linux build does not configure on the Mac); the comment sweep
after it changed comment lines only, and the cover set stayed at max 0. Under
Ninja the script writes a depfile of every file it read and rewrites the
header only when its text changed (the custom command is `restat`), so an
edit re-runs the script and recompiles only what moved, with no re-configure.
It fails the build, naming file and line, on a missing include, a cycle, a
malformed directive, a leftover `#include` or `@NAME@`, or the raw-string
terminator (ctest `shader-preprocessor`). Differences from the plan above: a
per-program define (`NEON_GLOW_COVER_BAKE`, `NEON_GLOW_COVER_FILL`) is a
plain `#define` line in that program's file rather than a list entry; a
non-Ninja generator falls back to a configure-time glob, so a NEW chunk needs
a re-configure there; an `@NAME@` inside a `//` comment is not refused (a
leftover of the comments the sweep then rewrote). `62dac57` alone does not
build (it already removes `shaders.h.in`); `68a3b3b` does.

### Phase F - only if more rects are needed (F9)

**F1. Batched neon.** *Built 2026-12-21 to 2026-12-23 as steps C1 to C6 of*
[`neon-batch-plan.md`](neon-batch-plan.md). What was proposed here: if `MAX_NEON_RECTS` must exceed 4, or
the multi-rect plan's D1 (screen between rects) shows the notch on the
target device: per-rect data in uniform blocks, one gather over every rect's
perimeter, one shading pass over the union of the rects' glow quads, the
combine and the per-rect buffers gone. A plan of its own when it is wanted;
it depends on D2 and D3.

## 6. Verification

Every step runs, before and after, on the same build type:

| gate | what it holds |
| ---- | ------------- |
| `ctest` (from A1) | the CPU logic, headless |
| `neon-scale-check check`, `partition`, `clock`, `shared-buffer`, `instances`, `animation-target`, `flare-reuse` | as documented in `tools/neon-scale-check/README.md` |
| `neon-scale-check sequence` (and `--isolate` on a failure) | every skip key against a renderer with all of them bypassed - the gate for phase D |
| `generate --set cover` + `diff --max 0` against the step's parent | byte-identical frames; a step that may move pixels says so and uses the plan's 2-level criterion instead |
| `capi-check` (brought back in B3) | the C ABI, linking only the shared library |
| `neon-scale-check host` (new in C1, extended in D4) and `context-loss` (D6) | sub-viewport, hostile host state; context loss |
| ctest `neon-isolation`, `neon-scale-check shapes`, `presets diff --legacy-paths` (E1) | no layer outside the neon and debug reads neon config; the layers following a shape; a post-E1 run held to a pre-E1 baseline |
| `python3 tools/check-doc-links.py` | after any doc move |

New gates this plan adds: `mirrors` (A3), `presets` (B5), the field-coverage
and C round-trip tests (B1, B3), the pause case in `clock` (C3), the
`host` mode with its sub-viewport and hostile-state cases, and `context-loss` (D6).

Not covered by any gate: the AMD 5300M and Tizen devices. Phase D steps
should be run there before they merge, as steps 3-5 of the multi-rect plan
were not.

## 7. Risks

- **Phase D moves skip keys, the code most likely to hide a stale frame.**
  The combine key bug (`4423f78`) was a key that looked complete and was not.
  Mitigation: one pass per commit, `sequence --isolate` per commit, and the
  remove-and-re-add style of case the shared-buffer gate gained, written for
  each pass before its key moves.
- **Generic C getters lose type safety at the boundary.** A field id with the
  wrong type call returns `EL_ERROR_INVALID_PARAMETER`; `el_field_info`
  exposes the type so a binding generator can make it typed again on the
  host side.
- **Channel composition changes what stacked animations do.** Today two
  animations on one field: last wins by attach order. With B5, `OVERRIDE`
  keeps that, but a preset that relied on reading another animation's output
  (none known) would change. The `presets` gate compares each preset alone;
  stacked presets need a case of their own.
- **Cost of the table.** Accessors through a table are indirect; the hot
  paths (`refreshActiveConfig`, the renderers' `OnConfigChanged`) must keep
  comparing structs directly, with the table used only at the edges
  (C ABI, UI, animation binding). Measure `refreshActiveConfig` under an
  animation before and after B2.
- **A long branch.** Land each phase on `main` as it completes rather than
  holding a redesign branch; phase A is mergeable on its own.

## 8. Open decisions

| # | decision | proposal |
| - | -------- | -------- |
| R1 | test framework | GoogleTest 1.15.2 vendored in `external/googletest/`, decided 2026-12-05 |
| R2 | field table source | hand-written C++ table first; a code generator only if the table and the structs drift in practice |
| R3 | C ABI shape | generic typed get / set by field id with index arguments (B3), not regenerated per-field functions |
| R4 | animation composition | per-channel `OVERRIDE` / `ADD` / `MULTIPLY`, declared by the animation |
| R5 | where the cross-fade lives | in the scene as data advanced by the clock (C3), not in the renderer |
| R6 | merge order with `feature/neon-multi-rect` | merge multi-rect steps 0-5 to `main` first; this plan starts from there |
| R7 | phase F | not scheduled; revisit when D1 of the multi-rect plan is measured on the device |

## 9. What this does to features that exist

None is removed. Visible changes, all intended:

- the colour cross-fade pauses with the clock (C3);
- every C ABI entry point except the lifecycle, animation, modulator and
  layer-order calls is replaced (B3);
- `Config` becomes `Scene`, geometry moves to shapes, segments and arcs
  become id-addressed lights (B6, E1);
- the library restores the host's GL state instead of requiring it (D4);
- a host can draw into a sub-viewport (C1) and survive a lost context (D6).
