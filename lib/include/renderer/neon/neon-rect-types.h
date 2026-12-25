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
        /// The emission tables of every rect, in one texture NEON_MAX_LOOP_SAMPLES
        /// wide: rect i's at rows 2i and 2i + 1. Owned by NeonRenderer and allocated
        /// once, in its Initialize. Each rect draws its rows through a viewport and
        /// reads them at a row offset (uSliceRow, uEmissionRow). Never cleared: a slice
        /// that is not redrawn keeps its texels.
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
        /// Both fields are half-extents in full-res px from the rect's centre,
        /// whichever pass draws the annulus, so any two compare directly. Add the
        /// rect's centre to place one in the frame.
        ///
        /// A hole of 0 on either axis means there is none. An outer box of 0 on either
        /// axis is empty.
        ///
        /// A mesh built from one is in its own pass's space: full-res px for the edge
        /// ring and the blit, scaled px for the glow and gather quads.
        typedef struct Annulus
        {
            glm::vec2 outer{0.0f}; ///< The box's half width and half height, full-res px from the rect's centre.
            glm::vec2 hole{0.0f};  ///< The hole's half width and half height, the same; 0 on an axis where it has none.
        } Annulus;

        /// The part of the frame an offscreen buffer covers, and its size in texels:
        /// the whole viewport for the reduced buffer, a region round the rect for the
        /// gather buffer and the glow's field.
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
        /// @c origin and @c size are rect-local full-res px, from the rect's centre,
        /// y up; add the centre to place them in the frame.
        ///
        /// @par The texel grid
        /// Anchored to the viewport's corner, so a moving rect reads the same texel
        /// centres. Built by GetViewportRegion (the reduced buffer),
        /// GetSubWindow with GetWindowRegion (the field, whole texels of the reduced
        /// grid) and GetBufferRegion (the gather, a grid at its own scale).
        ///
        /// A pass draws one through GetRegionProjection; its readers find it through a
        /// @ref UVMap from GetRegionUVMap.
        typedef struct BufferRegion
        {
            glm::vec2 origin{0.0f}; ///< The lower-left corner, rect-local full-res px (from the rect's centre, y up).
            glm::vec2 size{0.0f};   ///< The extent, full-res px.
            glm::ivec2 texels{0};   ///< The buffer's size in texels.
        } BufferRegion;

        /// How the ring's pixels are packed into @c mRingField.buffer. The ring is a box
        /// of pixels less a hole: its bottom and top strips are stored as they are, its
        /// left and right strips transposed above them, every texel on a pixel of the
        /// viewport.
        ///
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
        /// So <tt>rows.x = y0 + (size.y - y1)</tt>, <tt>rows.y = rows.x + x0</tt>, and
        /// the atlas is <tt>max(size.x, y1 - y0)</tt> wide by
        /// <tt>rows.y + (size.x - x1)</tt> tall. With no hole it is just the box.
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
        /// By NeonGeometry::ComputeRingFieldLayout, and kept in @c mRingField.layout
        /// only by a frame that bakes: the composite reads the layout the field was
        /// baked with.
        typedef struct RingFieldLayout
        {
            glm::vec2 origin{0.0f}; ///< The box's lower-left pixel corner, rect-local full-res px - a whole viewport pixel minus centerFull.
            glm::ivec2 size{0};     ///< The box, in px: the ring's outer box, clipped to the viewport.
            glm::ivec4 hole{0};     ///< Box px the ring never draws, [x0, x1) x [y0, y1) as x0, y0, x1, y1.
            glm::ivec2 rows{0};     ///< First atlas row of the left strip and of the right strip.
            glm::ivec2 atlas{0};    ///< The buffer's size, in texels.
        } RingFieldLayout;

        /// Where the reduced buffer sits on the viewport's grid of
        /// @c floor(viewport * scale) texels: the whole grid while one rect draws, or,
        /// with several, the window of it the glow writes (GetRegionLayout). Passes
        /// draw through the grid's projection with the viewport shifted by minus
        /// @c origin (SharedBuffer::BeginWrite), so only the target texel moves.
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
        /// The map depends on the reader's space as well as on the buffer:
        /// GetRegionUVMap(region, pxScale) takes what one of the reader's px is in
        /// full-res px, the resolution scale for a pass drawn in scaled space (P1b, P1f,
        /// P1c) and 1 for one drawn in full-res px (P2b, P2c, P1r, P2r).
        typedef struct UVMap
        {
            glm::vec2 scale{0.0f};  ///< uv per px of the reader: 1 / (region size * the reader's px scale).
            glm::vec2 offset{0.0f}; ///< uv at px 0, the rect's centre: -origin / size.
        } UVMap;

        /// How the glow coverage table's columns divide between a band's straight and
        /// its corner (neon-pieces.glsl). Its rows are the constant GLOW_COVER_ROWS.
        ///
        /// @verbatim
        ///   | overhang | inner | overhang |g| cornerOverhang | shared - inner | cornerOverhang |g|
        ///   |<----------------------------------- width ----------------------------------->|
        /// @endverbatim
        ///
        /// (g a guard texel.) @c inner is per band and per config (GetGlowCoverSplit);
        /// everything here is per table.
        ///
        /// A pass reads with the layout the table was baked with: it is stored with the
        /// table (@c GlowCoverTable::layout) and never recomputed from the config.
        typedef struct GlowCoverLayout
        {
            int width = GLOW_COVER_MAX_WIDTH;                ///< Columns: the texture's width.
            int overhang = GLOW_COVER_OVERHANG;              ///< A straight's columns past each end.
            int cornerOverhang = GLOW_COVER_CORNER_OVERHANG; ///< A corner's columns either side of its arc.
            int minInterior = GLOW_COVER_MIN_INTERIOR;       ///< The fewest interior columns either piece of a band keeps.

            /// The columns a band's straight and corner interiors share.
            int Shared() const { return width - 2 - 2 * overhang - 2 * cornerOverhang; }

            /// uGlowCoverLayout: columns, a straight's overhang, a corner's, the shared
            /// columns.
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

        /// The one-sided cut and the cutoffs at one scale:
        /// NeonPasses::UploadEdgeMaskUniforms sends these six and
        /// NeonRectState::makeShadeUniforms keys them.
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

    /// What a rect is handed besides its own @ref NeonRectConfig "NeonRectConfig":
    /// the inputs that belong to the layer, derived by @ref NeonRenderer. An
    /// instance reads nothing else of @c Config, so a change to another rect or
    /// another layer is invisible to it.
    typedef struct NeonLayerInputs
    {
        /// The layer's switch. The rect draws only when its own is on too.
        bool enable = false;
        /// The layer's resolution scale: one value, since every rect's reduced buffer
        /// is a window of one texel grid.
        float resolutionScale = 0.5f;
        /// @c DebugConfig::opaqueOnly: the fill alone, for every rect.
        bool opaqueOnly = false;
        /// Whether this rect may honour @c OpaqueMode::ALL: only the backmost enabled
        /// rect may, since ALL clears the whole viewport and would wipe what is behind
        /// it. Any other draws as if its mode were NONE.
        bool fillAllAllowed = true;
        /// Two or more rects draw this frame, so the reduced buffer is sized to this
        /// rect's glow window. Alone, it covers the viewport and is the neon's shared
        /// buffer. A change ends every reuse of the old one
        /// (@ref NeonDetail::ReducedLayout).
        bool regionBuffers = false;
    } NeonLayerInputs;

    /// A rect's config with the layer's inputs and its shape's side folded in, so
    /// the passes read one flat struct. @c enable is the effective switch: the
    /// layer's, the rect's and the shape's.
    typedef struct InstanceNeon : NeonRectConfig
    {
        float resolutionScale = 0.5f; ///< The layer's.
        /// The shape's one-sided cut, @c Shape::glowSide / @c glowSideSoftness.
        GlowSide glowSide = GlowSide::BOTH;
        float glowSideSoftness = 0.0f;

        bool operator==(const InstanceNeon &o) const
        {
            return NeonRectConfig::operator==(o) && resolutionScale == o.resolutionScale && glowSide == o.glowSide &&
                   glowSideSoftness == o.glowSideSoftness;
        }
        bool operator!=(const InstanceNeon &o) const { return !(*this == o); }
    } InstanceNeon;

    /// What one instance's passes read, and nothing else of a @c Config. Built by
    /// @ref NeonInstance::OnConfigChanged from its rect and the
    /// @ref NeonLayerInputs.
    typedef struct InstanceConfig
    {
        RectGeometry geometry;
        InstanceNeon neon;
        DebugConfig debug;
    } InstanceConfig;

    /// Which skips and reuses to bypass, as bits of @ref NeonRectState::SetBypass. A
    /// verification hook with no config field; 0 is the renderer as shipped.
    ///
    /// The first two groups only redo work: with them set each frame is drawn
    /// afresh, so a skip key missing an input shows as a stale frame beside a plain
    /// renderer (`neon-scale-check sequence`). With only the @c EXACT ones active
    /// the frame is byte-identical to @c ALL; the @c APPROXIMATE ones are within a
    /// level or two.
    ///
    /// @c SHORTCUTS turn off the CPU mirrors of shader terms that let the renderer
    /// leave out work proved invisible (GetGlowInnerReach, GetCornerSkip,
    /// IsPerimeterUnread, IsGlowCoverUnread). Each may move a pixel by a level, so
    /// they are in no other group and only `neon-scale-check mirrors` sets them.
    /// They act where the geometry is built: set them before the first config.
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
        /// What UploadEdgeMaskUniforms sends, as values.
        EdgeMaskValues GetEdgeMaskValues(float scale, const InstanceConfig &config);
    }
}

#endif
