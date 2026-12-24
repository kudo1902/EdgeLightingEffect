#ifndef _EDGE_LIGHTING_NEON_RECT_TARGETS_H_
#define _EDGE_LIGHTING_NEON_RECT_TARGETS_H_

#include "renderer/neon/neon-rect-types.h"
#include "buffer/scaled-target.h"
#include "gl/framebuffer.h"
#include "gl/pass-key.h"
#include "gl/uniform-buffer.h"
#include "gl/version-stamp.h"
#include "gl/vertex-array.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace EdgeLighting
{
    /// What one rect keeps per pass - meshes, caches, schedules, offscreen
    /// targets and the frame's plan - as @ref NeonRectState's members.
    namespace NeonDetail
    {
        /// A vertex array and how many vertices it holds: the geometry of every
        /// quad and @ref Annulus this renderer draws - @c mGlowMesh,
        /// @c mFillMesh, @c mRingMesh, @c mBlitMesh and @c mGatherMesh.
        ///
        /// @par Format
        /// Triangles (@c GL_TRIANGLES), one @c vec2 position per vertex at
        /// attribute 0, tightly packed - so @c count is the number of floats
        /// over two, and a quad is 6 vertices. The positions are rect-local px
        /// in the space of the pass that draws the mesh: SCALED px for the glow
        /// quad and the gather quad, FULL-RES px for the fill, the edge ring
        /// and the blit (see each member). The attribute format is declared
        /// once, on @c vertexArray, by @ref NeonInstance::Initialize: a VAO
        /// remembers it and the buffer it reads, and neither changes, so an
        /// @ref Upload does not repeat it.
        ///
        /// @par Lifetime
        /// The geometry builders (@ref NeonInputs::SetupGeometry,
        /// @ref NeonInputs::SetupFillGeometry,
        /// @ref NeonInputs::SetupRingGeometry) @ref Upload a mesh whenever
        /// the geometry it bounds changes, @c GL_DYNAMIC_DRAW. A Mesh holds a
        /// VertexArray, which creates its GL names on first use, so
        /// constructing the renderer touches no GL, and
        /// which is move-only, so a Mesh cannot be copied.
        ///
        /// @par An empty mesh
        /// A @c count of 0 draws nothing, and is how a builder says there is
        /// nothing to draw: the blit's area when no pixel outside the ring can
        /// be lit, the fill's band when there is no fill or it covers every
        /// pixel and a clear draws it instead (set straight to 0, no upload).
        /// The passes test @c count to skip their work, so keep it in step
        /// with what was uploaded - @ref Upload does that.
        typedef struct Mesh
        {
            /// @p name labels the vertex array in log messages. @p initialCount is
            /// @c count before the first @ref Upload; @ref NeonInstance::Initialize
            /// uploads every mesh before anything draws, so it is only a
            /// starting value (@c mGlowMesh's 6, its plain quad).
            explicit Mesh(const char *name, int initialCount = 0) : vertexArray(name), count(initialCount) {}
            /// Replace the vertices with @p floatCount floats from @p data -
            /// two per vertex, in triangles - and set @c count to match.
            /// Vertices byte-identical to the last upload, into a buffer that
            /// still holds them, respecify nothing and leave the stamp alone
            /// (I130; an intensity animation re-built the same quad every
            /// frame). Compared byte for byte against a kept copy, never a
            /// hash: a collision would be a stale mesh.
            void Upload(const float *data, size_t floatCount);
            /// Draw @c count vertices as triangles. Binds the vertex array and
            /// nothing else: the caller has its program in use and its uniforms,
            /// the transform among them, uploaded.
            void Draw();

            VertexArray vertexArray; ///< The VAO and its one VBO.
            Stamp stamp;             ///< Bumped by every @ref Upload: which vertices the mesh holds. A Mesh is never released, only replaced whole, and its stamp goes with it.
            int count = 0;           ///< Vertices in it; 0 when there is nothing to draw.
            std::vector<float> last; ///< The last upload's floats, for @ref Upload's identical-vertices skip.
        } Mesh;

        // What pass 0 last wrote into the emission atlas: the record that lets
        // a frame skip the pass when nothing it reads has moved.
        //
        // The key
        // NeonRectState::makeEmissionKey: what the pass binds - its value
        // uniform uNumSamples by value, the three LUTs and the two light
        // blocks by their versions (a LUT counts every upload, a block only an
        // upload that changed its bytes) - and the hue phase, the one form
        // time takes in the shader (`si - uHuePhase`; at a rate of 0 it is 0 at
        // every time, so time alone never re-bakes the table). Keyed on what
        // the pass BINDS rather than on config fields, so no field list can
        // fall out of step with the shader: an intensity, bloom, glow,
        // geometry or other-layer animation moves none of these.
        //
        // Written
        // Only by NeonPasses::DrawEmissionSlice, on its way out, after
        // the draw - the only thing that ever writes the slice, in an atlas
        // allocated once in NeonRenderer::Initialize and never released.
        //
        // WARNING: Add an input to DrawEmissionSlice and it belongs in
        // NeonRectState::makeEmissionKey, or the table goes stale
        // whenever that input alone moves.

        /// What pass 1a last drew into @c mGather.buffer, so a frame whose
        /// gather would draw the same values can skip it (Render).
        ///
        /// @par The key
        /// @ref NeonRectState::makeGatherKey: everything pass 1a reads besides
        /// the region it draws and the quad it draws over - the emission
        /// table by its produced stamp, the sample block by its version, the
        /// shape as the pass uploads it (in SCALED px), the clamped sample
        /// count, the attachment count (2 with segments, which also picks the
        /// shader's second loop body), and the viewport and the rect's centre,
        /// which are no uniform at all but place the buffer's texel grid (it
        /// is anchored to the viewport's corner, so a texel holds the same
        /// value only while the rect sits at the same place in the same
        /// viewport). The time reaches the gather only through the table.
        ///
        /// @par The region
        /// Left out of the key and covered by @c bounds instead, so that a
        /// quad that only grows or shrinks (an animation of the glow's reach -
        /// intensity, bloom, glow radius, a cutoff sweep) does not make the
        /// gather run: every texel is a function of its position and the key
        /// alone, so the buffer answers any quad inside @c bounds, and readers
        /// read it through @c region. The quad settles on the widest one the
        /// animation reaches and the gather stops running.
        ///
        /// @par When the buffer still answers
        /// @ref NeonPasses::RenderGatherStage skips pass 1a, and reads the buffer
        /// through @c region, when all of these hold:
        ///   - @c key hits: the last gather succeeded (a failed one is
        ///     committed inexact) and drew under this frame's key;
        ///   - @c mGather.buffer is still allocated - it is released when the
        ///     layer is disabled, which the key alone would not see;
        ///   - @c bounds covers this frame's @c mGatherBounds (AnnulusCovers):
        ///     the quad the readers need lies inside the one that was drawn.
        ///
        /// Otherwise the gather runs over this frame's quad and region, and the
        /// cache is replaced whole with what it drew.
        ///
        /// @par Not byte-identical
        /// A held region reaches the same texels through another projection,
        /// so a frame that reuses the buffer reads within 1 level of one that
        /// gathers afresh, not bit for bit (I55).
        ///
        /// @warning Add an input to @ref RenderGatherPass and it belongs in
        /// @ref NeonRectState::makeGatherKey, or the gather is skipped on a
        /// frame that input alone moved: a stale image, not wasted work.
        typedef struct GatherCache
        {
            PassCache key;       ///< What it was drawn from. Inexact after a failed gather.
            Annulus bounds;      ///< The quad it covered, as @c mGatherBounds was then.
            BufferRegion region; ///< The region it was laid out over (GetBufferRegion).
        } GatherCache;

        /// When a field is baked and when it is read - the schedule the
        /// shading's field (@c mGlowField.schedule) and the edge ring's (@c mRingField.schedule)
        /// share. A field outlives the frame it was baked on; a config change
        /// (@ref OnConfigChanged calls @ref Invalidate), the viewport and a
        /// gradient ring upload - a cross-fade frame - invalidate it.
        ///
        /// The bake is LAZY: only a config that has held for a frame is baked
        /// (@c settled), so an animation that changes the config every frame
        /// keeps shading directly and never pays a bake it cannot reuse - a
        /// bake AND a composite on every frame measured 5-7% slower than
        /// shading directly.
        ///
        /// Except on the FIRST frame a renderer draws a config the field can
        /// serve, which builds the field's programs and bakes it at once,
        /// while still shading directly. Building alone is not enough: this
        /// driver finishes a program's compile on its first DRAW, in the
        /// target and blend state it draws with, so a bake program only linked
        /// there left a ~125 ms stall on the bake frame after it (~155 ms all
        /// told, AMD Radeon Pro 5300M). And that frame still shades directly
        /// so that the shading program's first draw lands there too -
        /// compositing instead deferred THAT stall to the first config change.
        /// The price is one bake an animated config may not reuse, once per
        /// renderer.
        ///
        /// The neon's INTENSITY is the one config change that does not
        /// invalidate a field (I56): neon.frag's output is near enough
        /// I * G with G fixed while only the intensity moves, so a field baked
        /// at intensity I0 serves intensity I as Fa * I / I0 (@c Decision::gain).
        /// Near enough, not exactly: the bloom's reach and the quad's fade and
        /// hole also follow the intensity, and the field holds them as they
        /// were at I0 - up to 2 levels on the default look across
        /// IntensityPulse's 0.4-1.0, 6 on a 1.5 bloom (docs/neon-reduced-scale-
        /// plan.md, D1). So only while the intensity is MOVING, and only below
        /// I0, whose quad covers every dimmer one's; a brighter frame bakes
        /// again at its own intensity, so a pulse settles on its peak after
        /// one cycle; and the frame the intensity stops on bakes again too,
        /// exactly - a held config never shows a scaled field.
        ///
        /// @par One frame
        /// @ref Decide, in this order - the first row that holds decides:
        /// | State                                      | Decision            | Why |
        /// | ------------------------------------------ | ------------------- | --- |
        /// | viewport or gradient upload count moved    | (invalidates, then reads on) | what the buffer holds was drawn for another frame |
        /// | @c current, intensity unchanged            | use                 | the field still describes this frame |
        /// | @c current, intensity moving, 0 <= I < I0  | use, gain I / I0    | serve the dimmer frame scaled (I56) |
        /// | @c current, any other intensity            | bake + use          | brighter, or stopped: bake again, exactly |
        /// | @c settled                                 | bake + use          | the config held for a frame: a bake now is reused |
        /// | @p firstFrame                              | bake                | warm the programs' first draws; still shade directly |
        /// | otherwise                                  | nothing; sets @c settled | the config just changed: shade directly, bake next frame if it holds |
        ///
        /// @par Who calls what
        ///   - @ref NeonInstance::PrepareOffscreen calls @ref Decide once a frame, and
        ///     only for a config the field can serve and a field not
        ///     @c unavailable; then, after a bake, @ref OnBaked.
        ///   - @ref NeonInstance::OnConfigChanged calls @ref Invalidate on any
        ///     change to the neon or the geometry but the intensity alone, and
        ///     clears @c current itself when it releases the buffer for a
        ///     config that cannot use it.
        ///   - A failed program build sets @c unavailable
        ///     (@ref NeonInstance::ensureFieldPrograms,
        ///     @ref NeonInstance::ensureRingFieldPrograms), as a failed bake
        ///     does through @ref OnBaked: no half-float target on this driver.
        typedef struct LazyBake
        {
            /// What @ref Decide says a frame does with the field:
            ///   - neither: shade directly (pass 1b, or the ring's pass 2c);
            ///   - @c bake alone: shade directly, and bake the field too - the
            ///     first frame only;
            ///   - @c bake and @c use: bake, then composite what was baked;
            ///   - @c use alone: composite the field already held, times
            ///     @c gain.
            /// A bake that fails leaves @c use off for the frame (Render).
            typedef struct Decision
            {
                bool use = false;  ///< Composite the field in the shading's place.
                bool bake = false; ///< Bake it first, after the gather it reads.
                float gain = 1.0f; ///< What the composite multiplies the field by: I / I0, exactly 1 unless scaled.
            } Decision;

            bool current = false;         ///< The buffer describes this frame up to its intensity: nothing else invalidated it since its bake.
            bool settled = false;         ///< Nothing invalidated it on the last frame, so a bake now would be reused.
            bool unavailable = false;     ///< Not on this driver (a program failed, or no half-float target): shade directly.
            glm::ivec2 viewport{0};       ///< The viewport it was decided for.
            uint64_t gradientVersion = 0; ///< The gradient ring's upload count it was decided for.
            float intensity = 0.0f;       ///< NeonRectConfig::intensity it was baked at (I0).

            /// The schedule's step for a frame whose config the field can
            /// serve, drawn at @p frameViewport with the gradient ring at
            /// @p frameGradientVersion and the neon at @p frameIntensity, which
            /// a config change moved since the last frame if
            /// @p intensityMoving; @p firstFrame when the field's programs were
            /// not built before this frame. See the table above. Records the
            /// viewport and the upload count, and may set @c settled; the bake
            /// itself is recorded by @ref OnBaked.
            Decision Decide(const glm::ivec2 &frameViewport, uint64_t frameGradientVersion, bool firstFrame,
                            float frameIntensity, bool intensityMoving);

            /// The config changed: what the buffer holds is stale, and the
            /// next frame is not settled - so the frame after it shades
            /// directly, and the bake waits for a config that holds.
            void Invalidate()
            {
                current = false;
                settled = false;
            }

            /// A bake ran, at @p bakedIntensity: what the buffer holds is
            /// current if it @p baked, and the field is never used again on
            /// this driver if not - a bake fails only when the buffer cannot be
            /// allocated, i.e. no half-float render target.
            void OnBaked(bool baked, float bakedIntensity)
            {
                current = baked;
                unavailable = !baked;
                intensity = bakedIntensity;
            }
        } LazyBake;

        /// The two limits a neon.frag program shades within, as a pair: the
        /// quad's fade margin and the corner-arc skip, in the px of the pass
        /// that draws. One for pass 1b and its field's bake, scaled
        /// (@c mGlowLimits), one for the edge ring and its field's bake, at
        /// scale 1.0 (@c mRingLimits) - both set by @ref NeonInputs::SetupGeometry and
        /// handed to @ref UploadNeonUniforms together.
        typedef struct ShadeLimits
        {
            float quadMargin = 0.0f; ///< uQuadMargin: the draw quad's margin past the rect edge; the shader fades the bloom out by here.
            float cornerSkip = 0.0f; ///< uCornerSkip: a corner arc is skipped whole this far from its circle - see GetCornerSkip.
        } ShadeLimits;

        /// The two light blocks - the segments and the arcs - Read by the emission pre-pass,
        /// the coverage bake and every neon.frag program; packed by
        /// @ref NeonInputs::PackLightBlocks.
        typedef struct LightBlocks
        {
            /// Backs neon.frag's std140 `SegmentBlock` (DALi-compatible uniform
            /// block holding uSegmentCount + uSegments[]).
            UniformBuffer segment{"NeonRenderer.SegmentBlock"};

            /// Backs neon.frag's std140 `ArcBlock` (uArcCount + uArcs[MAX_ARCS]).
            UniformBuffer arc{"NeonRenderer.ArcBlock"};
        } LightBlocks;

        /// Pass 0's target and what it holds: the per-sample emission table and
        /// the record that lets a frame skip re-baking it.
        typedef struct EmissionTable
        {
            /// The perimeter emission table, NEON_MAX_LOOP_SAMPLES x 2 (see
            /// neon-emission.frag for the row packing), is this rect's two rows
            /// of the renderer's atlas (@c mAtlas, rows 2 * index and one on).
            /// Written by @ref DrawEmissionSlice and read by the gather with
            /// texelFetch. Rebuilt only when @ref isEmissionTableStale says its
            /// inputs moved - the atlas is allocated once and nothing else
            /// writes the slice, so its contents survive between frames.
            PassCache cache; ///< The key the slice was baked under (@ref makeEmissionKey). Invalid until the first bake.
            ProducedImage produced; ///< Marked drawn by @ref DrawEmissionSlice: the slice's version, which the gather's key names.
        } EmissionTable;

        /// Pass 0b's target and its state: the glow coverage table, the format
        /// the driver gave it, which of its pieces need a bake, and how long
        /// it has gone unread.
        typedef struct GlowCoverTable
        {
            /// Glow coverage table, @c layout.width wide by four bands of
            /// GLOW_COVER_ROWS, each holding one straight and one corner, which
            /// share its columns in proportion to their lengths (GetGlowCoverSplit):
            /// for each piece of the emitter and each fragment position round it,
            /// how lit the arcs and the segments make that piece as each layer sees
            /// it - see neon-glow-cover.frag, laid out in neon-pieces.glsl. Written by @ref RenderGlowCoverPass, read by every
            /// neon.frag program with one filtered fetch per piece. Allocated on
            /// the first frame that bakes it (@ref ensureGlowCoverBuffer), never
            /// for a ring lit uniformly, and released when the layer is disabled
            /// or once nothing has read it for GLOW_COVER_RELEASE_SECONDS
            /// (@ref Update); two channels while the config has no segments. Its
            /// lengths are ratios that scale together, so every resolution scale
            /// shares it.
            Framebuffer buffer{"NeonRenderer.GlowCover"};

            /// The column layout @c buffer was allocated at and is baked and
            /// read through - see @ref GlowCoverLayout for why it lives here
            /// rather than being derived at each use. Set by
            /// @ref ensureGlowCoverBuffer with the allocation.
            GlowCoverLayout layout;

            /// The width the current config wants (GetGlowCoverWidth), set by
            /// @ref OnConfigChanged and applied by @ref ensureGlowCoverBuffer,
            /// which keeps a wider table within two GLOW_COVER_WIDTH_STEPs of
            /// it rather than reallocate.
            int wantedWidth = GLOW_COVER_MAX_WIDTH;

            /// uGlowCoverSplit as the last bake computed it
            /// (GetGlowCoverSplit, from the config and @c layout): every read
            /// uploads this rather than its own, for the same reason.
            glm::vec2 split{0.0f};

            /// The SEGMENT TABLE: the segments' halo and bloom coverage (.r /
            /// .g, RG16F with the main table's tier) at a width of their own
            /// (GetGlowCoverSegmentWidth) - a bell is far wider than an arc's
            /// feather, so it needs a fraction of the arcs' columns. Pass 0s
            /// bakes it (neon-glow-cover.frag, uBakeTarget 1) and pass 0f
            /// copies it into @c buffer's .b / .a (neon-glow-cover-fill.frag),
            /// so neon.frag still reads one texel per piece. Allocated only
            /// while @c segDirect is false; released with @c buffer, and when
            /// the segments are baked directly.
            Framebuffer segBuffer{"NeonRenderer.GlowCoverSegments"};

            /// @c segBuffer's layout, set with its allocation - the same
            /// invariant as @c layout.
            GlowCoverLayout segLayout;

            /// uGlowCoverSplit for @c segBuffer, as the last pass 0s computed it.
            glm::vec2 segSplit{0.0f};

            /// The segment table's width the current config wants, set by
            /// @ref OnConfigChanged and applied by @ref ensureGlowCoverBuffer
            /// with the main table's hysteresis.
            int segWantedWidth = GLOW_COVER_SEG_MIN_WIDTH;

            /// Whether the current config's segments are better baked straight
            /// into @c buffer - no segments, segments so short their table
            /// would be nearly as wide as the main one, or a fill program that
            /// would not build. Set by @ref OnConfigChanged.
            bool segWantedDirect = true;

            /// Whether @c buffer's .b / .a are baked directly (true) or copied
            /// from @c segBuffer (false): the mode the table is IN, which
            /// @ref ensureGlowCoverBuffer moves to @c segWantedDirect, marking
            /// every segment piece dirty when it changes.
            bool segDirect = true;

            /// The fill program failed to build: segments are baked directly
            /// for the life of the renderer.
            bool fillUnavailable = false;

            /// Index into the glow coverage table's format lists of the best
            /// format the driver has not refused: the tier ResizeInBestFormat
            /// resumes from, one for both lists of the MAIN table. Advances
            /// only past a refusal a lower tier survives (I116) - see
            /// @ref ensureGlowCoverBuffer.
            size_t format = 0;

            /// The same for the segment table (@c segBuffer), which has its own
            /// tier: a refused RG16F there says nothing about the main table.
            size_t segFormat = 0;

            /// Which pieces of @c mGlowCover.buffer have to be re-baked: bit 2b is
            /// band b's straight, bit 2b + 1 its corner, all eight when the shape
            /// moves. NOT set on every config change, as the emission table's
            /// flag used to be: the bake
            /// reads the two light blocks (the arcs and the effective segments),
            /// the rect's width, height, corner radius and winding, and the glow
            /// radius - every one of them in @ref RenderGlowCoverPass or the
            /// blocks it binds - so @ref OnConfigChanged gates it on exactly
            /// those, as the light blocks once were gated. The bake is the costly
            /// pass (0.14-0.27 ms on an AMD Radeon Pro 5300M), and "any change"
            /// re-ran it every frame under an intensity or colour animation, or an
            /// animation of another LAYER's fields, none of which it reads.
            ///
            /// Per PIECE because each piece's texels integrate the lights over that
            /// piece alone: a changed arc or segment dirties only the pieces its
            /// old and new supports reach (GetGlowCoverDirtyArcPieces,
            /// GetGlowCoverDirtySegmentPieces), so a segment
            /// travelling along one straight re-bakes that band rather than the
            /// table - 1.18-1.91x on such frames on an Apple M2 Pro
            /// (neon-perf-plan.md, item 5). The shape, the winding and the
            /// glow radius dirty all eight, as do the brightest arc's intensity
            /// and any light covering the whole ring.
            ///
            /// Accumulated, never assigned, because OnConfigChanged can run more than once between frames, and
            /// cleared only by the bake - so a change made while the bake is
            /// skipped (a ring lit uniformly) is still pending when it next runs.
            /// Also set whole by @ref ensureGlowCoverBuffer on a fresh allocation.
            /// Never depends on time. Starts with every piece - the buffer holds
            /// undefined texels until the first bake.
            ///
            /// And per LIGHT TYPE: a piece's arc channels (.r / .g) depend on the
            /// arcs and the geometry alone, its segment channels (.b / .a) on the
            /// segments alone. So the two kinds keep separate masks, and the bake
            /// integrates and writes only the kind a piece needs - arcs animating
            /// over still segments no longer re-integrate every segment's bell
            /// in each dirty piece (1.35 -> 0.36 ms of bake with 4 + 4 on an AMD
            /// Radeon Pro 5300M). The geometry dirties both.
            uint32_t dirtyArcPieces = 0xFFu;     ///< Pieces whose arc channels need a bake; GLOW_COVER_ALL_PIECES.
            uint32_t dirtySegmentPieces = 0xFFu; ///< Pieces whose segment channels need a bake, likewise.

            /// Seconds of frame time @c mGlowCover.buffer has gone unread - the ring
            /// lit uniformly, or the layer off. @ref Update releases the table at
            /// GLOW_COVER_RELEASE_SECONDS (neon-perf-plan.md item 10).
            float unreadSeconds = 0.0f;

            ProducedImage produced; ///< Marked drawn by @ref RenderGlowCoverPass; nothing reads it yet.
        } GlowCoverTable;

        /// Pass 1a's target and its state: the gather buffer, the format the
        /// driver gave it, and what it last drew.
        typedef struct GatherTarget
        {
            /// The gather pass's target, at GetGatherScale -
            /// coarser than @c mScaled for any rect much bigger than a
            /// thumbnail - over the gather quad's box (@c mGatherBounds) clipped
            /// to the viewport: the gathered colour and arc coverage, plus a
            /// second attachment for the segments' only when there are segments,
            /// RGBA16F where the driver renders to it and RGBA8 where not. Read by
            /// pass 1 and the edge ring; released when the layer is disabled.
            Framebuffer buffer{"NeonRenderer.Gather"};

            /// Index into the gather buffer's format list (GATHER_FORMATS) of the
            /// best format the driver has not refused: the tier
            /// ResizeInBestFormat resumes from, kept here because the buffer is
            /// released and cannot record it. Only ever advances.
            size_t format = 0;
            GatherCache cache; ///< What @c buffer holds - see @ref GatherCache.
            ProducedImage produced; ///< Marked drawn by @ref RenderGatherPass: the gather's version, which pass 1b's key names.
        } GatherTarget;

        /// The glow's hue-invariant field (pass 1f, read by 1c): its buffer,
        /// the schedule it is baked and read on, and how the composite finds
        /// its texels.
        typedef struct GlowField
        {
            /// The hue-invariant field (pass 1f): Fa, R16F - or Fa and Fs, RG16F,
            /// with segments (GetFieldFormat, D3) - over a region of its own, the
            /// glow quad's box as whole texels of the reduced buffer's grid
            /// (GetFieldRegion): the reduced buffer covers the whole viewport,
            /// and a field that size would fail FIELD_MIN_FILL for any rect
            /// smaller than the screen. Released with the
            /// conditions that want it - see OnConfigChanged - and never allocated
            /// for a config that cannot use it (a hue that does not rotate with
            /// the intensity still).
            Framebuffer buffer{"NeonRenderer.Field"};

            /// When @c mGlowField.buffer is baked and read - see @ref LazyBake.
            LazyBake schedule;

            /// What the schedule last saw: @ref NeonRectState::makeFieldKey. A
            /// frame whose key differs invalidates the schedule, which is how a
            /// config change that moves what the field is a function of makes
            /// the next bake wait a frame for the config to hold.
            PassCache keys;

            /// How pass 1c finds a fragment's texel of the field it was baked as -
            /// floor((vPos - origin) * texelScale), both in vPos's scaled
            /// rect-local px: the field region's origin, and the reduced buffer's
            /// texels per scaled px, which the field shares.
            /// Recorded by the bake, from the region it drew (@ref BufferRegion),
            /// and uploaded as @c uFieldOrigin / @c uFieldTexelScale.
            glm::vec2 origin{0.0f};     ///< The region's lower-left corner, scaled rect-local px.
            glm::vec2 texelScale{1.0f}; ///< Texels per scaled px: 1 but on an axis capped to the viewport, whose texel count is truncated.

            ProducedImage produced; ///< Marked drawn by @ref RenderFieldPass; nothing reads it yet.
        } GlowField;

        /// The edge ring's field (pass 1r, read by 2r): its buffer, how the
        /// ring's pixels are packed into it, and the schedule it is baked and
        /// read on.
        typedef struct RingField
        {
            /// The edge ring's field (pass 1r): Fa, R16F - Fa and Fs, RG16F, with
            /// segments - at full resolution over the ring alone, packed as
            /// @c mRingField.layout. Only for a config @ref Render finds eligible
            /// (a colour-stop alpha time cannot move). Released with the conditions
            /// that want it - see OnConfigChanged.
            Framebuffer buffer{"NeonRenderer.RingField"};
            RingFieldLayout layout{}; ///< The packing it was baked with.

            /// The layout's box as one quad, FULL-RES rect-local px, a pixel
            /// past it each side: what pass 1r draws for every strip, so each
            /// strip's viewport alone decides which texels are baked - all of
            /// them. Uploaded with each bake; see @ref RenderRingFieldPass for
            /// why not the ring's own mesh.
            Mesh box{"NeonRenderer.RingFieldBox"};

            /// When @c mRingField.buffer is baked and read - see @ref LazyBake.
            LazyBake schedule;

            /// What the schedule last saw: @ref NeonRectState::makeRingFieldKey.
            PassCache keys;

            ProducedImage produced; ///< Marked drawn by @ref RenderRingFieldPass; nothing reads it yet.
        } RingField;

        /// What @ref RenderOffscreen leaves for @ref Render in the same frame:
        /// whether the composites draw, and the maps they read the offscreen
        /// buffers through.
        typedef struct FrameState : FrameCore
        {
            bool linear = false; ///< The reduced buffer holds linear emission.
            UVMap gridUV;        ///< Full-res rect-local px to the viewport grid's uv, where the shared buffer is.
            bool glowReady = false;       ///< Every offscreen pass the composites read succeeded: the blit and the ring draw.
            UVMap scaledUV;               ///< Full-res rect-local px -> the reduced buffer's uv, for the blit.
            UVMap gatherUVFull;           ///< Full-res rect-local px -> the gather buffer's uv, for the ring.
            LazyBake::Decision ringField; ///< Whether the ring composites its field (P2r) and at what gain.
            float huePhase = 0.0f;        ///< The hue's phase this frame (mHuePhase), for the ring's uHuePhase.
        } FrameState;

        /// Whether pass 1b's buffer (@c mScaled) still holds exactly what this
        /// frame's pass 1b would draw into it, so @ref Render can skip the
        /// pass and never leave the caller's framebuffer.
        ///
        /// @par The key
        /// @ref NeonRectState::makeShadeKey: every uniform the shading is
        /// handed (@ref NeonShadeUniforms - one list that both uploads and
        /// keys them), the map onto the gather buffer, the layout and window
        /// it writes, the viewport, and a stamp for every resource it reads or
        /// writes: the three LUTs, the three light blocks, the glow coverage
        /// table, the gather buffer, the glow quad's mesh, and the shared
        /// buffer itself (its id and version, which a release moves). So a
        /// change of anything pass 1b reads misses, by whichever path it
        /// arrives - a config change, a LUT re-baked by a colour cross-fade,
        /// a rect removed and added back, a viewport change and back - and a
        /// change of anything it does not read (another layer's config, an
        /// opaque fill's cutoffs) hits. It used to be a flag cleared on ANY
        /// change to the neon's config or the geometry, which was wide on
        /// purpose, and failed the other way round: an input that moved with
        /// no config change was not cleared.
        ///
        /// @par Exactness
        /// Committed inexact when the buffer holds the field's composite
        /// rather than the shading (I56: the frame the intensity stops on
        /// redraws pass 1b exactly), so it is never reused.
        ///
        /// @par Honoured
        /// Only on a frame whose emission table is current (@ref
        /// isEmissionTableStale), whose glow coverage table needs no bake, and
        /// whose gather would be held (the key and the quad covered): those
        /// draw before this key is read, so they are predicted, not named.
        /// Byte-identical. With the gather's own skip in place, a still frame
        /// without this is 4.2x slower at scale 0.5 (3.1-5.5x across
        /// neon-scale-check's twelve scenes), 10.3x at 1.0 and 2.1x at 0.125
        /// (AMD Radeon Pro 5300M, 1920 x 1080, 2026-10-08). First built as
        /// neon-perf-plan.md item 4.
        typedef struct OffscreenState
        {
            PassCache cache; ///< The key pass 1b last drew under.
        } OffscreenState;

        /// What @ref PrepareOffscreen decided and the later stages carry out:
        /// the locals the offscreen phase used to hold across its passes. Reset
        /// by every PrepareOffscreen; @c active false (the layer off, or
        /// opaqueOnly) makes every later stage do nothing.
        typedef struct OffscreenPlan
        {
            bool active = false;
            bool glowReady = false;      ///< Still true while every pass so far succeeded.
            bool enteredGlow = false;    ///< glowReady when the passes began: the target restore's condition.
            bool emissionStale = false;
            bool glowCoverStale = false;
            bool gatherKeyBuilt = false;
            bool reuseOffscreen = false;
            float scale = 1.0f;
            float huePhase = 0.0f;
            glm::ivec2 viewport{0, 0};
            glm::vec2 centerFull{0.0f, 0.0f};
            glm::mat4 scaledProj{1.0f};
            BufferRegion scaledRegion;
            BufferRegion fieldRegion;
            glm::ivec4 glowWindow{0, 0, 0, 0};
            ReducedLayout layout;
            LazyBake::Decision field;
            LazyBake::Decision ringField;
            UVMap gatherUV;
            UVMap gatherUVFull;
            UVMap scaledUV;
        } OffscreenPlan;
    }
}

#endif
