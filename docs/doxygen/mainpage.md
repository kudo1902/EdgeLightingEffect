# Edge Lighting {#mainpage}

An OpenGL 3.3 Core / OpenGL ES 3.0 library that draws an animated neon glow
along the outline of rounded rectangles, with companion layers: rain
droplets, a lens flare, spotlights and debug overlays.

This reference is generated from the headers' comments. It documents what each
type and function promises. The documents under `docs/` explain how and why;
`docs/README.md` indexes them. Where a document and a header disagree, the
header wins.

## Two header roots

- **`lib/include/`** is the host's API, by folder:
  - `core/`: the effect, and the GL context generation.
  - `config/`: the configuration and its field table.
  - `animation/`: modulators, animations and recipes.
  - `renderer/`: the renderer base class, ids and registry.
  - `buffer/`: the reader's side of a shared buffer.
  - `util/`: logging, geometry and light ids.
  - `gl/`: the GL kit (RAII wrappers and pipeline state), the one public
    folder that includes glad's header.
- **`lib/internal/`** is the library's own: the five renderers, their tuning
  headers, the LUTs, `SharedBuffer` and `ScaledTarget`. Only in-tree tools and
  tests reach it; it is documented here because most of the reasoning lives
  on its private members (skip keys, caches, pass schedules).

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
