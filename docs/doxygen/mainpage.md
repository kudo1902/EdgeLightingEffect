# Edge Lighting {#mainpage}

An OpenGL 3.3 Core / OpenGL ES 3.0 library that draws an animated neon glow
along the outline of rounded rectangles, with companion layers: rain
droplets, a lens flare, spotlights and debug overlays.

This reference is generated from the headers' comments. It documents what each
type and function promises. The documents under `docs/` explain how and why;
`docs/README.md` indexes them. Where a document and a header disagree, the
header wins.

## The headers

Every header is under `lib/include/`, by folder.

The host's API includes no GL header, so a host can include it beside its own:

- `core/`: the effect, and the GL context generation.
- `config/`: the configuration and its field table.
- `animation/`: modulators, animations and recipes.
- `renderer/`: the renderer base class, ids and registry.
- `buffer/`: the reader's side of a shared buffer.
- `util/`: logging, geometry and light ids.

The rest includes glad's header, so a host that includes it links its own glad:

- `gl/`: the GL kit (RAII wrappers and pipeline state).
- `renderer/<layer>/`: the five built-in layers, one folder each, and
  `renderer/lut/`. A host adds a layer by id and configures it through
  `Config`; these are documented because most of the reasoning lives on their
  private members (skip keys, caches, pass schedules).
- `buffer/shared-buffer.h` and `buffer/scaled-target.h`: the producer's side of
  a shared buffer.

## Where to start

- @ref EdgeLighting::EdgeLightingEffect "EdgeLightingEffect": owns the
  configuration, the clock, the animations and the renderers, and runs a
  frame (`Update`, then `Render`).
- @ref EdgeLighting::Config "Config": everything a host sets. Every leaf has a
  row in the field table (`config/config-fields.h`), which equality, the
  demo's panel, sanitising and animation bindings derive from.
- @ref EdgeLighting::FieldBoundAnimation "FieldBoundAnimation" and the recipes
  in `animation/animation-recipes.h`: animating any float of the config.
- @ref EdgeLighting::BaseRenderer "BaseRenderer": the contract every layer
  follows, including a host's own.
- @ref EdgeLighting::NeonRenderer "NeonRenderer": the neon layer. Its per-rect
  work is in @ref EdgeLighting::NeonInstance "NeonInstance", its state in
  @ref EdgeLighting::NeonRectState "NeonRectState", and its GL passes in
  @ref EdgeLighting::NeonPasses "NeonPasses".
