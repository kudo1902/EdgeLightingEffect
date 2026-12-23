#ifndef _EDGE_LIGHTING_NEON_INSTANCE_H_
#define _EDGE_LIGHTING_NEON_INSTANCE_H_

#include "renderer/base-renderer.h"
#include "renderer/neon-batch-block.h"
#include "renderer/neon-programs.h"
#include "renderer/neon-shade-uniforms.h"
#include "renderer/neon-tuning.h"
#include "animation/clock.h"
#include "core/scaled-target.h"
#include "core/shared-buffer.h"
#include "gl/shader-program.h"
#include "gl/uniform-buffer.h"
#include "gl/vertex-array.h"
#include "gl/framebuffer.h"
#include "gl/pass-key.h"
#include "gl/version-stamp.h"
#include "renderer/span-atlas-lut.h"
#include "renderer/gradient-ring-lut.h"
#include <glm/glm.hpp>
#include "gl/gl-state.h"
#include <cstdint>
#include <string>
#include <vector>

namespace EdgeLighting
{
    /// Value types @ref NeonInstance's members share with the helpers in its
    /// .cpp. Not part of the library's API.
    namespace NeonDetail
    {
        /// The emission table of every rect, in one texture (C2a): two rows a
        /// rect, rect i's at rows 2i and 2i + 1, NEON_MAX_LOOP_SAMPLES wide and
        /// two rows for each of MAX_NEON_RECTS rects. Owned by NeonRenderer and
        /// allocated once, in its Initialize, in one format tier for all of
        /// them; each instance draws its own two rows through a viewport and
        /// reads them with an integer row offset (neon-emission.frag's
        /// uSliceRow, neon-gather.frag's uEmissionRow). The atlas is never
        /// cleared: a slice an instance does not redraw keeps its texels,
        /// exactly as its own table did.
        typedef struct EmissionAtlas
        {
            Framebuffer buffer{"NeonRenderer.EmissionAtlas"};
        } EmissionAtlas;

        /// A rectangular annulus: an axis-aligned box with a smaller box cut out
        /// of its middle, both centred on the rect.
        ///
        /// @verbatim
        ///                outer.x
        ///            |<---------->|
        ///   +-------------------------+  ---
        ///   |     +-------------+     |   ^
        ///   |     |    hole     |     |   | outer.y
        ///   |     |      +      |     |   v       + = the rect's centre
        ///   |     |             |     |  ---
        ///   |     +-------------+     |
        ///   +-------------------------+
        ///         |<--->| hole.x
        /// @endverbatim
        ///
        /// @par Coordinates
        /// Both fields are HALF-EXTENTS in FULL-RES px, measured from the rect's
        /// centre: the box spans @c -outer to @c +outer and the hole @c -hole to
        /// @c +hole on each axis. An annulus carries no position of its own, and
        /// being symmetric it reads the same with y up or y down. To place one
        /// in the caller's framebuffer, add the rect's centre there -
        /// @c centerFull in @ref NeonInstance::Render, viewport px from the
        /// lower-left corner, y up - so the box covers
        /// <tt>centerFull - outer</tt> to <tt>centerFull + outer</tt>, as
        /// GetBufferRegion and NeonGeometry::ComputeRingFieldLayout do.
        ///
        /// @par Empty parts
        /// A hole of 0 on EITHER axis means there is none - a hole with no
        /// width or no height cuts nothing - so the annulus is the whole box.
        /// That is how PushAnnulus draws it and how AnnulusCovers compares two.
        /// An outer box of 0 on either axis is empty: PushAnnulus draws
        /// nothing.
        ///
        /// @par Units of what is built from it
        /// An annulus is in full-res px whichever pass draws it, so any two
        /// compare directly. A mesh built from one is in its own pass's space: the
        /// edge ring's and the blit's in full-res rect-local px, the same
        /// units, but the gather's and the glow quad's in SCALED px - which is
        /// why setupRingGeometry pushes the gather quad as
        /// <tt>outer * scale</tt> while @c mGatherBounds keeps the full-res
        /// values.
        ///
        /// Used for @c mGlowBounds (pass 1b's quad, the hole where the glow
        /// cannot reach - @ref NeonInstance::setupGeometry), @c mRingBounds (the
        /// edge ring's band) and @c mGatherBounds (the gather quad, also cached
        /// in @c GatherCache::bounds) - the last two built by
        /// @ref NeonInstance::setupRingGeometry.
        typedef struct Annulus
        {
            glm::vec2 outer{0.0f}; ///< The box's half width and half height, full-res px from the rect's centre.
            glm::vec2 hole{0.0f};  ///< The hole's half width and half height, the same; 0 on an axis where it has none.
        } Annulus;

        /// The part of the frame an offscreen buffer covers, and how many texels
        /// it takes to cover it. The gather buffer and the glow's field cover a
        /// region round the rect, so a rect smaller than the screen holds a
        /// fraction of a viewport-sized buffer; the reduced buffer covers the
        /// whole viewport, as the neon's shared buffer (GetViewportRegion).
        ///
        /// @verbatim
        ///                 origin + size
        ///   +----------------+
        ///   |   region       |    texels.x * texels.y texels,
        ///   |      +         |    each 1 / scale full-res px
        ///   |    centre      |    on a side
        ///   +----------------+
        ///   origin
        /// @endverbatim
        ///
        /// @par Coordinates
        /// @c origin and @c size are rect-local FULL-RES px: measured from the
        /// rect's centre, y up, so the region spans @c origin to
        /// <tt>origin + size</tt>. In the caller's framebuffer (viewport px
        /// from its lower-left corner, y up) that is <tt>centerFull +
        /// origin</tt> to <tt>centerFull + origin + size</tt>. @c texels is the
        /// buffer's own size - what its Framebuffer is allocated at.
        ///
        /// @par The texel grid
        /// Three builders, one rule: a texel grid anchored to the viewport's
        /// corner, so a moving rect reads the same texel centres.
        ///   - GetViewportRegion, the reduced buffer: the whole viewport,
        ///     @c size the viewport and @c texels <tt>floor(viewport *
        ///     scale)</tt>.
        ///   - GetSubWindow and GetWindowRegion, the glow's field: a window of
        ///     whole texels of that grid holding a box (the glow quad's), so
        ///     pass 1c writes each texel of the reduced buffer from the field
        ///     texel under it.
        ///   - GetBufferRegion, the gather buffer: a box's half-extents (an
        ///     @ref Annulus's @c outer) at a scale, clipped to the viewport and
        ///     grown past its edge by the bilinear footprint, the corner
        ///     snapped to the scale's pitch so texel centres sit at <tt>(i +
        ///     0.5) / scale</tt> from the viewport's corner; @c size is
        ///     <tt>texels / scale</tt>, and never capped at the viewport.
        /// The two regions round their texel count up to REGION_ALLOC_STEP, so
        /// a moving or resizing rect does not reallocate the buffer every
        /// frame.
        ///
        /// @par Drawing and reading one
        /// A pass draws a region through GetRegionProjection(region, scale), the
        /// ortho from SCALED rect-local px onto it, into a buffer of @c texels.
        /// Its readers find it through a @ref UVMap from GetRegionUVMap. Held by
        /// @c GatherCache::region, so a gather that is still current is read
        /// through the region it was drawn over.
        typedef struct BufferRegion
        {
            glm::vec2 origin{0.0f}; ///< The lower-left corner, rect-local full-res px (from the rect's centre, y up).
            glm::vec2 size{0.0f};   ///< The extent, full-res px.
            glm::ivec2 texels{0};   ///< The buffer's size in texels.
        } BufferRegion;

        /// How the ring's pixels are packed into @c mRingField.buffer. The ring
        /// is an axis-aligned annulus (setupRingGeometry's PushAnnulus), so a
        /// box of pixels minus a hole: its bottom and top strips are stored as
        /// they are, one above the other, and its left and right strips
        /// TRANSPOSED above those, so each runs along the atlas's width. Every
        /// texel sits on one of the viewport's pixels, so the composite reads
        /// the texel of its own pixel.
        /// neon-ring-field.frag reads this layout and
        /// @ref renderRingFieldPass bakes it: change the three together.
        ///
        /// @par The box and its strips
        /// In box px, y up, with @c hole = (x0, y0, x1, y1):
        /// @verbatim
        ///   size.y +-------------------------+
        ///          |          top            |
        ///       y1 +------+-----------+------+
        ///          |      |           |      |
        ///          | left |   hole    | right|
        ///          |      |           |      |
        ///       y0 +------+-----------+------+
        ///          |         bottom          |
        ///        0 +-------------------------+
        ///          0      x0          x1     size.x
        /// @endverbatim
        ///
        /// @par The atlas
        /// The same strips in texels, y up; the side strips transposed, so a
        /// column of the box becomes a row of the atlas:
        /// @verbatim
        ///   atlas.y +----------------+
        ///           | right, x <-> y |   x1 .. size.x as rows, y0 .. y1 along
        ///    rows.y +----------------+
        ///           | left,  x <-> y |   0 .. x0 as rows, y0 .. y1 along
        ///    rows.x +----------------+--------+
        ///           |          top            |
        ///        y0 +-------------------------+
        ///           |         bottom          |
        ///         0 +-------------------------+
        /// @endverbatim
        /// So <tt>rows.x = y0 + (size.y - y1)</tt>, <tt>rows.y = rows.x +
        /// x0</tt>, and the atlas is <tt>max(size.x, y1 - y0)</tt> wide by
        /// <tt>rows.y + (size.x - x1)</tt> tall - with no hole the side strips
        /// are empty and it is just the box. About 0.27 MB of R16F for a
        /// 960 x 540 rect at 1080p, against 1.06 MB as the plain box.
        ///
        /// @par Finding a pixel's texel
        /// The composite takes its box pixel <tt>q = floor(vPos - origin)</tt>
        /// and, by the first strip that holds it:
        ///   - bottom, <tt>q.y < y0</tt>: texel @c q;
        ///   - top, <tt>q.y >= y1</tt>: <tt>(q.x, q.y - y1 + y0)</tt>;
        ///   - left, <tt>q.x < x0</tt>: <tt>(q.y - y0, rows.x + q.x)</tt>;
        ///   - right: <tt>(q.y - y0, rows.y + q.x - x1)</tt>.
        ///
        /// @par Built
        /// By NeonGeometry::ComputeRingFieldLayout from @c mRingBounds, every frame the
        /// ring's field can serve; kept in @c mRingField.layout only on a frame
        /// that bakes, since the composite has to read the layout the field was
        /// baked with. The box is every pixel whose centre the ring's outer box
        /// can reach, plus a pixel of slack each side, clipped to the viewport.
        /// The hole is CONSERVATIVE - only pixels whose centre lies more than a
        /// pixel inside the ring's hole - so every pixel the ring can draw falls
        /// in a strip; with no such pixel (a hole of a pixel or less) there is
        /// no hole, and the bottom strip is the whole box.
        typedef struct RingFieldLayout
        {
            glm::vec2 origin{0.0f}; ///< The box's lower-left pixel corner, rect-local full-res px - a whole viewport pixel minus centerFull.
            glm::ivec2 size{0};     ///< The box, in px: the ring's outer box, clipped to the viewport.
            glm::ivec4 hole{0};     ///< Box px the ring never draws, [x0, x1) x [y0, y1) as x0, y0, x1, y1.
            glm::ivec2 rows{0};     ///< First atlas row of the left strip and of the right strip.
            glm::ivec2 atlas{0};    ///< The buffer's size, in texels.
        } RingFieldLayout;

        /// Where @c mScaled, the reduced buffer, sits on the viewport's grid
        /// of @c floor(viewport * scale) texels (GetViewportRegion), and what
        /// it holds: the whole grid (@c origin 0, @c texels == @c grid) - the
        /// buffer the shared buffer is, with one rect - or, with several, the
        /// window of it the glow quad writes (GetSubWindow), whole texels of
        /// that grid so every texel centre is where it is in the whole one.
        /// Passes 1b and 1c draw through the GRID's projection with the
        /// viewport shifted by minus @c origin (SharedBuffer::BeginWrite), so
        /// only the target texel moves, by an integer.
        typedef struct ReducedLayout
        {
            glm::ivec2 origin{0};
            glm::ivec2 texels{0};
            glm::ivec2 grid{0};
            bool operator==(const ReducedLayout &o) const
            {
                return origin == o.origin && texels == o.texels && grid == o.grid;
            }
            bool operator!=(const ReducedLayout &o) const { return !(*this == o); }
        } ReducedLayout;

        /// How a reader finds its texel in a buffer that covers a
        /// @ref BufferRegion: per axis, <tt>uv = px * scale + offset</tt>,
        /// where @c px is the reader's own @c vPos - rect-local px, from the
        /// rect's centre, y up.
        ///
        /// @par Which px
        /// A reader's @c vPos is in the space its pass draws in, so the map
        /// depends on the reader as well as the buffer. GetRegionUVMap(region,
        /// pxScale) builds it, @p pxScale being what one of the reader's px is
        /// in full-res px:
        ///   - the resolution scale for a pass drawn in SCALED space - the
        ///     shading (P1b), the field's bake (P1f) and composite (P1c);
        ///   - 1 for a pass drawn in full-res px - the blit (P2b), the edge ring
        ///     (P2c) and its field's bake (P1r) and composite (P2r).
        ///
        /// It sends the region's lower-left corner to uv 0 and its upper-right
        /// corner to uv 1: <tt>scale = 1 / (size * pxScale)</tt>,
        /// <tt>offset = -origin / size</tt>. @ref NeonInstance::Render builds
        /// three a frame - the gather buffer from scaled px, the gather buffer
        /// from full-res px, the reduced buffer from full-res px - and the
        /// shaders take them as @c uGatherUVScale / @c uGatherUVOffset
        /// (neon.frag, neon-field.frag) and @c uUVScale / @c uUVOffset
        /// (neon-blit.frag). The default, all zeros, sends every px to uv 0.
        typedef struct UVMap
        {
            glm::vec2 scale{0.0f};  ///< uv per px of the reader: 1 / (region size * the reader's px scale).
            glm::vec2 offset{0.0f}; ///< uv at px 0, the rect's centre: -origin / size.
        } UVMap;

        /// How the glow coverage table's columns are laid out
        /// (neon-pieces.glsl): its width, and how each band's columns divide
        /// between its straight and its corner. Rows are not here - they are
        /// GLOW_COVER_ROWS, a constant.
        ///
        /// @verbatim
        ///   | overhang | inner | overhang |g| cornerOverhang | shared - inner | cornerOverhang |g|
        ///   |<----------------------------------- width ----------------------------------->|
        /// @endverbatim
        ///
        /// (g a guard texel.) @c inner is per band and per config
        /// (GetGlowCoverSplit); everything here is per TABLE. The shaders take
        /// it as one vec4, @ref AsUniform, and @c width is the texture's own
        /// width, so the forward maps divide by the texture they read.
        ///
        /// @par The invariant
        /// The layout a pass reads with is the one the table was baked with:
        /// it is stored with the table (@c GlowCoverTable::layout), set when
        /// the buffer is allocated, and every upload reads it from there -
        /// never recomputed from the config at read time.
        typedef struct GlowCoverLayout
        {
            int width = GLOW_COVER_MAX_WIDTH;                ///< Columns: the texture's width.
            int overhang = GLOW_COVER_OVERHANG;              ///< A straight's columns past each end.
            int cornerOverhang = GLOW_COVER_CORNER_OVERHANG; ///< A corner's columns either side of its arc.
            int minInterior = GLOW_COVER_MIN_INTERIOR;       ///< The fewest interior columns either piece of a band keeps.

            /// The columns a band's straight interior and corner interior
            /// share, the rest being overhangs and the corner's two guards.
            int Shared() const { return width - 2 - 2 * overhang - 2 * cornerOverhang; }

            /// As the shaders take it (uGlowCoverLayout): columns, a
            /// straight's overhang, a corner's, the shared columns.
            glm::vec4 AsUniform() const
            {
                return glm::vec4(float(width), float(overhang), float(cornerOverhang), float(Shared()));
            }

            bool operator==(const GlowCoverLayout &o) const
            {
                return width == o.width && overhang == o.overhang && cornerOverhang == o.cornerOverhang &&
                       minInterior == o.minInterior;
            }
            bool operator!=(const GlowCoverLayout &o) const { return !(*this == o); }
        } GlowCoverLayout;
    }

    /// What a rect is handed besides its own @ref NeonRectConfig: the inputs
    /// that belong to the LAYER, which @ref NeonRenderer derives from the whole
    /// config and every instance reads the same way. Everything an instance
    /// reads of @c Config is these and its own rect, so a change to another
    /// rect - or to another layer - is invisible to it.
    typedef struct NeonLayerInputs
    {
        /// The layer's switch (@c NeonConfig::enable): the rect draws only when
        /// this AND its own @c NeonRectConfig::enable are on.
        bool enable = false;
        /// The resolution scale every rect draws at (D2): @c NeonConfig::resolutionScale,
        /// the group's own field - one value by type, not "the first rect's".
        /// Every rect's reduced buffer is a window of ONE texel grid anchored to
        /// the viewport (the shared buffer's, and the combine pass's).
        float resolutionScale = 0.5f;
        /// @c DebugConfig::opaqueOnly: the fill alone, for every rect.
        bool opaqueOnly = false;
        /// Whether this rect may honour @c OpaqueMode::ALL (D8): only the
        /// backmost ENABLED rect may, since ALL is a clear of the whole
        /// viewport and on any other rect would wipe every glow and fill drawn
        /// behind it. A rect that may not draws as if its mode were NONE.
        bool fillAllAllowed = true;
        /// Two or more rects draw this frame (the layer on, not opaque-only,
        /// rects enabled), so this rect's reduced buffer is sized to its own
        /// glow window of the viewport grid instead of covering the whole
        /// viewport (plan section 5, step 4). With one rect it stays
        /// viewport-wide: it IS the neon's shared buffer then. Derived by
        /// @ref NeonRenderer, which alone knows the other rects, before any
        /// instance draws; the instance reads it as an input like the rest, so a
        /// change of it re-lays the buffer out and ends every reuse of the
        /// old one (@ref ReducedLayout).
        bool regionBuffers = false;
    } NeonLayerInputs;

    /// The neon half of what an instance's passes read: a rect's config with
    /// the two layer inputs folded in. @c enable is the EFFECTIVE switch (the
    /// layer's AND the rect's) and @c resolutionScale is the layer's. A
    /// library-internal adapter, so the passes keep reading
    /// @c config.neon.intensity and the like exactly as they did when the
    /// config was one flat struct; it derives from @ref NeonRectConfig, so
    /// everything that takes one takes this.
    typedef struct InstanceNeon : NeonRectConfig
    {
        float resolutionScale = 0.5f; ///< The layer's.
        /// The shape's one-sided cut (@c Shape::glowSide / @c glowSideSoftness),
        /// copied here so the ~25 reads of @c config.neon.glowSide in the passes
        /// stay as they were when the side lived on the rect.
        GlowSide glowSide = GlowSide::BOTH;
        float glowSideSoftness = 0.0f;

        bool operator==(const InstanceNeon &o) const
        {
            return NeonRectConfig::operator==(o) && resolutionScale == o.resolutionScale && glowSide == o.glowSide &&
                   glowSideSoftness == o.glowSideSoftness;
        }
        bool operator!=(const InstanceNeon &o) const { return !(*this == o); }
    } InstanceNeon;

    /// What one instance's passes read, in the shape they have always read it:
    /// @c geometry, @c neon and @c debug.opaqueOnly - nothing else of a
    /// @c Config. Built by @ref NeonInstance::OnConfigChanged from its rect and
    /// the @ref NeonLayerInputs.
    typedef struct InstanceConfig
    {
        RectGeometry geometry;
        InstanceNeon neon;
        DebugConfig debug;
    } InstanceConfig;

    /// Which of @ref NeonInstance's skips and reuses to bypass, as bits of
    /// @ref NeonInstance::SetBypass. A VERIFICATION hook, not a host setting:
    /// every bit only makes the renderer redo work it would otherwise have
    /// kept, so a renderer with all of them set draws each frame the way a
    /// fresh one would from the same history - and tools/neon-scale-check
    /// `sequence` drives one beside a plain renderer through random config
    /// sequences, so that a skip key missing an input shows up as a stale
    /// frame. Not in the config, so nothing compares it; 0 (the default) is the renderer as shipped, unchanged.
    ///
    /// The first group are the skips documented EXACT - with only those
    /// active the frame is byte-identical to @c ALL. The second are reuses
    /// documented within a level or two (the held gather region, I55; the
    /// fields' composites, I46 / I52, and their intensity gain, I56).
    ///
    /// The third group, @c SHORTCUTS, are not skips of work done before but
    /// SHORTCUTS: CPU mirrors of shader terms (GetGlowInnerReach,
    /// GetCornerSkip, IsPerimeterUnread, IsGlowCoverUnread) that let the
    /// renderer leave out work it has proved invisible. Each bit turns one
    /// off. They are in NEITHER @c EXACT, @c APPROXIMATE nor @c ALL: with one
    /// set a frame may move by up to a level (the hole, the corner skip) or
    /// by the coverage table's own error (the uniform cover), which
    /// `sequence` would count as a failure. Only `neon-scale-check mirrors`
    /// sets them, and compares a frame drawn with a bit against one without.
    /// Unlike the others they act where the geometry is built and the
    /// uniforms uploaded, so set them BEFORE the first config.
    typedef enum class NeonBypass : uint32_t
    {
        NONE = 0,
        EMISSION = 1u << 0,   ///< P0 every frame (isEmissionTableStale).
        GLOW_COVER = 1u << 1, ///< P0b re-bakes every piece on every frame that reads it (the dirty masks).
        OFFSCREEN = 1u << 2,  ///< P1b never reused (@c mOffscreen.cache).
        CLEAR = 1u << 3,      ///< The shared buffer cleared whole on every write, not windowed (SharedBuffer::BeginWrite).
        REBUILD = 1u << 4,    ///< OnConfigChanged rebuilds everything it gates (samples, quads, fill, segment list, light blocks).
        GATHER = 1u << 5,     ///< P1a never reused from a held region (makeGatherKey, AnnulusCovers).
        GLOW_FIELD = 1u << 6, ///< P1f / P1c never used: P1b shades.
        RING_FIELD = 1u << 7, ///< P1r / P2r never used: P2c shades.
        COMBINE = 1u << 8,    ///< The combined shared buffer redrawn on every frame with two or more rects (NeonRenderer's skip; a bit no instance reads).
        GLOW_HOLE = 1u << 9,           ///< The glow quad has no interior hole (GetGlowInnerReach).
        CORNER_SKIP = 1u << 10,        ///< No corner arc is skipped whole (GetCornerSkip, uCornerSkip).
        PERIMETER_UNREAD = 1u << 11,   ///< uPerimeterUnread always 0 (IsPerimeterUnread).
        GLOW_COVER_UNREAD = 1u << 12,  ///< The coverage table always baked and read (IsGlowCoverUnread).
        FIELD_REBAKE = 1u << 13,       ///< A held field is baked afresh before its composite, on every frame it would be reused (gain 1); not in EXACT / APPROXIMATE / ALL / SHORTCUTS. `sequence`'s field-key check.
        CROSSING_TILES = 1u << 14,     ///< No crossing tiles: where rings cross the drawing ring reads the other rects from their windows. Not in EXACT / APPROXIMATE / ALL / SHORTCUTS: `batch-reference`'s control.
        TILE_REUSE = 1u << 15,         ///< Every rect's crossing tiles redrawn on every summed frame.
        RESOLVE_WINDOWS = 1u << 16,    ///< A resolve that runs sums and tone-maps the whole union, never only the windows that moved.
        SHORTCUTS = 0x1e00u,           ///< GLOW_HOLE | CORNER_SKIP | PERIMETER_UNREAD | GLOW_COVER_UNREAD; not in ALL.
        EXACT = 0x1811fu,     ///< EMISSION | GLOW_COVER | OFFSCREEN | CLEAR | REBUILD | COMBINE | TILE_REUSE | RESOLVE_WINDOWS.
        APPROXIMATE = 0xe0u,  ///< GATHER | GLOW_FIELD | RING_FIELD.
        ALL = 0x181ffu,       ///< EXACT | APPROXIMATE.
    } NeonBypass;

    /// One neon rect: everything that describes ONE rect's glow - its tables,
    /// buffers, meshes, skip keys, hue phase and frame state - and the passes
    /// that draw it. @ref NeonRenderer owns the instances and what they
    /// share (@ref NeonPrograms, the shared-buffer registration); this class
    /// is the whole of the old single-rect renderer, and the account below is
    /// the account of one rect.
    ///
    /// Draws a tight quad over the rect + glow-reach margin and runs one
    /// fragment shader (neon.frag) that composes filament + halo + bloom from
    /// an analytic rounded-box SDF and what the gather pass left in its
    /// buffer.
    ///
    /// The gather (neon-gather.frag) is a loop over
    /// @c NeonRectConfig::numSamples perimeter samples (positions live in a UBO),
    /// run at its own coarse scale, that costs two @c texelFetch calls per
    /// sample into @c uEmission - the table baked by the emission pre-pass -
    /// or ONE where the config carries no segments, since the pre-pass then
    /// writes row 1 as all zeros and the shader takes a second, shorter loop
    /// body. That branch is on a uniform and sits OUTSIDE the loop; see the
    /// note at the loop in neon-gather.frag for why inside was measured
    /// slower than not branching at all. The per-sample arc scan, segment
    /// loop and filtered LUT reads that used to run in it are all
    /// fragment-invariant and moved to @c neon-emission.frag, which is why its
    /// cost no longer scales with the arc or segment count. See
    /// docs/design/emission-prepass.md.
    ///
    /// The three baked LUTs stay bound, but for the POINTWISE reads only - the
    /// colour-stop alpha, taken at the fragment's own perimeter position:
    ///   - @c uGradientLUT      - base colour RING (REPEAT, cyclic).
    ///   - @c uSegmentLUT       - per-segment atlas, one row per segment
    ///                            (CLAMP, head-to-tail SPAN).
    ///   - @c uArcLUT           - per-arc atlas, one row per arc (CLAMP, SPAN).
    ///
    /// Arc gating splits in two, and the halves use different rules on purpose.
    /// The gather's HUE resolves overlap winner-take-all per sample (largest
    /// @c mask*intensity), decided in the pre-pass. The EMISSION comes from
    /// @c arcCoverContinuous evaluated at the fragment's own perimeter
    /// position and combined across arcs with @c max. See neon.frag for the
    /// full compose. Visual parameters come from @c Config::neon;
    /// @c NeonRectConfig::arcs and @c NeonRectConfig::segmentBoosts drive their
    /// respective UBOs and atlases.
    ///
    /// --- Resolution scale -----------------------------------------------
    ///
    /// ONE path at every @c NeonConfig::resolutionScale, 1.0 included (I57;
    /// there was a direct path at 1.0 that shaded straight onto the target,
    /// removed once no shipped config used 1.0). The gather runs ALONE
    /// (neon-gather.frag) into @c mGather.buffer, at a scale set by its own
    /// smoothness rather than by @c resolutionScale - about 2 texels per
    /// colour kernel, so typically far coarser (@ref GetGatherScale). Then
    /// neon.frag, which reads that result back, shades @c mScaled at the
    /// requested fraction - full size at 1.0 - which is bilinear-blitted back
    /// over the area that can still be lit outside a thin ring around the rect
    /// edge, and the ring is re-shaded at full resolution. The loop - ~95% of
    /// the neon's cost when every pixel ran it - runs on a few thousand texels,
    /// while the filament, the cut and the cutoffs near the line come out at
    /// full resolution. The gather buffer covers only the part of the frame
    /// its readers reach (@ref GetBufferRegion); the reduced buffer covers
    /// the whole viewport while this is the only rect drawing (it is the shared
    /// buffer below) and, with two or more, only the window of the viewport's
    /// grid its glow writes (@ref NeonLayerInputs::regionBuffers). See
    /// docs/design/neon-resolution-scale-plan.md sections 12 and 13.
    ///
    /// With a colour-stop alpha time cannot move, the shading is factored:
    /// neon.frag's output is tonemap(col * Fa + segColHue * Fs) with only the
    /// gathered hues changing, so pass 1f bakes Fa (and Fs, with segments - D3)
    /// into @c mGlowField.buffer
    /// once the config has held for a frame, and pass 1c (neon-field.frag)
    /// composites it with the hue in pass 1b's place, into @c mScaled -
    /// under a rotating hue, the frames that would otherwise redraw pass 1b
    /// with only the time moved, 1.1-2.0x on them, and under an intensity
    /// animation, scaled (I56). The ring has a field of its own (pass 1r / 2r),
    /// still frames included. A frame whose config just changed shades
    /// directly. See neon-perf-plan.md section 11, and I46, I50, I52 and
    /// I56 in docs/records/review-findings.md.
    ///
    /// Every pixel-valued uniform is multiplied by the scale (a no-op at 1.0)
    /// and the shader converts its own full-res px constants with
    /// @c uResolutionScale; the ring takes them at 1.0, and @c uBlitOwnsCut
    /// says which passes leave the cut and the cutoffs to the blit.
    ///
    /// The neon programs and the blit are built on the first frame
    /// (@ref ensureGlowPrograms): the gather, the shading twice - one object
    /// per target - and the blit. The fields' three programs are built on the
    /// first frame a config they can serve is drawn (@ref ensureFieldPrograms,
    /// @ref ensureRingFieldPrograms), and the glow coverage bake on the first
    /// frame that bakes the table (@ref ensureGlowCoverProgram).
    ///
    /// --- The shared buffer ----------------------------------------------
    ///
    /// The reduced buffer IS the neon's shared buffer: @c mScaled, a
    /// @ref SharedBuffer the renderer claims as @ref SharedBufferId::NEON in
    /// the effect's @ref SharedBufferRegistry when it is initialised. The shading
    /// draws into it, the blit reads it, and so does any other renderer: no
    /// pass draws anything for a reader and no buffer is added. It is ready
    /// at the end of @ref RenderOffscreen on every frame that draws the glow,
    /// which the effect runs for every layer before any composites. What it
    /// holds:
    ///   - the neon as the frame shows it, at the resolution scale: the
    ///     FILAMENT, the halo and the bloom. Pass 1b and the field bake in its
    ///     place shade the filament although the blit never shows it (the
    ///     edge ring re-shades every pixel it lights), so that the buffer
    ///     holds the line; that moves no pixel of the frame, by the ring's
    ///     guard (I62, reverted for this buffer);
    ///   - premultiplied colour and coverage alpha (the brightest channel),
    ///     tone-mapped as the frame is, NOT dithered - RGBA16F where the driver
    ///     renders it, RGBA8 where not (ScaledTarget::DefaultFormats);
    ///   - NO opaque fill, which is drawn on the caller's framebuffer only;
    ///   - NOT the one-sided cut or the cutoffs, which the blit applies at full
    ///     resolution (neon-blit.frag): the buffer keeps the glow
    ///     BLIT_SIDE_GUARD_PX past the cut and BLIT_CUTOFF_GUARD_PX past each
    ///     cutoff's ramp, for the blit to rebuild those edges from. A reader
    ///     that needs them multiplies them in as the blit does - they are a
    ///     function of the pixel's position and the config alone;
    ///   - the WHOLE viewport at the resolution scale (GetViewportRegion), so
    ///     <tt>uv = gl_FragCoord.xy / viewport</tt> wherever the rect is:
    ///     @c floor(viewport * scale) texels. (With several rects drawing this
    ///     instance's buffer is only a window of that grid and is NOT the
    ///     shared buffer: @ref NeonRenderer's combined buffer is, and has
    ///     exactly this contract.)
    /// A frame that reuses the offscreen buffers keeps the target's version;
    /// one that shades pass 1b or composites the field into it moves it. Not
    /// ready while there is no glow to share: the layer disabled,
    /// @c DebugConfig::opaqueOnly, a pass that failed.
    ///
    /// Debug overlays (LUT strip, colour-stop markers) are NOT here - they are
    /// a separate layer, @ref DebugRenderer, driven by @ref DebugConfig. The
    /// one debug field this renderer does read is
    /// @c DebugConfig::opaqueOnly, which selects which of its passes run and
    /// so cannot live anywhere but in the schedule below.
    class NeonInstance
    {
    public:
        /// Creates the instance's GL objects - its meshes' vertex arrays, its
        /// uniform buffers, its LUT textures - so a GL context must be current.
        /// Builds no program and allocates no buffer: see @ref Initialize.
        /// @p programs is held by reference and must outlive the instance.
        /// @p index is the rect's place in the layer (0 is the backmost, and
        /// the one whose GL objects and log lines keep their historical names:
        /// every other index suffixes them with "#index").
        NeonInstance(NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas, int index);
        NeonInstance(const NeonInstance &) = delete;
        NeonInstance &operator=(const NeonInstance &) = delete;
        /// Releases every GL object it holds, through their RAII wrappers; the
        /// context they were created in must be current. Releases the shared
        /// buffer's GL buffer first: a reader that still holds the buffer
        /// finds it not ready, never dangling. The registry slot is
        /// @ref NeonRenderer's to give back.
        ~NeonInstance();

        /// Allocates nothing for the emission table (its two rows are the
        /// renderer's atlas, @ref AllocateEmissionAtlas), declares the meshes' vertex format,
        /// and builds the CPU-side inputs and the geometry from the config the
        /// last @ref OnConfigChanged stored - the loop samples, the glow quad,
        /// the fill's band, the ring / blit / gather meshes, the LUTs.
        ///
        /// Every other program is built on the first frame that needs it, so
        /// a @c neon.frag that fails to compile does not fail this call: the
        /// frame then draws the fill alone (see @ref NeonPrograms). The
        /// emission pre-pass's program is the one exception, built by
        /// @ref NeonRenderer::Initialize before this runs, and the NDC quad is
        /// uploaded there too.
        /// @return true; a bool for the renderer's failure path.
        bool Initialize();

        /// Allocates the emission atlas @p atlas in the best format the driver
        /// gives (RGBA16F, then RGBA8), once, for every rect: the format list
        /// and the walk are this file's. Called by NeonRenderer::Initialize.
        /// @return false if no format allocates.
        static bool AllocateEmissionAtlas(NeonDetail::EmissionAtlas &atlas);

        /// The context was lost: forget everything this rect remembers having
        /// built, drawn or uploaded, so the frames after the restore take the
        /// paths a fresh rect takes. Makes no GL call; the wrappers have
        /// already forgotten their names. See @ref BaseRenderer::OnContextLost.
        void OnContextLost();

        /// Per-frame bookkeeping, before @ref Render; draws nothing. Advances
        /// the hue's phase to @p time (@c mHuePhase, every frame, so a rate
        /// that moves while the layer is off is integrated as it moved),
        /// the colour ring's cross-fade, evaluated at the clock's time (a fade frame re-uploads the ring,
        /// which moves its upload count and so re-bakes the emission table),
        /// and gives the glow coverage table back once nothing has read it for
        /// GLOW_COVER_RELEASE_SECONDS of frame time - here and not in
        /// @ref Render, which must not delete a framebuffer.
        /// @param ctx  The frame: @c wallDeltaTime is the release timer's step,
        ///             @c clockTime the hue's phase.
        void Update(const FrameContext &ctx);

        /// Phase 1 of the neon's frame: every pass that draws offscreen, each
        /// only when stale - the emission table (P0), the glow coverage table
        /// (P0b), the gather (P1a), the glow's field bake (P1f), the reduced
        /// buffer - shaded (P1b) or composited from the field (P1c) - and the
        /// ring's field bake (P1r). On a frame where nothing they read moved,
        /// none of it runs and the frame never leaves the caller's framebuffer.
        /// Ends by marking the shared buffer (@c mScaled) ready - or not, with
        /// the layer off, @c DebugConfig::opaqueOnly or a pass that failed -
        /// and by recording in @c mFrame what @ref Render needs of it.
        /// The effect runs it for every layer before any layer's @ref Render.
        ///
        /// @par GL state
        /// Restores the framebuffer and the viewport it was handed - whatever
        /// framebuffer that is, never framebuffer 0 - and every offscreen pass
        /// applies PipelineState::Opaque (scissor, blend, mask, cull, depth and
        /// stencil all off), so none needs anything of the host's.
        /// @pre As @ref Render's.
        void RenderOffscreen(const FrameContext &ctx);

        /// @name The offscreen phase as stages (C2a)
        /// @ref RenderOffscreen is these in order for ONE rect. A layer of
        /// several rects (NeonRenderer) calls each stage on every rect before
        /// the next, so a pass kind's draws sit together instead of each rect
        /// running all its passes in turn. Every decision, key and pass is
        /// the rect's own and unchanged; passes of different rects are
        /// independent, so the frame is byte-identical. Binding points and
        /// texture units are global to the context and another rect's stage ran
        /// in between, so each stage rebinds what its draws read. A stage
        /// after a stage that decided nothing to draw does nothing.
        /// @{

        /// Stage 0, CPU only: the decisions - which passes are stale, the
        /// regions, the fields' schedules - and the light blocks packed. Draws
        /// nothing and changes no framebuffer.
        void PrepareOffscreen(const FrameContext &ctx);

        /// Whether stage 1 has a slice to draw for this rect.
        bool WantsEmission() const { return mPlan.active && mPlan.glowReady && mPlan.emissionStale; }

        /// Stage 1, the emission table (P0), is a run of calls: the atlas
        /// bound as the target, and the emission program in use, ONCE
        /// (@ref BeginEmissionStage) - PipelineState::Opaque applied, no clear -
        /// then @ref DrawEmissionSlice on each rect that wants one, a viewport
        /// of its two rows and its uniforms and a draw, then
        /// @ref EndEmissionStage, which hands the target back from the
        /// context. One render pass for every rect's table.
        static void BeginEmissionStage(GLState &state, NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas);
        /// Draws this rect's two rows of the atlas. Between Begin and End.
        void DrawEmissionSlice();
        static void EndEmissionStage(const FrameContext &ctx, NeonPrograms &programs);
        /// Stage 1 for this rect alone: Begin, the slice if wanted, End.
        void RenderEmissionStage(const FrameContext &ctx);
        /// Stage 2: the glow coverage table (P0b, P0s, P0f), if stale.
        void RenderCoverStage(const FrameContext &ctx);
        /// Stage 3: the gather (P1a), if stale.
        void RenderGatherStage(const FrameContext &ctx);
        /// Stage 4: the reduced buffer (P1b), or the field's bake and
        /// composite (P1f, P1c), if stale.
        void RenderShadeStage(const FrameContext &ctx);
        /// Stage 5: the edge ring's field bake (P1r), then the target back
        /// from @p ctx, the skip records and the shared buffer's readiness,
        /// and what @ref Render needs in @c mFrame.
        void FinishOffscreen(const FrameContext &ctx);
        /// @}

        /// Phase 2 of the neon's frame, onto the caller's framebuffer,
        /// premultiplied over: the opaque fill (P2a), the blit (P2b), the edge
        /// ring - shaded (P2c) or from its field (P2r) - from what
        /// @ref RenderOffscreen left in @c mFrame. Nothing when
        /// @c NeonConfig::enable is off. A host that calls it without
        /// RenderOffscreen for the same frame (EdgeLightingEffect never does)
        /// gets that phase run first, here. The passes in their declaration
        /// order below, and docs/pages/neon-shader-outputs.html, show each one.
        ///
        /// With @c DebugConfig::opaqueOnly, the fill alone. A program that
        /// fails to build leaves the frame the fill alone too.
        ///
        /// @par GL state
        /// Applies PipelineState::PremultipliedOver, confined to the host's
        /// clip, before its composites (a disabled layer touches nothing). The
        /// host supplies no fixed-function state: culling, masks, equation, depth
        /// and stencil are set by the state applied, and the effect gives the
        /// host's own back at the end of its Render.
        /// @pre The target and viewport @p ctx names are bound - see
        ///      @ref BaseRenderer::Render; and @ref OnConfigChanged has
        ///      run for any change to the config, which the effect does before
        ///      it forwards @ref Update.
        /// @param ctx  The frame: @c viewportSize is the caller's frame size
        ///             and @c clockTime what the hue rotates by, reduced in
        ///             double to the hue's phase (@c mHuePhase) in
        ///             @ref RenderOffscreen, the only form any neon program
        ///             is handed (@c uHuePhase).
        void Render(const FrameContext &ctx);

        /// The composited configuration changed. Records what moved and
        /// rebuilds only what that feeds: the loop samples (the geometry, the
        /// resolution scale, the sample count), the glow quad and the ring /
        /// blit / gather meshes (those three, the glow radius, bloom,
        /// intensity, line width, filament falloff, glow side and cutoffs, or
        /// the brightest emission the arcs and segments carry), the fill's
        /// band (the geometry and the fill's own mode and cutoffs), the LUTs
        /// (which guard themselves). The light blocks
        /// and the glow coverage table's pieces are only marked dirty here;
        /// @ref Render repacks and re-bakes them.
        ///
        /// Also clears what the change makes stale: the offscreen phase's
        /// reuse on any change to the neon or the geometry, and both fields
        /// on any of those but the intensity alone. Releases the reduced
        /// buffer, the gather buffer and the glow coverage table when the layer
        /// is disabled, and a field's buffer when the config can no longer use
        /// it.
        ///
        /// Can run more than once between two frames, and before
        /// @ref Initialize - so its flags accumulate, and its rebuilds wait
        /// for @c mInitialized.
        ///
        /// @par What it reads
        /// Only this rect's own @p rect, the @p shape it is drawn on (its
        /// geometry, side, softness and switch) plus @p layer. It
        /// builds the config the passes read (@c mCurrentConfig: the rect,
        /// @c layer.resolutionScale, the effective enable, and
        /// @c OpaqueMode::ALL read as NONE where @c layer.fillAllAllowed is
        /// false - logged once per demotion) and compares THAT against the last
        /// one, so a change to another rect, or to another layer, finds nothing
        /// moved and clears nothing: the I47 rule, one level down. Every
        /// per-frame call after it reads @c mCurrentConfig and takes no config
        /// of its own, which is what the effect's contract (OnConfigChanged
        /// before every frame whose config differs) already guarantees to be the
        /// same thing.
        /// @param rect      The rect's config, geometry included.
        /// @param layer     The layer-wide inputs.
        void OnConfigChanged(const NeonRectConfig &rect, const Shape &shape, const NeonLayerInputs &layer);

        /// The reduced buffer, which is the neon's shared buffer
        /// (@ref SharedBufferId::NEON). @ref NeonInstance claims it in the
        /// effect's registry; the instance owns the buffer and releases it.
        std::shared_ptr<SharedBuffer> GetScaledBuffer() const { return mScaled.Share(); }

        // --- The summed glow (several rects, NeonRenderer) ------------------
        /// Whether pass 1b (and pass 1c) write the pre-tone-map emission from
        /// the next offscreen phase on, for the renderer to add to the other
        /// rects'. Honoured only while the reduced buffer is half float.
        void SetLinearWanted(bool linear) { mLinearWanted = linear; }
        /// Whether this rect's glow is one of the frame's: on, and not
        /// replaced by the fill alone.
        bool WillDraw() const { return mCurrentConfig.neon.enable && !mCurrentConfig.debug.opaqueOnly; }
        /// Whether this frame's reduced buffer holds that linear emission.
        bool IsFrameLinear() const { return mFrame.linear; }
        /// The layer's resolution scale, as this rect draws at it.
        float GetResolutionScale() const { return mCurrentConfig.neon.resolutionScale; }
        /// This rect as the batched composites read it, from what the
        /// offscreen phase left.
        void FillBatchRect(NeonBatchRect &out) const;
        /// Pass 2a alone: this rect's opaque fill, if it has one.
        void RenderFill(const FrameContext &ctx);
        /// Pass 2c of a summed frame: this rect's ring, shading its own light
        /// at full resolution and adding the others' windows (bound, with the
        /// BatchBlock, by the caller). @p self is its index in that block.
        void RenderBatchRing(const FrameContext &ctx, int self);
        /// Draw this rect's crossing tiles (@p block, at index @p self) into
        /// the bound atlas: its ring's light, linear and unmasked, from the
        /// ring field when the ring is drawn from it this frame and shaded
        /// otherwise. Needs what RenderBatchRing needs but the windows.
        bool RenderBatchTiles(const NeonBatchBlockData &block, int self);
        /// Whether @p atlas still holds exactly what @ref RenderBatchTiles
        /// would draw for this rect now, so that it need not run.
        /// @pre the rect has tiles in @p block, and @p atlas is allocated.
        bool AreBatchTilesCurrent(const NeonBatchBlockData &block, int self, const Framebuffer &atlas) const;
        /// Record that @ref RenderBatchTiles drew them.
        void CommitBatchTiles(const NeonBatchBlockData &block, int self, const Framebuffer &atlas);
        /// The atlas no longer holds this rect's tiles: it had none this frame,
        /// so another rect's may lie where they were.
        void InvalidateBatchTiles() { mTileCache.Invalidate(); }
        /// The summed frame's blit where this rect alone, or no mask, is at
        /// play: its ordinary blit of @p sum, the shared buffer, over
        /// @p vertices (effect-frame px, a NeonBatchCells::Plan list).
        void RenderBatchPlain(const FrameContext &ctx, const std::vector<float> &vertices, const SharedBuffer &sum);
        /// The rest of that blit: neon-batch-blit.frag over @p vertices, the
        /// windows and the BatchBlock bound by the caller. One rect draws
        /// them for all.
        void RenderBatchMixed(const FrameContext &ctx, const std::vector<float> &vertices);
        /// The frame is composited; the next one needs its offscreen phase.
        void EndFrame() { mFrame.prepared = false; }

        /// A buffer of the reduced buffer's kind - the same format tiers and
        /// fallback text - named @p name: what @ref NeonRenderer's combined
        /// shared buffer is made of, so the two can never differ. Creates no
        /// GL object.
        static std::shared_ptr<SharedBuffer> MakeSharedBuffer(const std::string &name);

        /// Bypass the skips and reuses @p mask names (bits of @ref NeonBypass)
        /// from the next frame on - a verification hook; see @ref NeonBypass.
        /// @ref NeonBypass::REBUILD acts in @ref OnConfigChanged, so on the
        /// next config change.
        void SetBypass(uint32_t mask) { mBypass = mask; }
        /// @return The mask @ref SetBypass last set; 0 by default.
        uint32_t GetBypass() const { return mBypass; }
    private:
        /// Whether @ref SetBypass named @p bit.
        bool bypasses(NeonBypass bit) const { return (mBypass & static_cast<uint32_t>(bit)) != 0; }

        /// Every rebuild gate of @ref OnConfigChanged open: the bypass, or the
        /// one config call after a context loss (@ref mRebuildOnce).
        bool rebuilding() const { return mRebuildOnce || bypasses(NeonBypass::REBUILD); }

        /// IsGlowCoverUnread, unless NeonBypass::GLOW_COVER_UNREAD makes every
        /// ring a table-reading one. The one place the renderer asks.
        bool glowCoverUnread(const InstanceConfig &config) const;

        // --- Types -----------------------------------------------------------
        typedef NeonDetail::Annulus Annulus;
        typedef NeonDetail::BufferRegion BufferRegion;
        typedef NeonDetail::RingFieldLayout RingFieldLayout;
        typedef NeonDetail::ReducedLayout ReducedLayout;
        typedef NeonDetail::UVMap UVMap;
        typedef NeonDetail::GlowCoverLayout GlowCoverLayout;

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
        /// The geometry builders (@ref NeonInstance::setupGeometry,
        /// @ref NeonInstance::setupFillGeometry,
        /// @ref NeonInstance::setupRingGeometry) @ref Upload a mesh whenever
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
        // NeonInstance::makeEmissionKey: what the pass binds - its value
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
        // Only by NeonInstance::DrawEmissionSlice, on its way out, after
        // the draw - the only thing that ever writes the slice, in an atlas
        // allocated once in NeonRenderer::Initialize and never released.
        //
        // WARNING: Add an input to DrawEmissionSlice and it belongs in
        // NeonInstance::makeEmissionKey, or the table goes stale
        // whenever that input alone moves.

        /// What pass 1a last drew into @c mGather.buffer, so a frame whose
        /// gather would draw the same values can skip it (Render).
        ///
        /// @par The key
        /// @ref NeonInstance::makeGatherKey: everything pass 1a reads besides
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
        /// @ref NeonInstance::Render skips pass 1a, and reads the buffer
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
        /// @warning Add an input to @ref renderGatherPass and it belongs in
        /// @ref NeonInstance::makeGatherKey, or the gather is skipped on a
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
        ///   - @ref NeonInstance::Render calls @ref Decide once a frame, and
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
        /// scale 1.0 (@c mRingLimits) - both set by @ref setupGeometry and
        /// handed to @ref uploadNeonUniforms together.
        typedef struct ShadeLimits
        {
            float quadMargin = 0.0f; ///< uQuadMargin: the draw quad's margin past the rect edge; the shader fades the bloom out by here.
            float cornerSkip = 0.0f; ///< uCornerSkip: a corner arc is skipped whole this far from its circle - see GetCornerSkip.
        } ShadeLimits;

        /// The two light blocks - the segments and the arcs - Read by the emission pre-pass,
        /// the coverage bake and every neon.frag program; packed by
        /// @ref packLightBlocks.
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
            /// it - see neon-glow-cover.frag, laid out in neon-pieces.glsl. Written by @ref renderGlowCoverPass, read by every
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
            /// radius - every one of them in @ref renderGlowCoverPass or the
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
            uint32_t dirtyArcPieces = 0xFFu;     ///< Pieces whose arc channels need a bake; GLOW_COVER_ALL_PIECES in the .cpp.
            uint32_t dirtySegmentPieces = 0xFFu; ///< Pieces whose segment channels need a bake, likewise.

            /// Seconds of frame time @c mGlowCover.buffer has gone unread - the ring
            /// lit uniformly, or the layer off. @ref Update releases the table at
            /// GLOW_COVER_RELEASE_SECONDS (neon-perf-plan.md item 10).
            float unreadSeconds = 0.0f;

            ProducedImage produced; ///< Marked drawn by @ref renderGlowCoverPass; nothing reads it yet.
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
            ProducedImage produced; ///< Marked drawn by @ref renderGatherPass: the gather's version, which pass 1b's key names.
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

            /// What the schedule last saw: @ref NeonInstance::makeFieldKey. A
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

            ProducedImage produced; ///< Marked drawn by @ref renderFieldPass; nothing reads it yet.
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
            /// them. Uploaded with each bake; see @ref renderRingFieldPass for
            /// why not the ring's own mesh.
            Mesh box{"NeonRenderer.RingFieldBox"};

            /// When @c mRingField.buffer is baked and read - see @ref LazyBake.
            LazyBake schedule;

            /// What the schedule last saw: @ref NeonInstance::makeRingFieldKey.
            PassCache keys;

            ProducedImage produced; ///< Marked drawn by @ref renderRingFieldPass; nothing reads it yet.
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
        /// @ref NeonInstance::makeShadeKey: every uniform the shading is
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

        // --- Programs: the rect-side of building them ------------------------
        // The programs themselves are NeonPrograms', shared by every rect; these
        // three wrap its builders with what a failure means for THIS rect.
        /// The segment table's fill program (neon-glow-cover-fill.frag, pass
        /// 0f), built on the first frame whose segments get a table of their
        /// own. A failure is logged once and sends the segments back into the
        /// main table's own bake for good (@c GlowCoverTable::fillUnavailable).
        bool ensureGlowCoverFillProgram();

        /// Make sure the field's two programs - neon-field-bake.frag and
        /// neon-field.frag - are built (@ref NeonPrograms::EnsureFieldPrograms). Called on
        /// every frame whose config the field can serve, so they are built on
        /// the first such frame - which shades directly, and is compiling its
        /// path's programs too - rather than stalling the bake frame after it.
        /// A failure is recorded by @ref NeonPrograms and in
        /// @c mGlowField.schedule; the field is then never used and the shading
        /// draws as before.
        bool ensureFieldPrograms();

        /// Make sure the ring field's composite (neon-ring-field.frag) and the
        /// bake (@ref ensureFieldPrograms) are built
        /// (@ref NeonPrograms::EnsureRingFieldCompositeProgram).
        /// A failure is recorded by @ref NeonPrograms and in
        /// @c mRingField.schedule; the ring is then shaded directly.
        bool ensureRingFieldPrograms();

        // --- Buffers: allocated in the best format the driver gives ----------
        /// Make sure @c mGlowCover.buffer is allocated, allocating it if not, at
        /// the width the config wants (@c mGlowCover.wantedWidth,
        /// GetGlowCoverWidth) in the best format the driver will give, and
        /// set @c mGlowCover.layout to match. A live table is kept while it is
        /// at least that wide and less than two GLOW_COVER_WIDTH_STEPs wider,
        /// so a resizing rect does not reallocate it every frame. Called only
        /// on a frame that will bake the table, beside
        /// @ref ensureGlowCoverProgram - so a host whose ring is lit uniformly
        /// never holds the table - and the buffer is released again when the
        /// layer is disabled (@ref OnConfigChanged).
        ///
        /// Also the segment table (@c mGlowCover.segBuffer): moves the table
        /// to @c mGlowCover.segWantedDirect's mode, allocating the segment
        /// table at @c mGlowCover.segWantedWidth with the same hysteresis
        /// when the segments get one, and marks every segment piece dirty when
        /// the mode or that table changes. A segment table that cannot be
        /// allocated sends the segments back into the main table's bake.
        ///
        /// The format walk is ResizeInBestFormat's, resumed from
        /// @c mGlowCover.format, since a released buffer has no format of its
        /// own to resume from. A fresh allocation holds undefined texels, so it
        /// sets both of @c mGlowCover's dirty masks whole.
        ///
        /// Two channels (RG16F, 0.5 MB at the full width) when the config has
        /// no segments (@p segments false), whose coverage would fill .b / .a
        /// with zeros; four (RGBA16F, 1 MB) when it has - reallocating a
        /// two-channel table
        /// the first frame segments appear, and keeping four after they go,
        /// so a transient segment does not reallocate it every time.
        /// @return false only if NO candidate could be allocated, in which case
        ///         the frame draws the fill alone, as for a failed program.
        bool ensureGlowCoverBuffer(bool segments);

        // --- CPU-side inputs: rebuilt on a config change ---------------------
        /// Place @c NeonRectConfig::numSamples points (clamped) evenly by arc
        /// length round the perimeter, from @c t = 0, in scaled rect-local px,
        /// and upload them to @c mLoopSamplesBlock as @c vec4(x, y, 0, 0).
        /// Entries past the count stay 0 and are never read - the gather's
        /// loop stops at the same count - so lowering the count spreads the
        /// samples rather than cutting the walk short. An upload that repeats
        /// the last bytes moves no upload count (@ref makeGatherKey). Called by
        /// @ref Initialize, and by @ref OnConfigChanged when the geometry, the
        /// resolution scale or the sample count moves.
        void rebuildLoopSamples(const InstanceConfig &config);

        /// Re-bake the three colour LUTs: the gradient ring (@c mGradientLUT,
        /// from the colour stops, shown through the config's cross-fade overlay,
        /// which snaps when the effect stamped none), the segment atlas (@c mSegmentLUT) and the
        /// arc atlas (@c mArcLUT). Each wrapper self-guards, re-baking only
        /// when what it reads moved, so this is called unconditionally on
        /// every config change; the fields an animation rewrites every frame
        /// (a segment's position, an arc's span) ride the light blocks and
        /// dirty no LUT. See the note at the definition.
        void bakeLUTs(const InstanceConfig &config);

        /// Show the base ring through its cross-fade (@c config.neon.colorTransition,
        /// stamped by the effect) at @c mClockTime. A pure function of the
        /// config and the clock: nothing here advances by a frame step.
        void showGradientRing(const InstanceConfig &config);

        /// Make the segment + arc UBOs current and bind them. Called before the
        /// emission pre-pass because BOTH passes read them: the pre-pass to
        /// bake the per-sample emission, the main pass for the continuous
        /// filament gate.
        ///
        /// Packs every frame - an unchanged pack uploads nothing - and binds
        /// unconditionally; see the definition.
        void packLightBlocks(const InstanceConfig &config);

        /// Bind this rect's segment and arc blocks to their binding points.
        /// Binding points are context state shared by every rect, so each pass
        /// that shades from the blocks and runs in the caller-framebuffer
        /// phase - the edge ring - calls this itself: another rect's offscreen
        /// phase has rebound them since this rect's own.
        /// @ref packLightBlocks calls it too.
        void bindLightBlocks();

        /// The body of @ref OnConfigChanged, over the config the instance built
        /// from its inputs (@c mNextConfig).
        void applyConfig(const InstanceConfig &config);

        /// Suffix the names of every GL object this instance owns with
        /// "#index", for an index above 0. The objects are constructed under
        /// their historical names, so their creation log lines carry those;
        /// every later line carries the suffixed one.
        void nameObjects();

        /// The pack half of @ref packLightBlocks, split out so the gate reads
        /// as one branch rather than wrapping forty lines of std140 packing:
        /// @c NeonRectConfig::segmentBoosts into @c mLightBlocks.segment, one
        /// @c vec4(position, invSigma, boost, hasStops) per segment, and
        /// @c NeonRectConfig::arcs into @c mLightBlocks.arc, @c .w the PackArcFlags
        /// bitmask. An upload that repeats the last bytes is skipped and
        /// moves no version (@ref makeEmissionKey).
        void packLightBlockData(const InstanceConfig &config);

        // --- Geometry: the meshes the passes draw ----------------------------
        /// Build @c mGlowMesh, pass 1b's quad - the rect plus the glow's reach,
        /// in scaled rect-local px, with a hole where the glow cannot reach -
        /// and the margins, corner skips and inner reach the shading fades and
        /// skips against (@c mGlowLimits.quadMargin, @c mRingLimits.quadMargin, @c mGlowLimits.cornerSkip,
        /// @c mRingLimits.cornerSkip, @c mGlowInnerReach), plus @c mGlowBounds.
        void setupGeometry(const InstanceConfig &config);

        /// Build @c mFillMesh: the geometry that BOUNDS the opaque
        /// fill, as a rectangular annulus in full-resolution rect-local pixels.
        ///
        /// The fill used to rasterise the whole viewport and let the fragment
        /// shader @c discard everything outside the band. That is the pattern
        /// @ref setupGeometry exists to avoid ("geometry bounds the far region
        /// instead of a per-fragment discard"), and it cost the same whether
        /// the band was 20 px or the entire screen - measurably, a fixed
        /// full-viewport charge on every frame with @c opaqueMode set.
        ///
        /// Builds nothing (@c mFillMesh count 0) whenever the fill's coverage
        /// is 1 at every pixel - @c ALL by definition, and @c BOTH with both
        /// of the fill's cutoffs (@c NeonRectConfig::opaqueInsideCutoff /
        /// @c opaqueOutsideCutoff) disabled by arithmetic (their default state,
        /// so the common way in). Those modes need no bounding geometry either way:
        /// @ref renderFillPass clears for them, and on the rare state where
        /// a clear would not clip like a draw it falls back to the static
        /// fullscreen quad, never to a ring. Both passes ask one shared
        /// predicate so they cannot disagree; see @c FillsWholeViewport.
        void setupFillGeometry(const InstanceConfig &config);

        /// Build the two FULL-RES partition meshes, from one set
        /// of box coordinates: @c mRingMesh, a rectangular annulus over
        /// the edge ring (GetRingWidth either side of the edge, clipped to the
        /// band the glow can still be lit in), which pass 2c re-shades at full
        /// resolution; and @c mBlitMesh, which pass 2b composites the
        /// reduced buffer over - the ring's complement, bounded to where the
        /// glow can be non-zero (its lit band and its fade margin), and so
        /// possibly empty.
        ///
        /// The two share their boundary vertices bit for bit, so the rasteriser
        /// gives every pixel to at most one of them - both composite
        /// premultiplied-over, and a pixel drawn by both would composite twice.
        /// It also builds the gather pass's quad (@c mGatherMesh), and records
        /// the ring's and the gather quad's boxes (@c mRingBounds,
        /// @c mGatherBounds). Reads
        /// @c mGlowLimits.quadMargin, so it runs after @ref setupGeometry.
        void setupRingGeometry(const InstanceConfig &config);

        // --- Skip keys: whether a pass has to run ----------------------------
        // Each make*Key builds into a scratch key of its own (@c mKeyScratch)
        // and returns it: the vector keeps its capacity, so a key rebuilt every
        // frame allocates only on the first (I125). The reference is valid
        // until the SAME function is called again, so use or copy it before.
        /// Every input of pass 0 as @ref DrawEmissionSlice would upload and
        /// bind it now, the hue phase included: compared against the last
        /// bake's by @ref isEmissionTableStale, and recorded by the bake.
        /// @pre @ref packLightBlocks has run this frame: the blocks' versions
        ///      are part of the key.
        const PassKey &makeEmissionKey(float huePhase, const InstanceConfig &config) const;

        /// Every input of this rect's crossing tiles: what
        /// @ref RenderBatchTiles uploads, binds and places.
        const PassKey &makeTileKey(const NeonBatchBlockData &block, int self, const Framebuffer &atlas) const;

        /// Whether the rect's emission slice's contents still describe this frame,
        /// i.e. whether pass 0 has to run at all.
        ///
        /// The table is a pure function of what @ref DrawEmissionSlice hands
        /// neon-emission.frag - the same invariant the pre-pass itself rests on
        /// - and the buffer is allocated once for the renderer's lifetime and
        /// written by nothing else, so a frame whose inputs all match the last
        /// bake's can read what is already in it. The pre-pass hoists the
        /// gather's fragment-invariant half out of every FRAGMENT; this is what
        /// hoists it out of every FRAME as well.
        ///
        /// Stale when any of three things holds:
        ///   - the table was never baked (@c mEmission.cache);
        ///   - an input other than the hue phase moved (@ref makeEmissionKey):
        ///     the value uniform compared by value, and the three LUTs and two
        ///     light blocks by their upload counts. Version numbers on the GL
        ///     objects the pass binds, NOT a list of the config fields that
        ///     feed them - so a config change that moves none of them (an
        ///     intensity, bloom, glow, geometry or other-layer animation)
        ///     re-bakes nothing, and nothing that does move one can be missed
        ///     by a gate falling out of step with the shader. A cross-fade
        ///     frame moves the ring's count like a re-bake does.
        ///   - @p huePhase moved. It reaches the shader exactly once, as
        ///     `si - uHuePhase`, and is the only form time takes there: the
        ///     hue rate integrated over the clock's time, in double on the CPU
        ///     (@c mHuePhase) so it keeps its precision at any uptime. While
        ///     the rate is 0 it does not move, whatever the time.
        ///
        /// It used to be "any config change" (@c mEmissionDirty), deliberately
        /// wide because a field list would drift from the shader; the version
        /// numbers have no field list. See docs/design/emission-prepass.md section 3.
        /// @pre @ref packLightBlocks has run this frame: the blocks' counts
        ///      are part of the key, and only the pack moves them.
        bool isEmissionTableStale(float huePhase, const InstanceConfig &config) const;

        /// Pass 1a's inputs besides its region and quad, as
        /// @ref renderGatherPass would hand them over now, for a viewport of
        /// @p viewportWidth x @p viewportHeight.
        /// @pre Pass 0 has run this frame if it is going to: the table's
        ///      version is part of the key.
        const PassKey &makeGatherKey(const InstanceConfig &config, int viewportWidth, int viewportHeight) const;

        // --- Uniform uploads the passes share --------------------------------
        /// The transform and the rect's shape - uMVP, uRectSize,
        /// uCornerRadius - for a program that has them as plain uniforms (the
        /// two field composites) at @p scale.
        /// @pre The program is in use.
        void uploadShapeUniforms(NeonUniforms::Shape &shape, const glm::mat4 &mvp, float scale, const InstanceConfig &config);

        /// Every SHADING uniform the neon programs read, through the handles @p u of
        /// one program, at @p scale, fading against @p limits.quadMargin and
        /// skipping corner arcs past @p limits.cornerSkip (px in the same space,
        /// both). One copy for every program built from neon.frag, so the
        /// variants cannot drift apart in what they are told. uGlowSide and
        /// uGlowSideSoftness go to the field bake too: their only readers are
        /// the cut after the bake's return and the culls the bake does not make
        /// (V35), so a compiler that removes dead code removes both, and the
        /// bake's handles for them are then null and ignore the write (I63,
        /// UploadEdgeMaskUniforms). Not for neon-gather.frag, which
        /// shades nothing - it takes @ref uploadShapeUniforms alone. The
        /// gather's own inputs - the sample block, the count and the emission
        /// table - are not here: only the gathering programs have them, and
        /// @ref bindGatherInputs binds them. @p blitOwnsCut is true for a pass
        /// the blit composites (pass 1b and its field bake), which leaves the
        /// one-sided cut and the cutoffs to it, false for the edge ring and its
        /// field bake, which apply both after the grade (uBlitOwnsCut).
        /// @pre @p shader is in use.
        ///
        /// The per-rect values go into @p rectBlock (the RectBlock, packed from
        /// the same @ref NeonShadeUniforms and bound at its binding point
        /// here, so each instance rebinds it before each pass); the pass-level
        /// ones (uMVP, uResolutionScale, uBlitOwnsCut) are plain uniforms.
        void uploadNeonUniforms(NeonUniforms::Shade &u, UniformBuffer &rectBlock, const glm::mat4 &mvp, float scale,
                                float huePhase, const ShadeLimits &limits, bool blitOwnsCut,
                                const InstanceConfig &config);

        /// The gather's block: the shape at @p scale and zeros for the rest of
        /// the rect, which neon-gather.frag never reads. Bound here.
        void uploadGatherRect(UniformBuffer &rectBlock, float scale, const InstanceConfig &config);

        /// The values @ref uploadNeonUniforms sends, as one @ref NeonShadeUniforms:
        /// the upload sets its handles from this, and @ref makeShadeKey keys it,
        /// so a uniform that is uploaded is a uniform that is keyed.
        NeonShadeUniforms makeShadeUniforms(const glm::mat4 &mvp, float scale, float huePhase,
                                            const ShadeLimits &limits, bool blitOwnsCut,
                                            const InstanceConfig &config) const;

        /// What the shading's field (pass 1f) is a function of: the shade
        /// uniforms with the hue phase and the intensity left out (the field is
        /// hue-invariant, and the intensity is served as a gain, I56), and with
        /// what the intensity moves left out too - the glow quad's margin, the
        /// corner skip and the field's region, all bounds on how far the glow
        /// reaches, which a field baked at a higher intensity covers. Plus the
        /// rect's position, the two atlases and the light blocks. The gradient
        /// ring's version and the viewport are @ref LazyBake::Decide's own.
        const PassKey &makeFieldKey(float scale, const InstanceConfig &config) const;

        /// What both fields' keys share beyond the shade uniforms: the inputs
        /// of the gather's sample walk, the two tables and the light blocks.
        /// The rule and what shadows what are written in the body.
        void appendFieldInputs(PassKey &key, const InstanceConfig &config) const;

        /// The same for the edge ring's field (pass 1r): at scale 1.0 with the
        /// ring's limits and the packing it would be baked into.
        const PassKey &makeRingFieldKey(const RingFieldLayout &layout, const InstanceConfig &config) const;

        /// Every input of pass 1b (and of its composite's reuse), as
        /// @ref renderShadePass would draw it now - see @ref OffscreenState.
        const PassKey &makeShadeKey(const glm::mat4 &mvp, float scale, float huePhase, const ReducedLayout &layout,
                             const glm::ivec4 &window, const UVMap &gatherUV, const glm::ivec2 &viewport,
                             const InstanceConfig &config) const;

        /// Bind the gather loop's own inputs - the sample block, the count and
        /// the emission table - for @p shader, which is in use. Only the
        /// gather pass runs the loop, so only it has them: @c mLoopSamplesBlock
        /// at its binding, @c uNumSamples (clamped), and the emission atlas on
        /// texture unit 3 as @c uEmission, with @c uEmissionRow the rect's first row.
        void bindGatherInputs(NeonUniforms::Gather &u, const InstanceConfig &config);

        /// Bind @c mGather.buffer's attachments for @p shader (a neon.frag
        /// program, in use), with @p gatherUV, the map from the pass's vPos
        /// onto the buffer's uv: attachment 0 on texture unit 3 as
        /// @c uGather, attachment 1 - the segments' - on unit 4 as
        /// @c uGatherSeg. With no segments unit 4 gets attachment 0 again,
        /// never read but complete: Apple's driver warns about a sampler bound
        /// to texture 0 whether or not it is read.
        void bindGatherBuffer(NeonUniforms::GatherRead &u, const UVMap &gatherUV);

        // --- The passes, in the order Render runs them -----------------------
        // The order is the frame's (docs/pages/neon-shader-outputs.html), and the
        // .cpp defines them in the same order - keep the three in step. The
        // data dependency is the real contract: pass 0 bakes the
        // table the gather reads, pass 1a's gather buffer is what pass 1b and
        // pass 2c shade from, pass 2a's fill must land before pass 2b
        // composites the glow over it. 2b and 2c cover disjoint areas, so
        // their order between themselves is free. Every offscreen pass (0, 0b,
        // 1a, 1b, and the fields' bakes) runs first, then everything on the
        // caller's framebuffer, so that target is drawn in one unbroken run.

        // STATE OWNERSHIP. Every pass applies the WHOLE PipelineState it draws
        // under through the frame's GLState (offscreen passes Opaque; the
        // composites applyCompositeState), so no pass depends on an earlier
        // one's leftover state and nothing here reads the host's.
        // A pass owns its shader, and a pass that RETARGETS the framebuffer
        // restores it (an excursion, unlike a mode). Preconditions each pass
        // relies on are stated in its @pre below.
        //
        // The passes take the pieces of the frame transform they actually use.
        // @ref RenderOffscreen derives them once, in SCALED space, so the gather quad
        // and the sample positions agree; the opaque fill is the exception and
        // takes the viewport height, since it always draws at full resolution
        // on the caller's framebuffer.

        /// Pass 0 is @ref DrawEmissionSlice: it bakes the fragment-invariant
        /// half of the gather into this rect's rows of the atlas, at the clamped
        /// sample count so texel i here is sample i in the gather - see
        /// docs/design/emission-prepass.md. It records what it baked
        /// (@c mEmission.cache) on the way out, so @ref isEmissionTableStale
        /// reads a snapshot written by the only thing that ever writes the
        /// slice.

        /// Pass 0b: bake the glow coverage table into @c mGlowCover.buffer -
        /// for each piece of the emitter, the arcs' and the segments' coverage
        /// over that piece's own extent, weighted by the halo's and the bloom's
        /// kernel about a fragment's foot on it (neon-glow-cover.frag, V20 and
        /// V21 in docs/records/review-findings.md).
        /// Retargets the framebuffer and viewport, so it restores both before
        /// returning, and clears both of @c mGlowCover's dirty masks on the
        /// way out. Bakes only the pieces they name, by drawing its quad onto
        /// their rectangles of the table - all of it in one draw when all are
        /// dirty - and, for a piece only one light type dirtied, integrates
        /// that type alone and writes its channels under @c glColorMask,
        /// restoring the host's mask after.
        /// @pre Blending disabled, and the light blocks packed this frame.
        void renderGlowCoverPass(const FrameContext &ctx, const InstanceConfig &config);

        /// Pass 1a: the gather, into @c mGather.buffer (@p texels, at
        /// GetGatherScale), over @c mGatherMesh, drawn through @p mvp - the
        /// gather region's projection from pass 1's scaled rect-local space.
        /// Takes no time:
        /// the loop reads time only through the emission table. Leaves the
        /// buffer bound; @ref RenderOffscreen restores the target.
        /// @pre Blending disabled - the buffer is data.
        /// @return false if the buffer could not be allocated, in which case
        ///         every later glow pass must be skipped.
        bool renderGatherPass(const glm::mat4 &mvp, const glm::ivec2 &texels, float scale, const InstanceConfig &config);

        // P1f and P1c - the shading, factored into a hue-invariant field.
        // On a config whose colour-stop alpha cannot move with time, pass 1b's
        // output is tonemap(col * Fa + segColHue * Fs), with only the gathered
        // hues changing from frame to frame (neon-field.frag; Fs is 0 without
        // segments, and a second channel with them - D3) - the
        // blit applies the cut and the cutoffs after it. So the shading splits
        // in two: 1f bakes Fa once the config has held for a frame, offscreen,
        // after the gather; 1c composites it with the gathered hue in pass 1b's
        // place, into the reduced buffer, under a rotating hue (1.1-2.0x on
        // those frames on an AMD Radeon Pro 5300M, I50) and an intensity
        // animation (I56).

        /// Pass 1f: bake the field into @c mGlowField.buffer, @p texels, drawn
        /// through @p mvp - the projection of the field's region at @p scale, a
        /// window of the reduced buffer's grid, which pass 1c reads it over -
        /// reading the gather through
        /// @p gatherUV, as pass 1b reads it. R16F, Fa alone - RG16F, Fa and Fs,
        /// with segments (GetFieldFormat). Leaves the buffer bound;
        /// @ref RenderOffscreen restores the target.
        /// @pre Blending disabled; pass 1a has run or its buffer is current.
        /// @return false if the buffer could not be allocated - the field is
        ///         then never used.
        bool renderFieldPass(const glm::mat4 &mvp, const glm::ivec2 &texels, const UVMap &gatherUV, float scale,
                             float huePhase, const InstanceConfig &config);

        /// Pass 1b: the neon on the tight glow quad, shaded from the gather
        /// pass's result, so it must run after it - into @c mScaled,
        /// laid out as @p layout and drawn through @p mvp (the GRID's
        /// projection), the quad landing in @p window, in grid texels (see
        /// SharedBuffer::BeginWrite), with
        /// @c mPrograms.shade, reading @c mGather.buffer through @p gatherUV. Clears that
        /// buffer and leaves it bound; @ref RenderOffscreen restores the target
        /// before phase 2.
        /// @pre Blending DISABLED: the buffer was just cleared and the quad
        ///      covers each texel once, so over would only have added zero, for
        ///      a destination read per texel.
        /// @return false if the reduced target could not be allocated, in
        ///         which case nothing was drawn and passes 2b and 2c must be
        ///         skipped too - they would otherwise composite a stale or
        ///         undefined buffer.
        bool renderShadePass(const glm::mat4 &mvp, const ReducedLayout &layout, const glm::ivec4 &window,
                             const UVMap &gatherUV, float huePhase, const InstanceConfig &config);

        /// Pass 1c: in pass 1b's place, the glow quad drawn with
        /// neon-field.frag - the field times the gathered hue, tone-mapped -
        /// into pass 1b's target, @c mScaled as @p layout, sized, bound
        /// and cleared here. The same arguments as @ref renderShadePass; the
        /// field is multiplied by @p gain
        /// (@c LazyBake::Decision::gain).
        /// @pre Blending disabled.
        /// @return false if the reduced buffer could not be allocated.
        bool renderFieldCompositePass(const glm::mat4 &mvp, const ReducedLayout &layout, const glm::ivec4 &window,
                                      const UVMap &gatherUV, float gain, float scale, const InstanceConfig &config);

        // P1r and P2r - the edge ring, factored into a field of its own.
        // The ring is re-shaded on EVERY frame, still frames included: it
        // draws onto the caller's framebuffer, so there is nothing to reuse.
        // Its output is mask * tonemap(col * Fa + segColHue * Fs) - the mask being the one-sided cut and the
        // cutoffs, which the ring applies after its tone map at full
        // resolution, and a function of the pixel's position alone - so it
        // splits like pass 1b's: pass 1r bakes Fa over the ring alone, at full
        // resolution and packed into its four strips (@ref RingFieldLayout),
        // once the config has held for a frame; pass 2r composites it with the
        // gathered hue in pass 2c's place, and multiplies the mask back in.
        // 1.4-1.9x on still frames and 1.2-1.6x on hue frames on an AMD Radeon
        // Pro 5300M, within 1/255 (I52); the mask since I53.

        /// Pass 1r: bake the ring's field into @c mRingField.buffer, laid out
        /// as @c mRingField.layout - the ring's shading uploaded exactly as
        /// @ref renderRingPass uploads it, with the hue at 1, drawn once per
        /// strip through that strip's atlas rows as the viewport and a
        /// projection onto them (transposed for the two side strips) - the
        /// box quad @c mRingField.box, not the ring, so every texel of every
        /// strip is baked. Reads
        /// the gather through the full-res map @p gatherUV. Leaves the buffer
        /// bound; @ref RenderOffscreen restores the target.
        /// @pre Blending disabled; pass 1a has run or its buffer is current.
        /// @return false if the buffer could not be allocated.
        bool renderRingFieldPass(const UVMap &gatherUV, float huePhase, const InstanceConfig &config);

        /// Pass 2a: opaque-mode background fill (its band ring, or a clear), at
        /// FULL resolution on the caller's framebuffer regardless of the
        /// resolution scale - it is a flat shape from an analytic SDF, so
        /// scaling it would only cost it its clean edges. The fragment shader
        /// reads @c gl_FragCoord, so the shape is still derived in window
        /// space - the transform only places the bounding geometry, and the
        /// viewport is what both are expressed in. Caller guards on
        /// @c opaqueMode != NONE.
        ///
        /// Draws @c mFillMesh (the band ring from
        /// @ref setupFillGeometry) for every mode whose coverage is shaped.
        /// A fill that covers every pixel at coverage 1 runs no shader: it is
        /// a scissored @c glClear, bounded by the intersection of the viewport
        /// with the host's own clip (from the state cache). The composite state
        /// has depth and stencil off, so the clear and the quad clip alike.
        void renderFillPass(const FrameContext &ctx, const InstanceConfig &config);

        /// Applies the state every composite onto the caller's framebuffer
        /// draws under: PipelineState::PremultipliedOver, confined to the
        /// host's clip (GLState::OnCaller).
        void applyCompositeState();
        /// The rect's centre in the effect's frame, px, y up.
        glm::vec2 frameCentre(const glm::ivec2 &viewport) const;
        /// The full-res transform from rect-local px.
        glm::mat4 frameMVP(const glm::ivec2 &viewport) const;
        /// Effect-frame triangles into @p mesh as rect-local ones; false when
        /// there is nothing to draw.
        bool uploadFrameVertices(Mesh &mesh, const glm::ivec2 &viewport, const std::vector<float> &vertices);

        /// Pass 2b: bilinear composite of the reduced buffer onto the caller's
        /// framebuffer, AND the one-sided glow cut and the inside/outside
        /// cutoffs, at full resolution, for what pass 1b drew (the ring applies
        /// its own). Covers what can still be lit outside
        /// the edge ring (@c mBlitMesh), which pass 2c draws - and
        /// draws nothing when that is empty.
        ///
        /// The cut lives here rather than in the gather because the gather's
        /// output is upsampled: an edge drawn at resolutionScale is smeared
        /// 1/scale destination pixels each way, across the line as well as
        /// along the lit side. Draws through @p mvp, the full-res transform
        /// @ref Render builds once for this pass and pass 2c together - the
        /// partition depends on both using one matrix, and reads the reduced
        /// buffer through @p scaledUV. @p centerFull is the rect centre in
        /// gl_FragCoord's y-up space, mirrored as @ref renderFillPass mirrors it.
        /// @pre Premultiplied-over blending, and the caller's framebuffer and
        ///      full-resolution viewport are restored.
        void renderBlitPass(const glm::mat4 &mvp, const glm::vec2 &centerFull, const UVMap &scaledUV,
                            const glm::ivec2 &viewportOrigin, const InstanceConfig &config,
                            const SharedBuffer &source, Mesh &mesh);

        /// Pass 2c: the edge ring. Re-shades the ring at FULL resolution with
        /// @c mPrograms.ring, which takes the gather's result from
        /// @c mGather.buffer instead of running the gather - so the filament,
        /// the cut and the cutoffs near the line come out at full resolution,
        /// while the expensive loop ran once, coarsely. Reads it through
        /// @p gatherUV, the gather region's map from full-res rect-local px.
        /// Draws @c mRingMesh, which
        /// shares its edges with what pass 2b drew, through the same @p mvp.
        /// @pre Premultiplied-over blending; the caller's framebuffer and
        ///      full-resolution viewport are restored; pass 1 succeeded.
        void renderRingPass(const glm::mat4 &mvp, const UVMap &gatherUV, float huePhase, const glm::ivec2 &viewportOrigin,
                            const InstanceConfig &config);

        /// Pass 2r: in pass 2c's place, @c mRingMesh drawn through
        /// @p mvp - the matrix the blit drew with, so the partition holds -
        /// with the ring field's composite: the field times @p gain times the
        /// gathered hue, tone-mapped, times the one-sided cut and the cutoffs,
        /// which it takes from @p config as the ring's own shading does.
        /// @pre Premultiplied-over blending; the caller's framebuffer and
        ///      full-resolution viewport are restored.
        void renderRingFieldCompositePass(const glm::mat4 &mvp, const UVMap &gatherUV, float gain,
                                          const glm::ivec2 &viewportOrigin, const InstanceConfig &config);

        // --- Lifecycle, and what a config change leaves for the next frame ----
        /// The configuration the last @ref OnConfigChanged was handed. That
        /// call compares the next one against it, field by field, to tell
        /// what moved and so what to rebuild; @ref Initialize builds the
        /// geometry and the LUTs from it. The passes take the frame's config
        /// as an argument instead - the effect hands every call the same
        /// composited config.
        ///
        /// Narrowed to what this rect reads: its geometry and neon, and
        /// @c debug.opaqueOnly; every other field is the default. The neon is
        /// the EFFECTIVE one (see @ref OnConfigChanged: the layer's
        /// resolution scale, ALL demoted where it may not run).
        InstanceConfig mCurrentConfig;

        /// Scratch for the config @ref OnConfigChanged builds before it
        /// compares - member so the copy reuses its capacity.
        InstanceConfig mNextConfig;

        /// @ref OnConfigChanged has run at least once: until then there is
        /// nothing to compare against, and the body runs whatever it is given.
        bool mConfigured = false;
        /// Set by @ref OnContextLost: the next @ref OnConfigChanged runs every
        /// rebuild, as under NeonBypass::REBUILD, then clears it.
        bool mRebuildOnce = false;

        /// The rect's @c OpaqueMode::ALL is being read as NONE (D8) - what the
        /// one log line per demotion is keyed on.
        /// Whether THIS rect has built the field's programs (the shading's pair, then
        /// the ring's composite), which decides its first-frame bake. The programs are
        /// shared (NeonPrograms), so "they exist" would only say another rect built
        /// them, and a rect drawn after it would skip the first-frame schedule a
        /// renderer of its own runs.
        bool mFieldProgramsEnsured = false;
        bool mRingFieldProgramsEnsured = false;
        bool mFillAllDemoted = false;

        /// This rect's place in the layer; 0 keeps every historical name.
        int mIndex = 0;

        /// "NeonRenderer" for index 0, "NeonRenderer#i" otherwise: the label of
        /// this instance's own log lines.
        std::string mLabel;

        /// Set at the end of @ref Initialize. Gates the rebuilds in
        /// @ref OnConfigChanged, which can run before it; the neon.frag programs
        /// cannot be that gate any more, since they are built on first draw.
        bool mInitialized = false;

        /// The hue's phase: NeonRectConfig::hueRotationRate integrated over the
        /// clock's time (see PhaseAccumulator - `time * rate`, which it equals
        /// while the rate holds, raced whenever the rate moved). Advanced in
        /// @ref Update and read in @ref RenderOffscreen; the debug strip keeps
        /// its own, fed the same times and rates, so the two agree.
        PhaseAccumulator mHuePhase;

        /// A config change since the last frame moved NeonRectConfig::intensity.
        /// Set by @ref OnConfigChanged, consumed by the next @ref Render: the
        /// fields serve a scaled intensity only while it moves (LazyBake).
        bool mIntensityMoving = false;

        /// Scratch keys, one per key kind, cleared and rebuilt by the make*Key
        /// functions. Never part of the instance's state: only what a caller
        /// reads straight after the call.
        struct KeyScratch
        {
            PassKey emission, gather, shade, field, ringField, tiles;
        };
        mutable KeyScratch mKeyScratch;

        // --- Programs: shared with every other rect --------------------------
        /// The programs and the fullscreen quad, owned by @ref NeonInstance. Held
        /// by reference: every rect draws with the one set.
        NeonPrograms &mPrograms;

        /// The renderer's emission atlas, which holds this rect's table; held by
        /// reference and outliving the instance, as @c mPrograms does.
        NeonDetail::EmissionAtlas &mAtlas;

        // --- CPU-side inputs: uniform blocks and colour LUTs -----------------
        LightBlocks mLightBlocks; ///< The segment and arc uniform blocks; see @ref LightBlocks.

        /// Backs neon.frag's std140 `LoopSamplesBlock` - vec4[NUM_LOOP_SAMPLES]
        /// where .xy holds the perimeter point in scaled rect-local pixels.
        /// Always allocated at full size; only the first @c uNumSamples entries
        /// are filled, and the shader stops there.
        UniformBuffer mLoopSamplesBlock{"NeonRenderer.LoopSamplesBlock"};

        /// The RectBlock, one buffer per kind of pass that fills it with
        /// different bytes (each is uploaded only when its bytes change, and
        /// rebound before every pass that reads it, since the binding point
        /// is shared by every rect): @c glow for pass 1b and the glow field's
        /// bake (identical values - same scale, hue, limits), @c ring for the
        /// edge ring and the ring field's bake (scale 1.0, the ring's limits),
        /// @c gather for the gather (only the shape).
        struct RectBlocks
        {
            UniformBuffer glow{"NeonRenderer.RectBlock.Glow"};
            UniformBuffer ring{"NeonRenderer.RectBlock.Ring"};
            UniformBuffer gather{"NeonRenderer.RectBlock.Gather"};
        };
        RectBlocks mRectBlocks;

        /// Baked colour ring (@c NeonRectConfig::gradientLutSize x 1 RGBA8, sampled
        /// at v = 0.5). The wrapper owns the bake, the cross-fade and the guard
        /// behind them - see @ref GradientRingLUT.
        GradientRingLUT mGradientLUT;

        /// The clock time of the last @ref Update: the instant the ring's
        /// cross-fade is evaluated at when a config change (not a frame)
        /// bakes it, so that bake shows the ring the last frame showed.
        double mClockTime = 0.0;

        /// Per-segment gradient atlas (SEGMENT_LUT_WIDTH x MAX_SEGMENT_BOOSTS),
        /// one row per segment. The wrapper owns the bake, the dirty check and
        /// the snapshot behind it - see @ref SpanAtlasLUT.
        SpanAtlasLUT<SegmentBoost> mSegmentLUT;

        /// Per-arc gradient atlas (ARC_LUT_WIDTH x MAX_ARCS), one row per arc.
        /// Same shape and purpose as mSegmentLUT.
        SpanAtlasLUT<Arc> mArcLUT;

        // --- Geometry: built by the setup*Geometry methods -------------------
        /// Pass 1b's quad (rect + glow reach), scaled rect-local px: 6 vertices
        /// for the plain quad, 24 when @ref setupGeometry cuts a hole - by a
        /// cutoff, the one-sided cut, or the glow's own reach on a rect larger
        /// than twice it.
        Mesh mGlowMesh{"NeonRenderer.Glow", 6};

        /// The opaque fill's band ring (rect +- the fill's cutoffs), FULL-RES
        /// rect-local px: 24 vertices, or none when the fill covers every pixel
        /// (@ref setupFillGeometry) - a count that doubles as the "is it built"
        /// flag, so the fill and its geometry cannot disagree.
        Mesh mFillMesh{"NeonRenderer.Fill"};
        Mesh mRingMesh{"NeonRenderer.Ring"};                           ///< The edge ring's annulus, FULL-RES rect-local px; see setupRingGeometry.
        Mesh mBlitMesh{"NeonRenderer.BlitArea"};                       ///< The lit area outside the ring, the same; empty whenever nothing there can be lit.
        /// The ring grown a pixel each way, for a summed frame, where the
        /// shader's predicate and not the mesh decides a pixel's owner.
        Mesh mBatchRingMesh{"NeonRenderer.BatchRing"};
        /// A summed frame's blit, as NeonBatchCells cuts it; re-uploaded only
        /// when the cut moves.
        /// One quad per crossing tile, rect-local px.
        Mesh mBatchTileMesh{"NeonRenderer.BatchTile"};
        Mesh mBatchPlainMesh{"NeonRenderer.BatchPlain"};
        Mesh mBatchMixedMesh{"NeonRenderer.BatchMixed"};
        std::vector<float> mScratchVertices; ///< uploadFrameVertices' work, kept for its capacity.
        Annulus mBlitBounds; ///< The lit band (mBlitMesh's outer box and hole); setupRingGeometry.
        bool mLinearWanted = false;
        Mesh mGatherMesh{"NeonRenderer.GatherArea"};                   ///< The gather pass's quad - pass 1b's and the ring's, padded - in SCALED rect-local px.
        Annulus mGlowBounds;                                           ///< Pass 1b's quad; setupGeometry.
        Annulus mGatherBounds;                                         ///< The gather quad; setupRingGeometry.
        Annulus mRingBounds;                                           ///< The edge ring; setupRingGeometry.
        ShadeLimits mGlowLimits;                                       ///< Pass 1b and its field bake, scaled px; see @ref ShadeLimits.
        ShadeLimits mRingLimits;                                       ///< The edge ring and its field bake, full-res px.

        /// How deep inside the edge the glow can still write a non-zero pixel,
        /// FULL-RES px - the interior counterpart of @c mGlowLimits.quadMargin, which
        /// @ref setupGeometry cuts the quad's hole at and @ref setupRingGeometry
        /// bounds the blit with. See GetGlowInnerReach.
        float mGlowInnerReach = 0.0f;

        /// The emission bound mGlowInnerReach was solved for (GetGlowEmissionBound).
        /// It moves with the arcs' intensities and the segments' boosts, which
        /// are not otherwise geometry inputs - @ref OnConfigChanged compares
        /// against it rather than rebuilding on every arc or segment change.
        float mGlowEmission = 0.0f;

        // --- Offscreen buffers, in pass order, each with what it holds ------
        EmissionTable mEmission;   ///< P0 - see @ref EmissionTable.
        GlowCoverTable mGlowCover; ///< P0b - see @ref GlowCoverTable.
        GatherTarget mGather;      ///< P1a - see @ref GatherTarget.
        GlowField mGlowField;      ///< P1f, read by P1c - see @ref GlowField.
        RingField mRingField;      ///< P1r, read by P2r - see @ref RingField.
        /// The layer's @ref NeonLayerInputs::regionBuffers as last handed.
        bool mRegionBuffers = false;

        OffscreenState mOffscreen; ///< Whether P1b can be skipped - see @ref OffscreenState.

        /// The skips and reuses to bypass - see @ref NeonBypass. 0 outside
        /// tools/neon-scale-check.
        uint32_t mBypass = 0;

        /// Pass 1b's target and the neon's shared buffer (@ref SharedBuffer,
        /// claimed as SharedBufferId::NEON): the composited colour, one
        /// attachment at the reduced scale - full size at 1.0 - covering the
        /// WHOLE viewport (GetViewportRegion): 4.1 MB at 1080p and 0.5 - while
        /// one rect draws. With two or more (@ref NeonLayerInputs::regionBuffers)
        /// it covers the window of that grid the glow writes, snapped to
        /// REGION_ORIGIN_SNAP texels (@ref ReducedLayout), and the neon's
        /// shared buffer is the layer's combined one.
        /// RGBA16F where the driver renders to it, RGBA8 where not
        /// (ScaledTarget::DefaultFormats). Shared with the effect's registry, so a reader
        /// never outlives it; released when the layer is disabled.
        ScaledTarget mScaled;

        /// What this rect's crossing tiles in the renderer's atlas were drawn
        /// from: @ref makeTileKey.
        PassCache mTileCache;

        /// What this frame's @ref RenderOffscreen left for @ref Render - see
        /// @ref FrameState.
        FrameState mFrame;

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
        OffscreenPlan mPlan;

        /// The frame's state cache (FrameContext::glState), set at the top of
        /// each phase; never null while a pass runs.
        GLState *mGL = nullptr;
    };
}

#endif