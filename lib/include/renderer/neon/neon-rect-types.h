#ifndef _EDGE_LIGHTING_NEON_RECT_TYPES_H_
#define _EDGE_LIGHTING_NEON_RECT_TYPES_H_

#include "config/config.h"
#include "gl/framebuffer.h"
#include "renderer/neon/neon-tuning.h"
#include <glm/glm.hpp>
#include <cstdint>

namespace EdgeLighting
{
    /// Value types @ref NeonRectState's members share with the passes and the
    /// helpers. Not part of the library's API.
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
        /// why SetupRingGeometry pushes the gather quad as
        /// <tt>outer * scale</tt> while @c mGatherBounds keeps the full-res
        /// values.
        ///
        /// Used for @c mGlowBounds (pass 1b's quad, the hole where the glow
        /// cannot reach - @ref NeonInputs::SetupGeometry), @c mRingBounds (the
        /// edge ring's band) and @c mGatherBounds (the gather quad, also cached
        /// in @c GatherCache::bounds) - the last two built by
        /// @ref NeonInputs::SetupRingGeometry.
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
        /// is an axis-aligned annulus (SetupRingGeometry's PushAnnulus), so a
        /// box of pixels minus a hole: its bottom and top strips are stored as
        /// they are, one above the other, and its left and right strips
        /// TRANSPOSED above those, so each runs along the atlas's width. Every
        /// texel sits on one of the viewport's pixels, so the composite reads
        /// the texel of its own pixel.
        /// neon-ring-field.frag reads this layout and
        /// @ref NeonPasses::RenderRingFieldPass bakes it: change the three together.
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
        /// @ref NeonDetail::BufferRegion "BufferRegion": per axis, <tt>uv = px * scale + offset</tt>,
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
        /// <tt>offset = -origin / size</tt>. The offscreen stages
        /// (@ref NeonPasses::RenderGatherStage and on) build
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
        /// it as one vec4, @ref GlowCoverLayout::AsUniform, and @c width is the texture's own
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

        /// The one-sided cut and the cutoffs at one scale, as the shading and
        /// the two field composites are told them - see
        /// NeonPasses::UploadEdgeMaskUniforms, which sends them, and
        /// NeonRectState::makeShadeUniforms, which keys the same six numbers.
        typedef struct EdgeMaskValues
        {
            int glowSide = 0;
            float glowSideSoftness = 0.0f;
            float insideCutoff = 0.0f;
            float insideCutoffSoftness = 0.0f;
            float outsideCutoff = 0.0f;
            float outsideCutoffSoftness = 0.0f;
        } EdgeMaskValues;
    }

    /// What a rect is handed besides its own @ref NeonRectConfig "NeonRectConfig": the inputs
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
        /// old one (@ref NeonDetail::ReducedLayout).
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
    /// @ref NeonRectState::SetBypass. A VERIFICATION hook, not a host setting:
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

    namespace NeonDetail
    {
        /// What UploadEdgeMaskUniforms sends, as values: the shading's key
        /// (makeShadeUniforms) takes the same six numbers.
        EdgeMaskValues GetEdgeMaskValues(float scale, const InstanceConfig &config);
    }
}

#endif
