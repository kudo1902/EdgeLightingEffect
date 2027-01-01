# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

It holds the rules. The reasons, numbers and mechanisms behind them are in [`docs/guides/internals.md`](docs/guides/internals.md): **read the section a rule links to before changing the code it covers.** A new mechanism is written up there, with only its rule here; keep this file short, since it is read whole into every session.

## Project

OpenGL 3.3 Core renderer (GLSL ES 3.00 compatible) that draws an animated neon-style glow along the perimeter of rounded rectangles, plus companion layers: rain droplets, lens flare, spotlights, debug overlays. C++17, macOS arm64, CMake + GLFW + glad + glm, ImGui for the demo's UI. The C++ static library is the one product; the demo and tools drive it.

## Documents

[`docs/README.md`](docs/README.md) is the index: `guides/` (how it works today), `pages/` (HTML with diagrams), `design/` (built plans and studies, historical), `records/` (progress log, findings, audits), `images/`. A new document goes in the folder its purpose names and is linked from the index. Run `python3 tools/check-doc-links.py` after moving or renaming anything under `docs/`; it checks links, `#` anchors and `docs/...` paths across the whole tree, code comments included. When a document and a header disagree, the header under `lib/include/` wins.

| before you | read |
| ---------- | ---- |
| start anywhere | [`implementation.md`](docs/guides/implementation.md), then [`progress-log.md`](docs/records/progress-log.md) for where the work stands |
| change the C++ | the [`internals.md`](docs/guides/internals.md) section, [`cpp-design.html`](docs/pages/cpp-design.html) |
| change a neon shader | [`neon-renderer-reference.html`](docs/pages/neon-renderer-reference.html); [`neon-frag-notes.md`](docs/design/neon-frag-notes.md) for a block's measured history |
| touch the halo, bloom or filament | [`corner-crease-and-filament-nyquist.md`](docs/design/corner-crease-and-filament-nyquist.md), [`glow-inner-reach.md`](docs/design/glow-inner-reach.md) |
| touch an edge, cut or cutoff softness | [`glow-side-comparison.md`](docs/design/glow-side-comparison.md) |
| touch the scaled passes, ring or blit | [`neon-resolution-scale-plan.md`](docs/design/neon-resolution-scale-plan.md) |
| touch the glow coverage table | [`neon-glow-cover-resolution-plan.md`](docs/design/neon-glow-cover-resolution-plan.md) |
| touch how several rects combine | [`neon-batch-plan.md`](docs/design/neon-batch-plan.md) |
| re-add a program or variant | [`neon-shader-cleanup-plan.md`](docs/design/neon-shader-cleanup-plan.md) |
| touch the flare's ghost loop | [`lens-flare-perf-review.md`](docs/design/lens-flare-perf-review.md) |
| touch the spotlight | [`spotlight-renderer.md`](docs/guides/spotlight-renderer.md) |
| retune a constant | [`tuning-notes.md`](docs/design/tuning-notes.md), and [`source-notes.md`](docs/design/source-notes.md) for blocks with a `Notes:` line; new measurements go there, not in the source |
| look up a config field | [`config-reference.md`](docs/guides/config-reference.md), [`effect-reference.md`](docs/guides/effect-reference.md) |
| assume a behaviour is intended | [`review-findings.md`](docs/records/review-findings.md) |
| rename anything | [`naming-review.md`](docs/records/naming-review.md) and `AGENTS.md` |
| tell a host an upgrade is drop-in | [`upgrade-notes.md`](docs/guides/upgrade-notes.md) |

Comments in `lib/` keep the rule, the reason and what must change with it; history, measurements and finding ids stay in git and `docs/`. Item ids (I47, V25) are entries in `review-findings.md`; documents removed on 2026-10-20 are named in the index with the `git show` that recovers them.

## Build and test

```bash
cmake -S . -B build -G Ninja
cmake --build build
./build/demo/edge-lighting-demo
```

- The default is a **Release** build; pass `-DCMAKE_BUILD_TYPE=Debug` explicitly.
- For any change configure with `-DEDGE_LIGHTING_BUILD_TESTS=ON -DEDGE_LIGHTING_BUILD_TOOLS=ON -DEDGE_LIGHTING_WERROR=ON`. First-party code is warning-free under `-Wall -Wextra`; those flags never go on `external/`, ImGui, glad, googletest or stb.
- `ctest --test-dir build --output-on-failure` runs the CPU tests and the python gates. CPU tests need no GL context and must never call GL. A missing Python or clang is a configure error unless `-DEDGE_LIGHTING_ALLOW_SKIPPED_GATES=ON`; `doxygen-refs` exists only where Doxygen is installed. See [`tests/README.md`](tests/README.md).
- There are no `install()` rules, by the owner's decision: a host adds `lib/` or the root with `add_subdirectory`. What a host needs goes on the `edge-lighting` target as `PUBLIC`, never in a directory setting; the `host-project-*` tests hold it ([internals](docs/guides/internals.md#inside-a-hosts-build)). `lib/` also configures alone.
- Only macOS builds today; the Windows and Linux branches are unfinished scaffolding.
- `RES_DIR` is compiled into the demo. Image credits are in `res/CREDITS.md`.

**GL gates are not in ctest**: run them by hand with `build/tools/neon-scale-check/neon-scale-check MODE`. Each mode is described in [its README](tools/neon-scale-check/README.md), and what each can and cannot see in [internals](docs/guides/internals.md#the-tools-and-their-gates).

| after touching | run |
| -------------- | --- |
| `neon.frag`, `neon-blit.frag`, `quad.vert`, the pass schedule | `check` |
| ring or blit geometry, the full-res transform | `partition` |
| an input to an offscreen pass, a skip key, a `LazyBake`, a gate in `OnConfigChanged` | `sequence`, and `sequence --scripted`; `--isolate` names the skip behind a failure |
| a halo / bloom term, `GlowBoundTerms`, the corner skip, the coverage read, the perimeter walk | `mirrors` |
| `NeonRenderer`'s dispatch or anything rects share | `instances`, `render-passes` |
| the summed glow, its masks, the crossing tiles | `batch-reference` |
| the shared buffer | `shared-buffer` |
| the clock, a phase, the colour fade | `clock` |
| a uniform or uniform block | `uniforms` |
| fixed-function state, a `gl_FragCoord` reader | `host`, `state-calls` |
| a GL wrapper or an "already built" flag | `context-loss` |
| an animation, `Config::GetNeonRect` | `animation-target`, `presets` |
| shapes | `shapes` |
| how a shader or `BakeRing` places an arc, a segment or a colour stop | `wrap` |
| the spotlight's or flare's scaled path | `spotlight-reuse`, `flare-reuse`, their `--digest` diffed against the build before |
| pixels, on purpose | `generate DIR --set cover` before and after, then `diff A B` |

- A new skip gets a `NeonBypass` bit, or `sequence` cannot see it. A renamed symbol must break the tool's build, never drop a mode.
- Measure a change that saves work on unchanged frames in `time --mode still` **and** the animated modes. `--gpu` / `--passes` are ratios only: the AMD 5300M's timer queries read about 3.85x wall clock.
- Presets hash frames, so regenerate them with the baseline's build type. Run one gate at a time.
- After a change to how the neon looks, rerun `neon-guide-figures` and diff `docs/images/neon-onboarding/`.

## Shaders

[Internals](docs/guides/internals.md#shaders). Embedded at build time from `lib/shaders/<layer>/`, the folder names `lib/include/renderer/` uses; `quad.vert`, which every layer draws with, is at the top.

- **Adding a shader is one file in its layer's folder and one line** in `lib/shaders/shader-list.cmake`. The constant is `ShaderSource::<FILE_NAME>_SRC`, folder dropped, so file names are unique.
- `#include "path"` alone on a line is resolved from `lib/shaders/` then `lib/include/`, never relative to the file. Code two shaders need goes in a `.glsl` chunk, never copied; a chunk declares its own `precision`. A define a program needs is a `#define` line above the include.
- Constants shared with C++ live in the four `*-tuning.h` headers as plain `#define`s: no `f` suffix, no `constexpr`.
- **Never declare a bare uniform array** (`uniform vec4 uFoo[N]`): the restricted GL targets refuse it and desktop GL does not tell you. Per-index data goes in a `layout(std140)` block through `UniformBuffer`, on its own binding point. No sampler arrays either.
- Sample through `sampler2D` only: the generator sets its precision on GLSL ES, for every program, and no other sampler type's.
- ASCII only. No absolute-time uniform. Keep `invariant gl_Position` in `quad.vert`: the blit and the ring tile the frame by it.
- Size an edge's ramp from `sdRoundBoxFwidth`, never `fwidth(d)`, which reads 2 on a sharp corner's pixel.
- Write a falling ramp as `1.0 - smoothstep(lo, hi, x)`, never `smoothstep(hi, lo, x)`: reversed or equal edges are undefined, as is `pow` of a negative.
- Avoid float textures where RGBA8 does: LUTs are RGBA8 for edge devices, and a half-float target has an 8-bit fallback or a path without it.

## The effect

[One frame and time](docs/guides/internals.md#one-frame-and-who-owns-time), [ownership](docs/guides/internals.md#ownership-re-entry-and-the-renderer-contract), [shared buffers](docs/guides/internals.md#shared-buffers), [layer order](docs/guides/internals.md#layer-order-and-the-renderer-registry).

`EdgeLightingEffect` owns a base `Config` (what `SetConfig` writes), an active one (base plus animations, what renderers see), a `Clock`, an `AnimationManager` and the renderers. `Update(dt)` ticks the clock, advances animations, rebuilds the active config and calls `OnConfigChanged` only when it changed. `Render` runs **every** layer's `RenderOffscreen`, then every layer's `Render`.

**Time**
- Anything that changes a pixel reads `clockTime` (a `double`), never a frame step. `wallDeltaTime` has one reader, the coverage table's idle release.
- A shader gets a bounded phase, never a time. Drive it with a `PhaseAccumulator`, which integrates the rate; never `time * rate`, which jumps when the rate moves. Advance it in `Update` every frame.
- The colour cross-fade is data (`NeonRectConfig::colorTransition`), stamped by the effect and evaluated by the pure `EvaluateRing`. It lives only in the active config; `SetConfig` strips it.

**Config safety**
- `SetConfig` sanitises: NaN becomes the default, out-of-range values are clamped, dangling shape references become 0. The per-frame pass replaces only non-finite values, because recipes overshoot a range by rounding, and floors a shape's width and height at 0. One NaN would defeat every skip.

**The renderer contract**
- Settings arrive only through `OnConfigChanged`; a renderer keeps its own copy.
- `RenderOffscreen` draws only offscreen and ends on the target it was given with `RestoreTarget(ctx)`: never `BindDefault()`, never a query of GL, never framebuffer 0. All offscreen work belongs there, since a target switch in `Render` costs a tiler a reload. `Render` runs it itself when it was not called for that viewport.
- The caller may hand the effect a sub-rectangle. A shader that reads `gl_FragCoord` on the **caller's** target subtracts `uViewportOrigin` and gets a case in `host`; one drawing its own buffer does not. Offscreen caches are keyed by size, never origin.
- Every layer writes a coverage alpha, not 0: an embedded compositor blends the surface by alpha.
- A renderer belongs to one effect. While renderers are being called, structural calls (`AddRenderer`, `SetConfig`, `Render`, the order and context calls) are refused; attaching animations is allowed.
- An effect belongs to one thread, the GL one from `Initialize` on, and nothing in it is locked. A config from another thread goes through `PendingConfig`, never a lock in the effect ([threads](docs/guides/internals.md#threads)).
- No constructor touches GL, nor do `OnConfigChanged` and `Update` before `Initialize`: a host may register, configure and tick an effect before glad is loaded.

**Shared buffers.** A reader calls `GetSharedBufferRegistry()->Find(id)` in its `Render` every frame and samples while `IsReady()`, at `gl_FragCoord.xy / GetViewport()`. Only a built-in produces one.

**Adding a built-in layer** ([steps](docs/guides/internals.md#adding-a-renderer)): subclass `BaseRenderer`, a `RendererLayer` bit below 30, one line in `builtin-renderers.cpp` in stacking order, its source in `lib/CMakeLists.txt`, a sub-config with field descriptors. Nothing under `core/` changes: it may not name a concrete renderer (`core-renderer-free`). The built-ins are a hand-written table because a linker drops static registrars. A host's own renderer registers once per process and needs no library file.

## The neon

`NeonRenderer` is a thin layer over one `NeonInstance` per rect, up to `MAX_NEON_RECTS` (16), and one `NeonPrograms`. A rect's state is `NeonRectState`; the CPU inputs are free functions in `NeonInputs` and every GL pass is one in `NeonPasses` ([split](docs/guides/internals.md#how-it-is-split-layer-programs-one-state-per-rect)).

Passes, offscreen first: emission table (0), coverage table (0b, 0s, 0f), gather (1a), shading (1b) or its field (1f, 1c), the ring's field (1r), then on the caller's target the fill (2a), the blit (2b) and the edge ring (2c, or 2r from its field).

**Several rects**
- `NeonConfig` is `{enable, resolutionScale, rects}`. An **empty** `rects` is legal and draws no neon; every consumer must survive it.
- Each instance sees only its own rect plus `NeonLayerInputs`, so a change to one clears nothing of another. Global GL state (uniform-block bindings, texture units) is rebound by each instance. Never decide a rect's schedule from whether a **shared** program already exists.
- One rect drawing is byte-identical to the single path. The backmost four drawing rects' glows add before one tone map; later ones composite over, so a fifth rect never changes the first four. A mask is the chance its rect is there, and a pixel gets the expected colour: do not replace that with weighted shares, which drew dark outlines ([summed glow](docs/guides/internals.md#overlapping-rects-the-summed-glow)).
- Only the backmost **enabled** rect may use `OpaqueMode::ALL`.

**Resolution scale** ([one path](docs/guides/internals.md#one-path-at-every-resolution-scale))
- There is one path at every scale, 1.0 included. Pixel uniforms are multiplied by the scale, and the shader converts the tuning header's full-res px constants with `uResolutionScale`.
- Who applies the cut and cutoffs is `uBlitOwnsCut`, **not** `uResolutionScale < 1.0`. The opaque fill is always full-res on the caller's framebuffer.
- The blit and the ring must tile the frame exactly: same floats (`PushAnnulus`), same full-res transform built once in `Render`. The blit may be empty; do not add a fallback.
- `mPrograms.shade` and `mPrograms.ring` compile the same source on purpose: one program drawing two targets in two blend states a frame was up to 624x slower on the AMD driver. Do not merge them ([ring](docs/guides/internals.md#the-decoupled-gather-and-the-edge-ring)).
- The gather runs alone on a coarse grid (`GATHER_MAX_SCALE` caps it), with no culls, because others read its texels. Its encoding and `neon.frag`'s decoding change together.

**Skips and caches** ([still frames](docs/guides/internals.md#what-a-still-frame-skips))
- An input added to a pass joins that pass's `make*Key`; a shading uniform joins `NeonShadeUniforms`, which both keys and uploads it. The coverage table's key is its dirty-piece masks: a new input joins the gate in `OnConfigChanged`.
- Emission table: a pure function of `(sample, uHuePhase, config)` goes in the pre-pass, anything reading `vPos` stays out. Its slices live in one atlas, two rows a rect ([pre-pass](docs/guides/internals.md#the-emission-pre-pass)).
- The field bake makes no culls; the composite does ([field](docs/guides/internals.md#the-glow-field-a-rotating-hue-or-a-moving-intensity)). The factorisation `tonemap(col * Fa + segColHue * Fs)` is an invariant of `neonShade`: a term that reads the hues non-linearly, reads time or multiplies after the tone map means extending `fieldBake` and both composites, or narrowing `IsFieldEligible` / `IsRingFieldEligible`.
- The fields read the gradient ring's alpha, never its colour, so an opaque ring's new colours keep them. `RingMotion` tells the schedule; a bake that starts to read a ring colour must end that ([field](docs/guides/internals.md#the-glow-field-a-rotating-hue-or-a-moving-intensity)).
- The ring field's layout, per-strip projections and lookup change together, and its mask is `neon.frag`'s cut and cutoffs term for term ([ring field](docs/guides/internals.md#the-edge-rings-field)).
- A field's first frame must build, bake **and** shade directly, or the driver stalls on the frame that first draws it.

**CPU mirrors of the shader.** Change one side and the other follows:
- the halo / bloom terms: `GlowBoundTerms`, `GetGlowInnerReach`, `GetCornerSkip`. The bloom's end fade must stay a position-only factor of at most 1 ([interior hole](docs/guides/internals.md#the-glow-quads-interior-hole));
- readers of the perimeter position: `IsPerimeterUnread`, at least as strict ([lit ring](docs/guides/internals.md#the-uniformly-lit-ring));
- the coverage table: the forward and inverse maps in `neon-pieces.glsl`, `GetGlowCoverPieceSpans`, `GLOW_COVER_BELL_REACH`, `IsGlowCoverUnread` ([coverage](docs/guides/internals.md#the-glow-coverage-table)). Its layout and split are read from where they were stored with the table, never from the config.

**In the shader**
- What `filamentLit` gates is read by the filament only; a new reader moves out of the gate. It holds in every pass, because the shared buffer must contain the line ([filament](docs/guides/internals.md#the-filament)).
- Keep the loops over pieces, and the bake's integrals, at one call site with a data-driven bound, so the compiler does not unroll them.
- The dither goes only into writes to the caller's framebuffer: never an offscreen buffer, never alpha, never with time ([dither](docs/guides/internals.md#the-output-dither)).

**Shared buffer.** Pass 1b's reduced buffer is `SharedBufferId::NEON`: glow and filament, tone-mapped, undithered, with no fill, cut or cutoffs. With several rects it is all of them ([contract](docs/guides/internals.md#the-reduced-buffer-is-the-shared-buffer)). A rect's window is snapped to `REGION_ORIGIN_SNAP` texels because the GPU's interpolation is not shift invariant.

**Lifecycle.** Programs are built on first use, except emission's. A failure is logged once, recorded and never retried. Gate rebuilds on `mInitialized`, never on a program's `IsValid()`.

**Per-rect uniforms** of the gather, the shading, the ring and the field bake sit in `RectBlock`, whose C++ twin is `NeonRectData`: add a member to both, in the same place. A value that belongs to the pass (`uMVP`, `uResolutionScale`, `uBlitOwnsCut`, `uLinearOut`) stays plain ([block](docs/guides/internals.md#the-per-rect-uniform-block)).

## The other layers

There are no forked renderers: a layer's look changes in one place.

- **Droplets** ([internals](docs/guides/internals.md#droplets)). A band of four strips that must not overlap: it blends premultiplied. The band's margin is one constant shared with the shader's discard. Keep the height-field gradient gated on `c.x > 0`.
- **Lens flare** ([internals](docs/guides/internals.md#lens-flare)). Per-ghost values are baked on the CPU into `GhostBlock`. The three ghost terms are gated on discs derived in `drawFlare` from `lens-flare-tuning.h`: change a term and its radius together. No derivative inside `circle()`. A new `LensFlareConfig` field joins `AppendLensFlareConfig`, any other input `makeFlareKey`.
- **Spotlight** ([internals](docs/guides/internals.md#spotlight)). Not a perimeter effect: lamps are in app coordinates, origin top-left, +y down. It **screens**, colour and alpha; do not move the shoulder onto the sum. The strips are solved from the shader's falloff, so change the terms, `spotlight-strips.cpp` and its test together; `SPOT_NEAR_FADE` and `SPOT_STRIP_SEGMENTS` are load bearing. An enabled clipped lamp pins the scale to 1.0. The scale defaults to 1.0 because the blit usually costs more than it saves. Below 1.0 the dither moves to the blit.
- **Debug** ([internals](docs/guides/internals.md#debug)). Last in the stack, always full-res, and the only other layer allowed to read neon config.

## Config, shapes and lights

- **Shapes own geometry** ([internals](docs/guides/internals.md#shapes-own-geometry)). A rect names its shape by `shapeId`; the droplets, flare, debug box and, opt in, the spotlight clip name theirs. Resolve only through `Config::ResolveShape` / `GetShapeOf`: 0 or an unknown id is the first shape. No layer but the neon and debug may name neon config (`neon-isolation`).
- A disabled shape hides every follower, except a spotlight clip: a lamp must never be suddenly lit everywhere.
- **Ids are identity** for shapes, arcs and segments ([lights](docs/guides/internals.md#lights-carry-ids)). Address a light by id, not slot, and never keep an id after its light is erased: ids are reused.
- **A new config leaf** needs its `FieldDescriptor` in `config-fields.cpp` and a `FieldId`; a struct or vector member also needs a `FieldChild` row. Equality, sanitising, animation binding and the demo's panel all derive from that table, and `config-fields-completeness` fails until it is there ([equality](docs/guides/internals.md#equality-comes-from-the-field-table)). `FieldId` numbers are append-only and never reused.

## Animation

[Internals](docs/guides/internals.md#animation). A `Modulator` is a pure `time -> float`; an `Animation` owns modulators and play state and writes into a config; the `AnimationManager` applies them in attach order. The ready-made ones are functions in `animation-recipes.h` that return a `FieldBoundAnimation`.

- Bind through `Bind(FieldId, FieldIndex, component, modulator, ComposeMode)`. `OVERRIDE` applies in attach order; `ADD` and `MULTIPLY` are summed and multiplied per channel at the end, so order cannot matter.
- An animation belongs to one manager, so to one effect: `Attach` refuses a second, which would advance it twice a frame.
- Take the rect from `GetNeonTarget()`, never rect 0, and do nothing when it is null. Arcs and segments are bound by id; `RequireLight` appends one, `RequireElements` grows stops and lamps.
- Under the manager the target is rebuilt from the base each frame, so a stopped `RESTORE` writes nothing. With no composer the target persists, and the stop restores once.
- Time is a `double`. A duration of 0 is refused where a recipe's rebuild hook would divide by it. An `AnimationGroup` refuses its own speed, mode, end action and duration: set them on the children.
- A modulator or an animation that holds others overrides `Reaches`, or `Sequence::Append` and `AnimationGroup::Add` cannot refuse a cycle, which would hang or overflow the stack.

## Host surface

C++ only ([internals](docs/guides/internals.md#the-host-surface)). The C ABI was removed on 2026-12-20; do not add an `extern "C"` surface back without the owner. `e366b58` is the last commit that has it.

## The GL kit

`lib/include/gl/`: move-only RAII wrappers. Never call `glGen*` / `glDelete*` in renderer code ([wrappers](docs/guides/internals.md#wrappers-and-render-targets)).

- **Headers** ([internals](docs/guides/internals.md#headers-and-glad)). One root, `lib/include/`; `lib/src/` holds definitions only. `core/`, `config/`, `animation/`, `util/`, `renderer/`'s own headers and `buffer/`'s view and registry stay GL-free, since a host includes them beside its own GL. A header that needs GL goes in `gl/` or a layer's folder. The library ships no glad: the host links its own. Split a header only when some file then includes less, and name only the headers a source uses.
- **State** ([internals](docs/guides/internals.md#pipeline-state)). A draw applies its whole `PipelineState` through the frame's `GLState`; never a raw state call, which leaves the cache wrong. Rely on nothing another pass or the host left. Composites onto the caller go through `GLState::OnCaller` for the host's scissor. Take the cache with `EnterGLState(ctx)`.
- **Host leftovers** ([internals](docs/guides/internals.md#what-a-host-leaves-bound)). Bind a texture for sampling through its wrapper, which also unbinds the unit's sampler object. Every upload, texture allocation and readback goes inside a `PixelStoreScope`.
- **Versions** ([internals](docs/guides/internals.md#versions)). A resource a pass reads carries a `Stamp`, moved whenever its contents may have changed. Name a resource in a key by stamp, never by address.
- **Pass keys** ([internals](docs/guides/internals.md#pass-keys)). A `PassKey` holds every input, compared byte for byte and never hashed.
- **Scaled buffers** ([internals](docs/guides/internals.md#scaledtarget)). Use `ScaledTarget` with `DefaultFormats()`, never a format list of its own. A pass writes undithered only while `HoldsSubLevels()`: noise in a buffer read back filtered turns to blotches.
- **Per-frame uploads** never write storage the last frame may still read: vertices through `SetVertexData`, a LUT through `BaseLUT::Upload`. `glBufferSubData` and `glTexSubImage2D` into it wait for the GPU.
- **Uniforms** ([internals](docs/guides/internals.md#uniform-handles)). Resolve each once, at link, into a typed `Uniform<T>`. A name the compiler removed is a silent null handle, and so is a typo, which is why `uniforms` exists.
- **Context loss** ([internals](docs/guides/internals.md#context-loss)). No GL call may reach a name from the old context. A wrapper holds its names as `GLName`; a flag that means "already built" is reset in the renderer's `OnContextLost`.
- **Reading pixels**: `gl/capture-util.h`, never `glReadPixels` on the window's framebuffer.

## Logging

`util/log-util.h` ([internals](docs/guides/internals.md#logging-and-errors)). Release compiles `LOG_D` out, arguments included. A refusal logs with `LOG_E`, which also sets `GetLastError()`; log a repeating condition once, never every frame. The tools parse `][WARN]` and `][ERROR]` from `std::cout`, so keep both. A sink must not block or outlive its `userData`.

## The demo

The panel walks the field table, so a new field needs no demo change; only compound tools are hand-written ([internals](docs/guides/internals.md#the-demo)).

## Conventions

Naming and formatting are defined in `AGENTS.md` and enforced by hand - there is no formatter config. Key points:

- Files: `kebab-case.{h,cpp}`. Namespaces, classes, structs, enums, public methods, event callbacks: `PascalCase` (callbacks prefixed with `On`). Private methods, locals, parameters: `camelCase`. Enum values and constants: `ALL_CAPS_WITH_UNDERSCORES`.
- Variables: members `mFoo`, globals `gFoo`. Header guards `_NAME_OF_FILE_H_`.
- Structs/enums always get a `typedef` self-alias: `typedef struct Config { ... } Config;`, `typedef enum class Winding { ... } Winding;`.
- Always brace single-statement bodies, including every `case` body inside a `switch`. See `AGENTS.md` for the canonical examples.
- Doxygen: a `@ref` must resolve ([rules](docs/doxygen/README.md)).
- Never use the em-dash character (Unicode U+2014); use a plain hyphen `-` instead (comments, doc comments, log strings, Markdown). Keep shader sources ASCII-only.
