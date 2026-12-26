# Phase D plan - the render kit (findings F2, F4, F10; steps D1-D6)

Status: **D1 to D6 built, 2026-12-15 to 2026-12-19**, each with a note where it differs.

Source: docs/design/architecture-redesign-plan.md:684-735 (Phase D), findings F2/F4/F10 at :58, :60, :66.
Repo: feature/neon-multi-rect, 5c06fc3 (A-C built). Written 2026-12-14; the owner's decisions are in section 7.
Paths are under `lib/` unless they start with tools/ or tests/.

**Baselines (supersedes step 0 and decision 12 below):** the Release-build baselines in
`cmake-build-release/gate-baselines/` were recorded at 9d2ab10, after C1-C3; C4 changed no drawing
code, and at 5c06fc3 the cover set (306 frames, `--max 0`) and the presets (133 cases) are identical
to them. They stand for Phase D; nothing is re-recorded.
Abbreviations: NI = src/renderer/neon/neon-instance.cpp, NIH = include/renderer/neon-instance.h, NR = src/renderer/neon/neon-renderer.cpp.

## 0. Where the plan text is stale against the code

1. D1 says "UniformBuffer and BaseLUT already count uploads that changed their bytes". Only UniformBuffer does
   (include/gl/uniform-buffer.h:76-84, skips on memcmp of mCache). BaseLUT::Upload (include/renderer/base-lut.h:162)
   bumps on EVERY call; the "only when bytes changed" filter lives in the callers (GradientRingLUT::Show quantised
   bytes, SpanAtlasLUT dirty check at span-atlas-lut.h:146-158). The accessor is named GetUploadCount, not GetVersion;
   the only GetVersion is SharedBuffer's (include/buffer/shared-buffer.h:86), which also has a process-unique GetId (:96).
2. D2 lists five passes. It omits the two LazyBakes (NIH:1005, Decide at NI:1336) and the ring-field layout, which are
   the two schedules that are NOT pure keys (a settle-then-bake policy and an intensity gain I/I0). They must stay a
   policy on top of a key; see 2.D2. It also says "applyConfig no longer clears any reuse flag" but applyConfig does
   four kinds of reuse invalidation: mOffscreen.reusable=false (NI:1033), the two LazyBake::Invalidate (NI:1041-1042),
   the dirty-piece masks (NI:1175-1176, plus ensureGlowCoverBuffer NI:1474-1510), and every REBUILD gate (NI:1061).
3. D2 "NeonBypass bits map to ignore this pass's key": 5 of the 13 bits are not keys at all (GLOW_HOLE, CORNER_SKIP,
   PERIMETER_UNREAD, GLOW_COVER_UNREAD are CPU predicates, NI:1720/1725/2200/2246; CLEAR is a SharedBuffer clear window,
   NI:2596/2627, NR:198; REBUILD is OnConfigChanged's rebuild gating, NI:1008/1061). Only EMISSION, GLOW_COVER, OFFSCREEN,
   GATHER, GLOW_FIELD, RING_FIELD, COMBINE are skip keys (7 bits), plus the flare's own bool (lens-flare-renderer.cpp:307).
4. D3 says "their (flare and spotlight) reuse already matches the model - FlareInputs". Only the flare has reuse
   (lens-flare-renderer.h:96-120, check at lens-flare-renderer.cpp:306-320). The spotlight redraws its scaled buffer on
   every frame (spotlight-renderer.cpp:733-775 has no inputs cache). Giving it one is a NEW optimisation, not a refactor.
   D3 also says the neon is "over SharedBuffer, which already has tiers": true, but its Format struct
   (shared-buffer.h:58-63) lacks the flare/spotlight's `holdsSubLevels`, and the neon has THREE other tier walks
   (EMISSION_FORMATS NI:~150, GATHER_FORMATS NI:158, GLOW_COVER_FORMATS NI:~1461) through ResizeInBestFormat (NI:205),
   so "SCALED_FORMATS exists once" is really four tier lists, three walkers (flare :548, spotlight :917, NI:205 + SharedBuffer::BeginWrite).
5. D4 says the host's alpha mask "zeroes the emission pass": true, but the glow-cover bake already reads and restores the
   host mask (NI:2430 glGetBooleanv, :2495 restore) and the clear path asks glIsEnabled(STENCIL/DEPTH) (NI:55-57,
   ClearClipsLikeDraw). So there is a partial, ad hoc host-state read today; D4 replaces it. The guards NoCullScope and
   CompositeStateScope (include/util/gl-utils.h:274, :349) exist and are used by nothing.
6. D5 says "resolves each uniform once, after link". ShaderProgram already caches name->location (shader-program.h:473-484,
   a string_view hash lookup per call, I81) AND last-value per location in six unordered_maps (:517-522). What D5 buys is not
   fewer glGetUniformLocation calls but (a) no hash lookup per set, (b) typed handles, (c) null-handle semantics replacing
   the "uniform not found" LOG_E at :482 and the CutReads exception (NI:287-326), (d) the substrate for D2's UniformSet.
7. D6 says programs and buffers "rebuild on the next frame through the existing lazy Ensure* paths". Only the NEON is lazy
   (neon-programs.cpp:11-186). Droplets (:85), debug (:61), flare (:254), spotlight (:692) build programs in Initialize and
   would need a restore path. And "nothing for context loss" is exact: grep for context lost / ReleaseGL finds nothing in
   lib/. Every wrapper destructor calls glDelete* (framebuffer.h:455-462, texture.h:17, uniform-buffer.h:34, vertex-array.h:32-37,
   shader-program.h:77), which on a NEW context deletes whatever unrelated object carries the stale name.
8. F10 "uniforms set by string name": counted sites below (not per-frame counts).

## 1. Current state, by mechanism (file:line)

### 1.1 Skip keys, reuse flags and the NeonBypass bit each maps to

| mechanism | key / flag | where decided | where cleared / invalidated | bypass bit |
| --- | --- | --- | --- | --- |
| P0 emission table | EmissionInputs {numSamples, 3 LUT upload counts, 2 block upload counts} NIH:796 + hue phase (float, exact) | getEmissionInputs NI:2103, isEmissionTableStale NI:2118, used NI:623-624 | recorded by renderEmissionPass NI:2326-2330 (also ++version) | EMISSION |
| P0b glow cover table | dirtyArcPieces / dirtySegmentPieces masks (NIH:1225-1226); glowCoverUnread (NI:2244) | glowCoverStale NI:636-638 | set in applyConfig NI:1175-1176 and ensureGlowCoverBuffer NI:1474-1510 (re-alloc, layout, seg mode), cleared NI:2500-2501 | GLOW_COVER (NI:627) and GLOW_COVER_UNREAD (shortcut) |
| P1a gather | GatherInputs {emissionVersion, sampleUploads, numSamples, scale, rectSize, cornerRadius, attachments, viewport, center} NIH:881 + AnnulusCovers(bounds) | getGatherInputs NI:2139, check NI:763-766, recorded NI:780 (GatherCache NIH:~935) | none by applyConfig (self-keyed) | GATHER |
| P1b / 1c pass | mOffscreen.reusable (+ layout, viewport) | reuseOffscreen NI:661-663 | cleared NI:1033 on ANY config.neon/geometry change (wide on purpose), set NI:856 (`glowReady && !field.use`) | OFFSCREEN |
| field (P1f/P1c) | LazyBake mGlowField.schedule: current/settled/unavailable, viewport, gradientUploads, intensity I0 | Decide NI:1336, used NI:673-680 | Invalidate NI:1041-1042 (not for OnlyIntensityMoved), Decide itself on viewport/gradient change NI:1342-1345 | GLOW_FIELD (NI:673) |
| ring field (P1r/P2r) | LazyBake mRingField.schedule + RingFieldLayout | NI:687-703 | same | RING_FIELD (NI:688) |
| combine | CombineKey {(SharedBuffer id, version)[], viewport} neon-renderer.h:172 | NR:163-172, recorded NR:235-237 | mCombineKeyValid=false NR:139,151,175 | COMBINE (NR:171) |
| flare buffer | FlareInputs {LensFlareConfig, target, sunPos, rotationTurns, ghostUploads, dither} lens-flare-renderer.h:96 | lens-flare-renderer.cpp:306-307 | mScaledCache reset :520 (release) and :318 (while redrawing) | bool SetBypass (:307) |
| spotlight buffer | none: redraws every frame | spotlight-renderer.cpp:733-775 | - | - |
| shared buffer clear | SharedBuffer window / mDirty | shared-buffer.cpp:20-95 | ForgetContents (h:~140) | CLEAR (NI:2596,2627; NR:198) |
| shortcuts | GetGlowInnerReach, GetCornerSkip, IsPerimeterUnread, IsGlowCoverUnread | NI:1720,1725,2200,2246 | - | GLOW_HOLE/CORNER_SKIP/PERIMETER_UNREAD/GLOW_COVER_UNREAD (not in ALL) |
| rebuild gates | per-field gates in applyConfig | NI:1061 `rebuildAll` | - | REBUILD |

Observation: GatherInputs.emissionVersion and CombineKey (id,version) are already PassKeys in miniature: a tuple of producer
versions plus plain values. EmissionInputs does the same with upload counts. The three differ only in spelling.
The two that are NOT of that form: mOffscreen.reusable (a flag cleared by a wide config change instead of a key; also carries
"exact" semantics: it is false after a field composite, NI:856) and the dirty masks (a PARTIAL-rebake rule, kept).

### 1.2 GL state calls in renderers (blend / mask / enable), file:line
- neon: glDisable(GL_BLEND) NI:715,722,777,812,834; glEnable+glBlendFunc NI:882-883, 917-922, 929-930, 971-972;
  NR:77-78, 209-210, 232 (combine pass); glColorMask NI:2430 (query), 2452, 2470, 2487, 2495 (restore); scissor save/set/restore
  NI:2860-2924 (windowed clear in the fill pass); ClearClipsLikeDraw NI:55 (stencil/depth query).
- flare: lens-flare-renderer.cpp:312-313, 367-368, 380-381, 426-427, 458-459.
- spotlight: spotlight-renderer.cpp:247-248 (UseScreenBlend, glBlendFuncSeparate), 776, 847.
- droplets: droplets-renderer.cpp:149-150, 180. debug: debug-renderer.cpp:181-208.
- wrappers: framebuffer.h:360-368 (clear scissor save/restore), NoScissorScope (gl-utils.h:200-221, taken per offscreen pass).
- The contract that every phase LEAVES blend enabled with (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) (e.g. NI:882-883, 971-972).
- Never set anywhere: cull, depth, stencil, colour mask (except P0b's), blend equation, polygon mode, FRAMEBUFFER_SRGB.
- Never restored: the host's blend state (left enabled, SRC_ALPHA), glUseProgram(0) via Unuse, VAO/texture bindings.

### 1.3 SetUniform-by-string sites in frame paths (source sites; per-frame is lower, passes skip)
neon-instance.cpp 108 (uploadShapeUniforms 3, uploadNeonUniforms ~22 at NI:2177-2243, glow cover bake ~25 at NI:2400s,
fill ~11 at NI:2900s, blit/ring ~22 at NI:3000s), lens-flare 21, droplets 13, debug 12, spotlight 7 (+ per-lamp vertex
attributes), neon-renderer 3 (combine). About 165 sites. The CutReads exception: NI:287-326 (enum), consumers NI:2192
(shade/ring: ALL, field bake: NONE), :2651 (field composite: CULL), :3083 (ring field composite: ALL).
Per frame a still frame sets none (passes skipped); a hue frame ~60-100 hash lookups; each costs one string_view hash
plus one unordered_map<GLint,T> find (the value cache) - on the order of 50-100 ns, so ~10 us/frame worst case: D5 is a
correctness / structure step, not a CPU win.

### 1.4 Scaled buffers (F4)
- Neon: SharedBuffer mScaled, SCALED_FORMATS NI:179 {RGBA16F, RGBA8}, MakeSharedBuffer NI:345; BeginWrite windowed clear, origin/grid
  (shared-buffer.cpp:20-95); sized floor(viewport*scale) via GetViewportRegion; never dithered into the buffer; dither
  in neon-blit / ring (neonDither, neon-grade.glsl:34-50, uses gl_FragCoord - uViewportOrigin).
- Flare: Framebuffer mScaledBuffer, SCALED_FORMATS lens-flare-renderer.cpp:69 (with holdsSubLevels), walker :548, size
  GetFlareTargetSize :120 (floor, max 1), whole ClearBuffer, FlareInputs reuse, buffer undithered when 16F (inputs.dither),
  lens-flare-blit.frag dithers by uv*uViewportSize (no viewport origin: odd-origin tolerance in host.cpp).
- Spotlight: Framebuffer mScaledBuffer, SCALED_FORMATS spotlight-renderer.cpp:82, walker :917, no reuse, dither moved to
  spotlight-blit.frag (V27), vPos-based position for speed (AMD 1.29x); scale pinned to 1.0 while any lamp is clipped
  (HasClippedLamp :101, GetClampedSpotScale :157, UsesScaledBuffer :181), logged on transitions (:646-670).
- Three noise functions: neonDither (grade glsl), flareDitherOffset, spotDither (spotlight-dither.glsl); same IGN family,
  different step constants.
- FrameState: the neon's mFrame (NIH:~1310), flare's and spotlight's mFrame {prepared, viewport, scaledReady}: copy-pasted.

### 1.5 Context loss: nothing. Initialize builds and every destructor deletes. Facts that matter:
- ShaderProgram, Framebuffer, Texture, VertexArray, UniformBuffer all glDelete in destructors/moves.
- CPU-side state lives in GL only for LUT textures (BaseLUT keeps no pixel copy; SpanAtlasLUT keeps mBaked stops, GradientRingLUT
  keeps its quantised bytes) and light blocks (UniformBuffer::mCache holds bytes: GOOD, re-uploadable).
- NeonPrograms::mFailedPrograms (never retried) must reset.
- tools/neon-scale-check/src/harness.cpp:63-90 owns ONE hidden GLFW window; no second-context support yet.
- tools/neon-scale-check/src/host.cpp has 20 cases x 4 modes (aligned/odd/moving/scissored, :90-103) and a ContextProbe
  (:112) but NO hostile state.

## 2. Design

### D1. Versioned resources (small)
- New gl/version-stamp.h: `Stamp { uint64_t id; uint32_t version; Bump(); }`. id is process-unique (as SharedBuffer's mId),
  assigned at construction, kept on move, REASSIGNED on context loss (D6) so every PassKey misses.
- GetVersion() on: UniformBuffer (rename of GetUploadCount, NO behaviour change; bumps only on changed bytes), BaseLUT (rename;
  keep bump-per-Upload, the callers filter), SharedBuffer (exists), Texture2D (bump in SetData/SetSubData), Framebuffer
  (bump on (re)allocation only; CONTENT version is the producer pass's, see below), NeonInstance::Mesh (bump in Upload,
  NIH:744), ProducedImage helper `{Stamp}` for passes whose output is an FBO texture (emission table, gather buffer,
  glow cover, field buffers): the pass that draws calls Bump(); today mEmission.bake.version (NIH:~842) is the only one.
- `UniformSet`: NOT a runtime-reflected map. Per pass, a plain struct plus an X-macro list so one list both APPLIES and KEYS:
  `#define SHADE_UNIFORMS(X) X(mat4, uMVP, mvp) X(vec2, uRectSize, rectSize) ...`;
  `Apply(handles)` writes every member through D5 handles; `AppendTo(PassKey&)` appends every member's bits in list order.
  A uniform cannot be uploaded without being keyed - this is the F2 fix (the rule "add an input to getGatherInputs" disappears).
  Non-uniform inputs of a pass (target size, region, layout, viewport, resource stamps) are appended explicitly in the pass's
  `MakeKey()`. Not covered by construction: textures bound by unit (covered by Stamp) and glViewport (append).
- Hashing vs byte-compare: PassKey stores a flat std::vector<uint32_t> of words (capacity kept, no per-frame allocation) and
  compares with memcmp. Recommend byte-compare, no hash: a 64-bit hash collision is ~2^-64 per frame pair, but the failure
  is a silent stale frame that no gate reproduces, and memcmp over ~200-300 bytes (pass 1b: ~22 uniforms + shape 3 +
  edge mask 6 + stamps) costs the same as hashing it. Bitwise float compare is stricter than operator== (-0.0 vs 0.0
  differ; NaN equals itself): stricter only ever misses, so byte-identical output is preserved.
- Commit 1 is types only; D1 changes no frame. Unit tests (CPU): tests/version-stamp-test.cpp (no GL: Stamp, PassKey, X-macro
  UniformSet round trip, move keeps id, memcmp vs operator== on -0.0/NaN). The GL wrappers' versions are exercised by
  `shared-buffer` and the `sequence` run (counts must not move).

### D2. PassKey (large; the risky step)
- 2026-12-15: BUILT, with differences from this section (coverage keeps its masks; the accepted reuse of pass 1b after a change it does not read; the field keys guarded loosely). See the "Built (2026-12-15)" note under D2 in [`architecture-redesign-plan.md`](architecture-redesign-plan.md).
- `PassKey` (gl/pass-key.h): builder with Add(const Stamp&), Add(value), AddUniforms(UniformSet). `PassCache { PassKey last;
  bool valid; bool exact; bool Hit(const PassKey&, bool bypass) const; void Commit(PassKey&&, bool exact); void Invalidate(); }`.
  `exact` carries the one thing mOffscreen.reusable carries that a key cannot: pass 1b's buffer holding a field composite
  (NI:856) is approximate and must never be reused (the plan says so; `Hit` returns false when !exact).
- Passes, in the plan's order, each its own commit, `sequence --isolate` clean per commit:
  1. emission: EmissionInputs -> PassKey of {numSamples, Stamps of 3 LUTs + 2 blocks, huePhase (double bits)}; isEmissionTableStale
     becomes `!cache.Hit(...)`. bit EMISSION = `Hit(key, bypasses(EMISSION))`.
  2. gather: GatherInputs -> PassKey; GatherCache keeps `bounds` and `region` (NOT keyable: reuse needs AnnulusCovers, a
     containment rule, which stays on top). Gather gets an output Stamp (ProducedImage) so P1b's key can name it.
  3. glow cover: only the "anything to do?" test moves: key = {layout, split, light blocks' stamps, glowRadius/geometry values};
     the per-piece dirty masks STAY (partial rebake) and are computed from the OLD vs NEW packed blocks as now
     (GetGlowCoverDirty*Pieces). Honest note: this one gains little; the masks already are the key. Recommend doing the
     minimum (the masks derive from the key's delta) or SKIPPING it and saying why (owner decision 3).
  4. pass 1b/1c (`mOffscreen.reusable`): key = {UniformSet of shade pass (shape + neon + edge mask + glow limits), Stamps
     (gather, emission, glow cover, gradient/segment/arc LUTs, field buffer), layout, viewport, scale, huePhase, field.use}.
     This is where applyConfig's wide clear (NI:1033) is retired: the key already contains everything the shader reads,
     so a change of an unrelated field (flare config) matches and a change of a read field misses. Biggest behavioural
     risk: today's flag is conservative (any config.neon change clears it); the key is exact, so any field in config.neon
     that reaches pass 1b through a path NOT in the UniformSet (CPU-built mesh: mGlowMesh via geometryDirty, glow bounds,
     quad margin, hole) must be keyed through the MESH STAMP. Every such input is enumerated by `rebuild gates` in applyConfig
     (NI:1061-1240); the checklist for this commit is that each gate's output either has a Stamp or is in the key.
  5. combine: CombineKey -> PassKey of (id, version) parts + viewport. Already correct in form; moves for uniformity. Stays in
     NeonRenderer.
  LazyBakes: keep Decide's state machine (settle for a frame, intensity gain) but replace its invalidation: `Invalidate()`
  calls in applyConfig (NI:1041-1042) become "the field's PassKey (shade uniforms minus intensity, gradient stamp, viewport)
  differs from last frame's", computed in RenderOffscreen. The OnlyIntensityMoved exemption (NI:1039) then falls out
  because intensity is excluded from the field key by construction. This is the one place a key replaces a rule with logic
  in it (I56); it gets its own commit and its own targeted cases (intensity-only moves, then stop).
- NeonBypass: keep the enum and its bit values (the gate scripts and README pin 0x1ff/0x0e0/0x000; digests are taken at
  those). `PassCache::Hit(key, bypass)` takes the bit. SHORTCUTS, CLEAR and REBUILD stay as they are (not keys).
- applyConfig's remaining job: build the NEXT config, upload LUTs/blocks/meshes (which bump Stamps). Done-when: no reuse
  flag is cleared there (NI:1033, 1041-1042 gone; dirty masks stay as the PARTIAL-rebake rule per the plan).
- New cases (plan sec 7, "remove-and-re-add"): a shared-buffer-style gate case per pass written BEFORE its key moves, in
  tools/neon-scale-check/src/sequence.cpp / shared-buffer.cpp: (a) pass input changed by a path with no config change
  (LUT re-bake via gradient transition), (b) rect removed and re-added (the 4423f78 shape), (c) viewport change and back,
  (d) intensity-only move then stop, (e) scale change.

### D3. ScaledTarget (medium-large)
- 2026-12-17: BUILT, byte-identical, with differences from this section (the neon leaves the target's cache unused; no spotlight key, measured; the flare's config key held to the field table by a test). See the "Built (2026-12-17)" note under D3 in [`architecture-redesign-plan.md`](architecture-redesign-plan.md).
- Make SharedBuffer the one engine; `ScaledTarget` is a thin composition `{SharedBuffer buffer; PassCache cache;}` in a new
  gl/ or renderer/ header (renderer-private: a new C export is NOT needed).
  API: `ScaledTarget(name, formats, consequence)`; `bool Begin(texels, window = whole, origin = 0, grid = 0)` (= BeginWrite, clear,
  bind, version++); `bool Reusable(const PassKey&, bypass)`; `void Commit(PassKey&&)`; `bool HoldsSubLevels()` (the pass must
  dither itself iff false: flare/spotlight read it, the neon ignores it); `void Release()` (clears the cache);
  `static glm::ivec2 SizeFor(viewport, scale)` (floor, max 1; flare's and GetViewportRegion's agree, checked: lens-flare
  :120-124 vs GetViewportRegion); `Blit(...)` is NOT in it: each layer's blit shader differs (cut and cutoffs; dither;
  vPos position) and stays in the layer. `SCALED_FORMATS` becomes one `RGBA16F{holdsSubLevels}, RGBA8` list in the kit;
  the neon's SharedBuffer::Format gains the flag (field, default false).
- How the three users fit:
  * neon: uses Begin with window/origin/grid exactly as BeginWrite today (regionBuffers, snapping, GetSubWindow stay in
    NeonInstance: they are neon geometry, not target mechanics); the key is the D2 pass-1b key; combine unchanged.
  * flare: window = whole texels, Begin clears with ClearBufferRect over the whole = ClearBuffer (byte identical: mDirtyKnown
    false on first write, then lo..hi covers the whole); FlareInputs becomes a PassKey; `inputs.dither = !HoldsSubLevels()`.
  * spotlight: same without a key at first (commit A, byte identical); commit B adds a key (new optimisation, NOT byte-
    identical in perf, identical in pixels; flagged and measured, optional). Clip pinning: stays a caller policy upstream of
    the target: UsesScaledBuffer (spotlight-renderer.cpp:181) false -> target.Release(); ScaledTarget never knows about lamps.
    The blit's dither stays in spotlight-blit.frag (V27); the buffer's uDither uniform is fed from HoldsSubLevels().
- FrameState: pull `{prepared, viewport, scaledReady}` into one small struct in the kit; the neon's extra members stay.
- Noise: leave the three dither GLSL chunks alone here (different step constants, injection via @...@, E3 territory);
  a later shader step can unify them. Optional D3-extra: if the formulas are identical a unified chunk is byte-identical
  (check with `cover diff --max 0` and `host`).

### D4. PipelineState (large; first step that can move pixels on NON-default hosts)
- 2026-12-17: BUILT, default-host byte-identical, with differences from this section (the host's scissor an input; per-call capture for a renderer driven alone; a host renderer handed the host's state). See the "Built (2026-12-17)" note under D4 in [`architecture-redesign-plan.md`](architecture-redesign-plan.md).
- `PipelineState` (gl/pipeline-state.h): value struct, memcmp-able, fields: blendEnable; blend src/dst RGB/alpha; blend equation
  RGB/alpha; colorMask[4]; cullEnable (+face, front); depthTest; depthMask; stencilTest; scissorEnable (+box); polygonMode FILL;
  framebufferSrgb off; sampleAlphaToCoverage off. Named presets: `Opaque()` (no blend, all mask), `PremultipliedOver()`,
  `StraightOver()`, `Screen()` (spotlight), `Additive` none today.
- `GLState` (cache): knows the current state; `Apply(const PipelineState&)` compares to current (memcmp of a ~48-byte POD)
  and issues only the glX calls for fields that differ, so the number of GL calls is EQUAL OR LOWER than today (each
  `glDisable(GL_BLEND)` that is already off becomes no call). Windowed clears (NI:2860-2924, framebuffer.h:360) take
  scissor through it (box is a state field; ClearBufferRect sets scissor state, no query).
- Host state: `GLState::Capture()` once per EdgeLightingEffect::Render (edge-lighting.cpp:90, next to the ONE
  Framebuffer::GetBoundId at :87): ~14 glGet/glIsEnabled calls (blend enable, 4 factors, 2 equations, mask, cull enable,
  depth test + mask, stencil, scissor enable + box); `Restore()` at the end of Render. Viewport/FBO stay from ctx. NOT
  captured (owner Q4): program, VAO, active texture unit and unit 0 binding, array buffer (Unuse() leaves glUseProgram(0);
  VAO::DrawArrays binds).
- Retires: ClearClipsLikeDraw (NI:55; with depth/stencil forced off a clear clips like a draw), P0b's hostMask read
  (NI:2430,2495: masks become per-draw state), the "caller must supply cull/mask/equation" paragraph in CLAUDE.md and
  spotlight header, the "phases leave blend on SRC_ALPHA" rule (every renderer's closing glEnable/glBlendFunc, ~20 sites
  listed in 1.2): after the effect the HOST's blend state is back, which is a behaviour change for a host that relied on the
  leftover (the demo's ImGui sets its own; check demo/src/main.cpp and demo-capi before D4 lands: owner Q4b).
- Layout: each pass's prologue becomes `gl.Apply(PipelineState::Opaque().WithMask(...))`; Render phases apply
  `PremultipliedOver()` once (the cache makes repeats free).
- Blit/ring blend: neon Render uses (ONE, ONE_MINUS_SRC_ALPHA) NI:929-930, offscreen (SRC_ALPHA...) legacy leftovers NI:882:
  with default host state the sequence of draws is unchanged, so frames are byte-identical; ONLY hostile states differ (as
  intended).

### D5. Uniform handles (medium)
- `Uniform<T>` handle: {GLint loc; cached value} with typed `Set(const T&)`; null handle (loc < 0) ignores writes and never logs.
  `ShaderProgram::Resolve<T>("uName")` after link (once per program per name); `Program` structs per pass declare their
  handles (e.g. `struct ShadeUniforms {Uniform<mat4> mvp; ...}`) built by a `Link()` call, so lookups happen at program
  creation, not per frame. Array overloads and UNIFORM_ARRAY_DIRECT (shader-program.h:325-436) become `Uniform<T[N]>`; the
  per-call mCacheArray memcmp stays.
- Removed uniform: resolves to null; the value cache is skipped; ONE LOG_D at link ("uniform 'x' optimised out") instead of
  a per-name LOG_E at first set. CutReads (NI:287-326) disappears: `UploadEdgeMaskUniforms` sets all six on every program.
  The Tizen log `uniform '...' not found` cannot occur by construction (resolution of an optimised-out name is silent).
- Typos: a misspelt name also resolves null and would be silent. Mitigation: resolve through the pass's declared uniform
  list and assert (debug build / test) that every declared name is found on a desktop GL link, via a GL-needing tool check
  (neon-scale-check new `uniforms` mode or a line in `host`): needs a decision (Q6).
- Migration order: shader-program.h + tests first, then one renderer per commit (spotlight 7, neon-renderer 3, debug 12,
  droplets 13, flare 21, neon-instance 108 split by pass: emission, glow cover, gather, shade/ring/field, fill, blit).
  Done-when: `grep -n 'SetUniform("' lib/src lib/include` is empty and the program wrapper's string API is deleted.

### D6. Context loss (medium)
- 2026-12-19: BUILT, byte-identical with no loss, with differences from this section (a process-global generation rather than a per-wrapper `Abandon`; an effect that was not told heals itself; config changes while lost are kept and handed over at the restore; the gate is its own mode, `context-loss`, not cases in `host`). See the "Built (2026-12-19)" note under D6 in [`architecture-redesign-plan.md`](architecture-redesign-plan.md).
- API (C++ only, no C export - on hold): `EdgeLightingEffect::OnContextLost()` then `OnContextRestored()`;
  `BaseRenderer::ReleaseGL()` (pure-virtual-with-default: no-op, so host renderers need not change; but the plan names it
  so a built-in implements it). Needs a C export `el_effect_context_lost/restored` to be useful to a C host: Q5.
- "Drop without GL calls" per wrapper: new `Abandon()` that forgets the name (mId = 0) and resets the Stamp id; does NOT call glDelete.
  ShaderProgram (+ clears location/value caches), Framebuffer (textures + fbo), Texture, VertexArray, UniformBuffer
  (keeps mCache so a later SetData re-uploads: set mUploaded=false), SharedBuffer (Abandon + not ready + dirty unknown),
  BaseLUT (needs its CPU image or a rebake from the owner: GradientRingLUT/SpanAtlasLUT already hold the baked stops, so
  OnConfigChanged under REBUILD (NI:1061) re-uploads; SpanAtlasLUT::mBaked must be cleared so it re-bakes).
  Alternative considered: a process-global GL context generation baked into every wrapper (destructor skips glDelete when its
  generation is stale; IsValid() false when stale), so ReleaseGL needs no per-member list and nothing can be missed.
  Recommend this (Q5b): one `GLContext::Generation()` bump by OnContextLost(); wrappers compare in IsValid()/destructor.
  The per-renderer ReleaseGL then only resets renderer-held flags (mFailedPrograms, mInitialized, mFieldProgramsEnsured,
  mScaledCache, mGather.cache, the reusable flags) - exactly what D2's PassCache::Invalidate does.
- Restore: NeonRenderer: programs lazy -> rebuild by EnsureXProgram (clear mFailedPrograms); NeonInstance::Initialize re-run
  (emission program, fixed buffers, meshes) - needs `Initialize` to be idempotent after Abandon (it asserts nothing today:
  check NI:385-441); other four renderers re-run Initialize (they build programs there). Then force OnConfigChanged with the
  REBUILD path so LUTs/blocks/meshes re-upload and every key misses (Stamp ids changed).
- Gate: harness gets a second window + context (tools/neon-scale-check/src/harness.cpp:63-90, `Harness::RecreateContext()`: destroy
  window, create another, MakeCurrent, glad stays loaded). `host` gains a "context-loss" case: run N frames, abandon,
  recreate, M frames, compare against a fresh effect at the same clock time (byte-identical with the same state).

## 3. Order and commit split (each byte-identical unless stated)

Gate sets (see 4 for timings):
- F (fast, ~10 min): build, ctest, capi-check, check, shared-buffer, host, clock, flare-reuse, animation-target, partition,
  covergen + `diff --max 0` against the step's parent, presets gen/diff, and a REDUCED sequence: `sequence --sequences 4 --digest`
  (default extras) compared to a digest the parent commit produced with the SAME arguments (record once at step start, ~5 min).
- FULL (~2 h): F-equivalent + the three baseline `sequence --digest` runs (default, `--extras 0`, `--extras 1 --seed 7 --sequences 8`
  as in the scratchpad c3-gates.sh), compared to cmake-build-release/gate-baselines digests (9d2ab10: `49998effd22f8570` default,
  `d6e4dcf1e8bce02a` extras0, the third in seq-extras1-seed7.log), `instances` (51 min), `mirrors` (20 min), cover diff, presets diff.
  Baseline digests are valid for a commit only if neither pixels nor the sequence generator moved since 9d2ab10 (the B/C
  commits already re-verified that; if C changed digests, re-record at 5c06fc3 first - step 0).

Step 0 (before D1): rebuild cmake-build-release at 5c06fc3, re-run the three digests + cover + presets, store as the Phase D parent
baseline (copy of gate-baselines: do not trust 9d2ab10 for D, three commits of C landed after it).

D1 (small, 3 commits): (a) Stamp + PassKey + PassCache types + tests (no user; F minus GL gates); (b) rename GetUploadCount ->
GetVersion across UniformBuffer, BaseLUT, flare, neon (mechanical; F); (c) Texture2D / Framebuffer / Mesh / ProducedImage
stamps (no reader yet; F). Full set once at the end of D1 is overkill: nothing reads the new stamps; run FULL minus instances/mirrors.

D2 (large, ~10 commits): 0 UniformSet X-macro for the shade pass + its tests, no use; 1 emission; 2 gather (+ producer stamps);
3 glow cover (or skip, Q3); 4 pass 1b/1c key (largest; add the new gate cases first as their own commit); 5 LazyBake invalidation
from keys; 6 combine; 7 delete applyConfig invalidations, docs (CLAUDE.md "Skip keys" paragraphs, cpp-design.html section on
skip keys). Per commit: F + `sequence --isolate` only on failure. Commits 4, 5, 6 get `instances` too (they touch combine / regions /
layouts), ~51 min each; commit 3 gets `mirrors` (dirty masks vs GLOW_COVER bypass). FULL once at the end.

D3 (medium-large, ~6): (a) Format.holdsSubLevels + ScaledTarget + tests (no user); (b) flare onto it (`flare-reuse` + `host`, F);
(c) spotlight onto it (F + `host` spot cases at 1.0/0.5/0.25; cover set includes spotlight? check that `cover` renders spotlight
scenes, else add `generate --set spotlight` or use `host`/`check`); (d) spotlight key (OPTIONAL, perf): pixels identical, measure;
(e) neon mScaled/SharedBuffer onto ScaledTarget (F + `instances` + `shared-buffer`); (f) delete the three walkers, docs.
FULL at the end of (e).

D4 (large, ~8): (a) PipelineState/GLState types + tests of the diffing logic against a FAKE GL (a function table seam; or tests of
Diff() on structs, no GL); (b) host `hostile` modes in host.cpp, run against the CURRENT tree to prove they FAIL (record which
cases fail: that is the "today it would not pass" evidence the plan asks for); (c)-(g) one renderer per commit (spotlight, droplets,
debug, flare, neon-renderer combine, neon-instance passes) - each deletes its glDisable/glEnable/glBlendFunc pairs; (h) Capture/
Restore in Effect::Render, retire ClearClipsLikeDraw, doc and demo check. (c)-(g) are byte-identical on default host state
(`host` plain modes + cover diff + sequence digests); (h) changes what the host sees after Render (blend left as the host had it).
FULL at the end.

D5 (medium, ~8): (a) Uniform<T> + Resolve + tests (a ShaderProgram needs GL: put in `host`/a new `uniforms` check); (b) per-renderer
migrations (6-7 commits); (c) delete CutReads and the string API. F per commit (uniform values are bytes-identical; a wrong
handle shows as black or a drift in `check`). FULL at the end.

D6 (medium, ~5): (a) Abandon on wrappers + context generation + tests of the CPU side; (b) renderer resets (PassCache::Invalidate
list, mFailedPrograms); (c) harness second context; (d) `host` context-loss case; (e) docs. F per commit, FULL at the end (touches
everything's Initialize). Estimated total: D1 3 + D2 10 + D3 6 + D4 8 + D5 8 + D6 5 = about 40 commits.

## 4. Risks, measurements and "done when"

Gate timings at the 9d2ab10 baseline (summary.txt): seq default 1018 s, extras0 1267 s, extras1-seed7 1177 s, covergen 161 s,
presetsgen 48 s, instances 3072 s, mirrors 1185 s, partition 59 s, shared-buffer 6 s, host 6 s, build 6 s (incremental),
ctest 4 s (412 tests), check 3 s.

- D2 pixel risk (HIGH): a missed input in a key is a stale frame; the code is the one the plan flags (4423f78). Mitigation as in 2.D2:
  the per-pass checklist against applyConfig's gates, remove-and-re-add cases written first, `sequence` (forced vs exact must be
  BYTE-identical, shipped within 2/6 levels), `--isolate` names the pass. The new key is exact where mOffscreen.reusable was
  conservative, so it can reuse MORE than today: a previously masked bug (an input that changed with no config.neon change, e.g.
  a LUT re-bake from a colour transition) would now show; the sequence's hue/transition cases cover colorTransition (C3).
- D2 perf risk (low-medium): hashing/compare per frame. PassKey build for pass 1b ~ 40 words = 160-300 bytes, building is
  memcpy-like; expected < 1 us per pass, < 5 us per frame. Measure CPU-bound modes where it would show: `neon-scale-check time --mode
  still` (reuse path: all keys hit every frame, this is where per-frame key cost is the entire CPU cost), `hue`, `intensity`,
  `segment-travel`, `lights --arcs 4 --segments 4` and `resize`, before/after, scales 1.0 and 0.5, `--gpu --passes` for ratios (AMD
  reads 3.85x; this repo's M2 is unaffected). Accept: still-mode frame time within noise (+-2%) and no pass appearing in `--passes`
  that was not there. A microbenchmark in tests/ for PassKey build+compare is cheap (no GL).
- D3 risk: pixel risk low if SharedBuffer is the engine (flare/spot byte-identical by the ClearBufferRect argument above: verify with
  `host` flare/spot cases at 0.5, `flare-reuse`, `check`, cover). A format-tier change for the spotlight/flare (they walk their own
  tier index through released buffers; SharedBuffer keeps mTier across Release: same). Perf risk: spotlight key (d) is an
  optimisation: it can only help, but the key must include the lamp strip VBO stamp and the dither flag.
- D4 pixel risk: none on default state if the call sequence is preserved; DIFFERENT calls when the cache removes a redundant one is
  invisible. Perf risk: Capture ~14 synchronous glGet*/glIsEnabled per Render (+ the same number of restores only for fields that
  differ). Measure: `time --mode still` wall time before/after (the fast path today issues almost no GL); on Apple GL a query is
  ~1-5 us, so ~50 us worst per frame (0.3% of 16.7 ms); on a tiler driver a glGet may flush: MUST be measured on the Tizen device
  (Q4). Per-draw Apply: a 48-byte memcmp, ns. The risk that matters is a missing state field (e.g. polygon mode, SRGB) the cache
  believes unchanged because the host changed it between two frames: Capture on every Render refreshes the cache from GL, so the
  cache is valid only within one Render.
  "Done when" really needs these new `host` cases (HostMode gains a `hostile` bit; all 20 cases x modes): alpha mask off;
  RGB mask off; blend equation GL_MAX and blend off/on with a weird func; cull on (CCW and CW front) with back and front culled;
  depth test on with GL_ALWAYS and GL_NEVER and depth mask on; stencil test on (GL_NEVER); scissor with the host's own box (exists);
  polygon mode LINE (compat only: skip on core); FRAMEBUFFER_SRGB on; plus RESTORE assertions after Render (every state field
  queried equals what the host set, which the current ContextProbe at host.cpp:112 can be extended to check at the end of
  the frame). And a proof the cases fail before the change (3b above).
- D5 risk: a typo resolving to null is silent -> black layer; the gates (check, cover diff at --max 0) catch it for any exercised uniform;
  uniforms read only on a rare path (fill, field) are covered by `sequence` and `host`. Add the Resolve-all-declared-names
  assertion (Q6). Perf: neutral to ~10 us/frame better.
- D6 risk: Initialize idempotence and CPU->GL re-upload completeness; "done when" = host `context-loss` case: N frames, drop, new
  context, frames equal a fresh effect's, for every layer, every scale (neon 1.0/0.5/0.25, flare/spot scaled, rects 2, field and
  ring-field active, glow cover with segments, a colour transition in flight), and no GL error and no glDelete issued on the new
  context (probe via glad wrapper counting glDelete* calls, as PassRecorder wraps glDrawArrays).

Not covered by any gate: AMD 5300M (run `time` modes and the F set there per step: it is the driver where D4's queries and D5's
removed uniforms matter) and Tizen (D4 query cost, D5 uniform removal, D6 context loss: run before D4/D5/D6 merge).

## 5. Dependencies and parallelism

- D1 first (Stamp is used by D2, D3 (cache), D6 (reset)).
- RECOMMENDED ORDER: D1, D5, D2, D3, D4, D6 (the plan's is D1..D6). Reason: D5 before D2 because the UniformSet design applies
  AND keys through handles; building keys against string SetUniform would mean a second migration of the same 108 call sites.
  D4 after D2 because D2 rewrites RenderOffscreen's skip structure (NI:620-880) where D4 deletes the blend lines; D4 before D2
  forces D2 to rebase around ~20 touched lines in the same function. D3 after D2 (neon part needs the pass-1b key; flare/spot parts
  do not and can go earlier). D6 last: it needs Stamp (D1) and PassCache::Invalidate (D2), and its wrapper Abandon touches every
  GL header (conflict with D5's shader-program.h edits if concurrent).
- D4's types (PipelineState/GLState + diff tests) and D1's types touch disjoint new files: parallelisable in two sessions.
- D3's flare + spotlight commits (lens-flare-renderer.*, spotlight-renderer.*, shared-buffer.*) are disjoint from D2's neon files
  (neon-instance.*, neon-renderer.*): parallel after D1, with D3-neon after D2.
- D5 touches every renderer's SetUniform lines; D4 touches every renderer's blend lines: same files, different lines: sequential
  is cheaper than merging, parallel only per renderer (e.g. D5 on neon-instance while D4 does flare/droplets/debug/spotlight).
- Hard conflicts: D2 vs D5 on neon-instance.cpp (do D5 first); D6 vs D5 on shader-program.h.

## 6. Sizes
D1 small (3 commits). D2 LARGE (~10, the risky one; ~25% of the phase). D3 medium-large (~6). D4 large (~8, hostile host cases are
most of the work). D5 medium (~8, mechanical). D6 medium (~5, plus the second-context harness). Total ~40 commits; FULL gate runs: 6
(one per step) + D2's extra instances runs: roughly 6 x 2 h + 3 x 51 min of machine time.

## 7. Owner decisions (with recommendations)

**Decided 2026-12-14.** The owner chose: the order D1, D5, D2, D3, D4, D6
(item 11); `PipelineState` saves the host's state at the start of each `Render`
and restores it at the end, on by default with a switch to turn the capture
off (item 4); context loss C++ only for now, the two C calls a follow-up while
new exports are on hold (item 5). The other items take the recommendation
given with them: `PassKey` compares bytes, never a hash (1); `GetUploadCount`
becomes `GetVersion` in one mechanical commit (2); the coverage table keeps its
dirty masks as its key (3); D5 checks that every declared uniform resolves on
desktop GL (6); the 13 `NeonBypass` bits stay (7); the spotlight moves onto
`ScaledTarget` byte-identically and gains a reuse key only if `time` shows a
gain, its clip pinning outside (8); `LazyBake` keeps its state machine (9); the
three dither chunks stay apart (10); the baselines are not re-recorded (12, see
the note at the top).


1. PassKey comparison: hash or byte-compare? Recommend byte-compare of a flat word vector (memcmp), no hash: same cost, no collision class.
2. Rename GetUploadCount -> GetVersion (plan's name) across UniformBuffer, BaseLUT, flare, neon? Recommend yes, one mechanical commit.
3. Glow cover (P0b) in D2: move the "anything to do?" test onto a PassKey, or leave it with the dirty masks as the only key (they ARE the
   key, partial)? Recommend leave it and say so in D2's done-when; move only if D6 needs the Stamp for restore.
4. PipelineState: capture/restore host state once per Render (~14 queries, measured ~50 us worst on Apple, UNMEASURED on Tizen)?
   Recommend yes, with an effect option `RestoreHostState` default true so a tiler host can turn the capture off if the device
   measurement is bad. 4b: restore the host's blend state after Render (breaks a host relying on the leftover SRC_ALPHA blend)?
   Recommend yes (the plan's intent); check demo/src/main.cpp and demo-capi first. 4c: capture program / VAO / texture binding too?
   Recommend no now (the library binds what it uses); revisit if a hostile-bindings case is wanted.
5. Context loss: C++ only now (OnContextLost / OnContextRestored on the effect), C export on hold - a C/Tizen host cannot use it
   until `el_effect_context_lost/restored` exist (2 new exports). Ask: add them (needs the hold lifted) or defer D6's C side?
   Recommend defer, ship C++ API + gate, and add the two exports when the hold lifts. 5b: per-renderer ReleaseGL() list vs one
   process-global GL generation checked by every wrapper? Recommend the generation (nothing can be forgotten; no GL call on the
   stale names); BaseRenderer::ReleaseGL stays only for renderer-held flags.
6. D5 typo safety: add a debug/tool check that every declared uniform resolves on desktop GL (a `uniforms` mode)? Recommend yes (a few
   lines in neon-scale-check host); otherwise a null handle hides typos.
7. NeonBypass: keep the 13-bit mask (pass-key bypass reads a bit) or move to per-pass bypass objects? Recommend keep the bits:
   gate scripts, README and the digest baselines pin 0x1ff / 0x0e0 / 0x000; per-pass bypass can follow if more passes appear.
8. Spotlight in ScaledTarget: reuse key for the spotlight (new optimisation)? Recommend ship the byte-identical move first (c), then the key
   (d) only if `time` shows still-frame GPU savings at scales below 1.0 (the layer's default is 1.0, and a clipped lamp pins it there).
   ScaledTarget does NOT own scale policy: clip pinning stays in the layer.
9. LazyBake: keep the state machine and rebase only its invalidation onto keys (recommended), or replace by a PassKey "age" counter
   (settled = key unchanged for one frame)? Recommend keep; the I56 gain logic is not a key.
10. Unify the three dither GLSL chunks (neon, flare, spotlight) in D3? Recommend NOT in D3 (shader change, E3 territory); do it as a
    separate byte-checked commit only if the formulas are identical.
11. Order D1, D5, D2, D3, D4, D6 (recommended) vs the plan's D1..D6: approve the swap of D5 ahead of D2.
12. Baselines: re-record at 5c06fc3 before D1 (the 9d2ab10 baselines predate C1-C4)? Recommend yes, step 0 above.

### Critical Files for Implementation
- lib/src/renderer/neon/neon-instance.cpp
- lib/include/renderer/neon/neon-instance.h
- lib/gl-kit/include/gl/shader-program.h
- lib/include/buffer/shared-buffer.h
- tools/neon-scale-check/src/host.cpp
