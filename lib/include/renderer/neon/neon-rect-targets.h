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
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace EdgeLighting
{
    /// Whether an upload of @p floatCount floats from @p data can be skipped: the
    /// buffer still holds data (not before the first upload or after a context
    /// loss) and @p last is byte-identical. Never a hash: a collision would leave a
    /// stale mesh on screen.
    inline bool MeshUploadIsRedundant(const std::vector<float> &last, bool bufferHoldsData, const float *data,
                                      size_t floatCount)
    {
        if (!bufferHoldsData || last.size() != floatCount)
        {
            return false;
        }
        return floatCount == 0 || std::memcmp(last.data(), data, floatCount * sizeof(float)) == 0;
    }

    /// What one rect keeps per pass - meshes, caches, schedules, offscreen
    /// targets and the frame's plan - as @ref NeonRectState's members.
    namespace NeonDetail
    {
        /// A vertex array and how many vertices it holds: every quad and
        /// @ref Annulus a rect draws (@c mGlowMesh, @c mFillMesh, @c mRingMesh,
        /// @c mBlitMesh, @c mGatherMesh). Triangles, one @c vec2 per vertex at
        /// attribute 0, in rect-local px of the pass that draws it - SCALED for the
        /// glow and gather quads, FULL-RES for the fill, ring and blit. The format is
        /// declared once, by @ref NeonInstance::Initialize; the geometry builders
        /// (@ref NeonInputs) re-upload a mesh when its bounds move. A @c count of 0
        /// is how a builder says there is nothing to draw (an empty blit area, a
        /// fill a clear stands in for), and the passes skip on it.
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
            /// (@ref MeshUploadIsRedundant).
            void Upload(const float *data, size_t floatCount);
            /// Draw @c count vertices as triangles. Binds the vertex array and
            /// nothing else: the caller has its program in use and its uniforms,
            /// the transform among them, uploaded.
            void Draw();

            VertexArray vertexArray; ///< The VAO and its one VBO.
            Stamp stamp;             ///< Bumped by every @ref Upload "Upload": which vertices the mesh holds. A Mesh is never released, only replaced whole, and its stamp goes with it.
            int count = 0;           ///< Vertices in it; 0 when there is nothing to draw.
            std::vector<float> last; ///< The last upload's floats, for @ref Upload's identical-vertices skip.
        } Mesh;


        /// What pass 1a last drew into @c mGather.buffer. The key
        /// (@ref NeonRectState::makeGatherKey) is everything the pass reads but its
        /// quad: the emission table's stamp, the sample block's version, the scaled
        /// shape, the sample and attachment counts, and the viewport and rect centre,
        /// which place the texel grid. The quad is covered by @c bounds instead, so
        /// an animation of the glow's reach settles on its widest quad and stops
        /// gathering. Held while the key hits, the buffer is allocated and @c bounds
        /// covers this frame's quad (AnnulusCovers); within 1 level of a fresh
        /// gather, not byte-identical.
        /// @warning An input added to @ref NeonPasses::RenderGatherPass belongs in
        /// makeGatherKey, or a frame that input alone moved draws stale.
        typedef struct GatherCache
        {
            PassCache key;       ///< What it was drawn from. Inexact after a failed gather.
            Annulus bounds;      ///< The quad it covered, as @c mGatherBounds was then.
            BufferRegion region; ///< The region it was laid out over (GetBufferRegion).
        } GatherCache;

        /// When a field is baked and when it is used: one schedule type for the
        /// glow's field (@c mGlowField.schedule) and the ring's
        /// (@c mRingField.schedule), so the two cannot drift apart. Only a config
        /// that has held for a frame is baked (@c settled) - except on the first
        /// frame a config the field can serve is drawn, which bakes while still
        /// shading directly, so every program's first-draw stall lands on one
        /// frame. An intensity moving below the one baked at is served scaled
        /// (@c Decision::gain = I / I0); the frame it stops on bakes again.
        /// @ref NeonInstance::PrepareOffscreen calls @ref LazyBake::Invalidate
        /// when the field's key (makeFieldKey / makeRingFieldKey) misses, then
        /// @ref LazyBake::Decide, then @ref LazyBake::OnBaked after a bake; a
        /// failed program or bake sets @c unavailable for good. The decision
        /// table, the state diagram and the measurements:
        /// docs/pages/cpp-design.html, section 11.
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
            /// not built before this frame. See the table in cpp-design.html. Records the
            /// viewport and the upload count, and may set @c settled; the bake
            /// itself is recorded by @ref OnBaked.
            Decision Decide(const glm::ivec2 &frameViewport, uint64_t frameGradientVersion, bool firstFrame,
                            float frameIntensity, bool intensityMoving);

            /// What the field is a function of changed: the buffer is stale, and the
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

        /// The two limits a neon.frag program shades within, as a pair: the quad's
        /// fade margin and the corner-arc skip, in the px of the pass that draws.
        /// One for pass 1b and its field's bake, scaled (@c mGlowLimits), one for
        /// the edge ring and its field's bake, at scale 1.0 (@c mRingLimits) - both
        /// set by @ref NeonInputs::SetupGeometry and handed to
        /// @ref NeonPasses::UploadNeonUniforms together.
        typedef struct ShadeLimits
        {
            float quadMargin = 0.0f; ///< uQuadMargin: the draw quad's margin past the rect edge; the shader fades the bloom out by here.
            float cornerSkip = 0.0f; ///< uCornerSkip: a corner arc is skipped whole this far from its circle - see GetCornerSkip.
        } ShadeLimits;

        /// The two light blocks - the segments and the arcs - Read by the emission
        /// pre-pass, the coverage bake and every neon.frag program; packed by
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
            /// neon-emission.frag for the row packing), is this rect's two rows of
            /// the renderer's atlas (@c mAtlas, rows 2 * index and one on). Written
            /// by @ref NeonPasses::DrawEmissionSlice and read by the gather with
            /// texelFetch. Rebuilt only when
            /// @ref NeonRectState::isEmissionTableStale says its inputs moved - the
            /// atlas is allocated once and nothing else writes the slice, so its
            /// contents survive between frames. The key is what the pass BINDS
            /// (uNumSamples, the LUTs' and blocks' versions) and the hue phase, not
            /// a list of config fields: add an input to DrawEmissionSlice and it
            /// belongs in makeEmissionKey.
            PassCache cache; ///< The key the slice was baked under (@ref NeonRectState::makeEmissionKey). Invalid until the first bake.
            ProducedImage produced; ///< Marked drawn by @ref NeonPasses::DrawEmissionSlice "DrawEmissionSlice": the slice's version, which the gather's key names.
        } EmissionTable;

        /// Pass 0b's target and its state: the glow coverage table, the format
        /// the driver gave it, which of its pieces need a bake, and how long
        /// it has gone unread.
        typedef struct GlowCoverTable
        {
            /// The glow coverage table: four bands of GLOW_COVER_ROWS, each one straight
            /// and one corner sharing @c layout's columns (GetGlowCoverSplit) - per
            /// piece of the emitter, how lit the arcs and segments make it as each layer
            /// sees it (neon-glow-cover.frag, laid out in neon-pieces.glsl). Read by
            /// every neon.frag program, one fetch per piece. Allocated on the first
            /// frame that bakes it (never for a uniformly lit ring), two channels
            /// without segments; released with the layer or after
            /// GLOW_COVER_RELEASE_SECONDS unread. Lengths are ratios, so every
            /// resolution scale shares it.
            Framebuffer buffer{"NeonRenderer.GlowCover"};

            /// The column layout @c buffer was allocated at and is baked and
            /// read through - see @ref GlowCoverLayout for why it lives here
            /// rather than being derived at each use. Set by
            /// @ref NeonInstance::ensureGlowCoverBuffer with the allocation.
            GlowCoverLayout layout;

            /// The width the current config wants (GetGlowCoverWidth), set by
            /// @ref NeonInstance::OnConfigChanged and applied by
            /// @ref NeonInstance::ensureGlowCoverBuffer, which keeps a wider table
            /// within two GLOW_COVER_WIDTH_STEPs of it rather than reallocate.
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
            /// @ref NeonInstance::OnConfigChanged and applied by
            /// @ref NeonInstance::ensureGlowCoverBuffer with the main table's
            /// hysteresis.
            int segWantedWidth = GLOW_COVER_SEG_MIN_WIDTH;

            /// Whether the current config's segments are better baked straight
            /// into @c buffer - no segments, segments so short their table
            /// would be nearly as wide as the main one, or a fill program that
            /// would not build. Set by @ref NeonInstance::OnConfigChanged.
            bool segWantedDirect = true;

            /// Whether @c buffer's .b / .a are baked directly (true) or copied from
            /// @c segBuffer (false): the mode the table is IN, which
            /// @ref NeonInstance::ensureGlowCoverBuffer moves to
            /// @c segWantedDirect, marking every segment piece dirty when it
            /// changes.
            bool segDirect = true;

            /// The fill program failed to build: segments are baked directly
            /// for the life of the renderer.
            bool fillUnavailable = false;

            /// Index into the glow coverage table's format lists of the best
            /// format the driver has not refused: the tier ResizeInBestFormat
            /// resumes from, one for both lists of the MAIN table. Advances
            /// only past a refusal a lower tier survives - see
            /// @ref NeonInstance::ensureGlowCoverBuffer.
            size_t format = 0;

            /// The same for the segment table (@c segBuffer), which has its own
            /// tier: a refused RG16F there says nothing about the main table.
            size_t segFormat = 0;

            /// Which pieces need a bake, per light type: bit 2b is band b's
            /// straight, 2b + 1 its corner. A piece's arc channels (.r / .g) depend
            /// on the arcs and the geometry, its segment channels (.b / .a) on the
            /// segments, so the bake integrates and writes only the kind a dirty
            /// piece needs. Set by @ref NeonInstance::OnConfigChanged from exactly
            /// what the bake reads (the light blocks, width, height, corner radius,
            /// winding, glow radius), a changed light dirtying only the pieces its
            /// old and new supports reach (GetGlowCoverDirtyArcPieces,
            /// GetGlowCoverDirtySegmentPieces); the geometry, the brightest arc's
            /// intensity and a full-ring light dirty all eight. Accumulated across
            /// config changes and cleared only by the bake, so a change made while
            /// the bake is skipped stays pending; set whole on a fresh allocation.
            /// Never time.
            uint32_t dirtyArcPieces = 0xFFu;     ///< Pieces whose arc channels need a bake; GLOW_COVER_ALL_PIECES.
            uint32_t dirtySegmentPieces = 0xFFu; ///< Pieces whose segment channels need a bake, likewise.

            /// Seconds of frame time @c mGlowCover.buffer has gone unread - the
            /// ring lit uniformly, or the layer off. @ref NeonInstance::Update
            /// releases the table at GLOW_COVER_RELEASE_SECONDS.
            float unreadSeconds = 0.0f;

            ProducedImage produced; ///< Marked drawn by @ref NeonPasses::RenderGlowCoverPass; nothing reads it yet.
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
            ProducedImage produced; ///< Marked drawn by @ref NeonPasses::RenderGatherPass "RenderGatherPass": the gather's version, which pass 1b's key names.
        } GatherTarget;

        /// The glow's hue-invariant field (pass 1f, read by 1c): its buffer,
        /// the schedule it is baked and read on, and how the composite finds
        /// its texels.
        typedef struct GlowField
        {
            /// The hue-invariant field (pass 1f): Fa, R16F - or Fa and Fs, RG16F,
            /// with segments (GetFieldFormat) - over a region of its own, the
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

            ProducedImage produced; ///< Marked drawn by @ref NeonPasses::RenderFieldPass; nothing reads it yet.
        } GlowField;

        /// The edge ring's field (pass 1r, read by 2r): its buffer, how the
        /// ring's pixels are packed into it, and the schedule it is baked and
        /// read on.
        typedef struct RingField
        {
            /// The edge ring's field (pass 1r): Fa, R16F - Fa and Fs, RG16F, with
            /// segments - at full resolution over the ring alone, packed as
            /// @c mRingField.layout. Only for a config @ref NeonInstance::Render
            /// finds eligible (a colour-stop alpha time cannot move). Released with
            /// the conditions that want it - see OnConfigChanged.
            Framebuffer buffer{"NeonRenderer.RingField"};
            RingFieldLayout layout{}; ///< The packing it was baked with.

            /// The layout's box as one quad, FULL-RES rect-local px, a pixel past
            /// it each side: what pass 1r draws for every strip, so each strip's
            /// viewport alone decides which texels are baked - all of them.
            /// Uploaded with each bake; see @ref NeonPasses::RenderRingFieldPass
            /// for why not the ring's own mesh.
            Mesh box{"NeonRenderer.RingFieldBox"};

            /// When @c mRingField.buffer is baked and read - see @ref LazyBake.
            LazyBake schedule;

            /// What the schedule last saw: @ref NeonRectState::makeRingFieldKey.
            PassCache keys;

            ProducedImage produced; ///< Marked drawn by @ref NeonPasses::RenderRingFieldPass; nothing reads it yet.
        } RingField;

        /// What @ref NeonInstance::RenderOffscreen leaves for
        /// @ref NeonInstance::Render in the same frame: whether the composites
        /// draw, and the maps they read the offscreen buffers through.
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

        /// Whether @c mScaled still holds exactly what this frame's pass 1b would
        /// draw, so the pass is skipped and the frame never leaves the caller's
        /// framebuffer. The key (@ref NeonRectState::makeShadeKey) is every uniform
        /// the shading is handed (@ref NeonShadeUniforms, the list that also uploads
        /// them), the gather map, the layout, window and viewport, and the stamp of
        /// every resource it reads or writes, @c mScaled included - so a change
        /// misses by whatever path it arrives, and one pass 1b does not read hits.
        /// The tables drawn earlier in the frame are predicted, not named. Committed
        /// inexact when the buffer holds the field's composite, which is never
        /// reused. Byte-identical.
        typedef struct OffscreenState
        {
            PassCache cache; ///< The key pass 1b last drew under.
        } OffscreenState;

        /// What @ref NeonInstance::PrepareOffscreen decided and the later stages
        /// carry out. Reset by every PrepareOffscreen; @c active false (the layer off,
        /// or opaqueOnly) makes every later stage do nothing.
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
