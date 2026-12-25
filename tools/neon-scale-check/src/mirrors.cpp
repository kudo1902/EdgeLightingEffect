#include "mirrors.h"
#include "config-shapes.h"

#include "buffer-probe.h"
#include "harness.h"
#include "scenes.h"

#include "renderer/neon/neon-renderer.h"
#include "util/geometry-utils.h"

// The library's private headers, on this tool's include path for the one thing
// the public API does not expose: whether a shortcut ENGAGES for a config,
// asked of the very functions the renderer calls.
#include "renderer/neon/neon-geometry.h"
// The bounds moved to a header of their own; a checkout from before has them in
// neon-geometry.h.
#if __has_include("renderer/neon/neon-geometry-glow.h")
#include "renderer/neon/neon-geometry-glow.h"
#include "renderer/neon/neon-geometry-regions.h"
#endif
#include "renderer/neon/neon-glow-cover-layout.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        const float DT = 1.0f / 60.0f;
        const float MIRROR_SCALES[] = {1.0f, 0.5f, 0.35f};

        /// Failing configs listed per shortcut before the rest are only counted.
        const int MAX_LISTED = 6;

        /// GLOW_COVER_UNREAD's bound, from measurement over this grid (see
        /// tools/neon-scale-check/README.md, `mirrors`): 1 level in the frame
        /// and the shared buffer. With the shortcut off the table is baked and
        /// read; for a ring lit uniformly its value is the gathered one up to
        /// the table's own encoding (c / (1 + c) in RGBA16F, one linear
        /// fetch). Each case starts from a released table (see Draw), since a
        /// table kept from an earlier config has a width the hysteresis
        /// leaves up to two steps off, which moved a frame by 3 levels here.
        const int COVER_UNREAD_BOUND = 1;

        /// PERIMETER_UNREAD is NOT byte-identical, though I45 once said so:
        /// skipping the filament's walk drops its float arithmetic, which
        /// lands the occasional pixel on the other side of a rounding
        /// boundary (1 level), and the half float shared buffer shows the same
        /// difference as one ulp (about 4.9e-4 near 1.0). Measured over this
        /// grid on an Apple M2 Pro: the largest frame difference 1 level, at
        /// most 11 pixels in any one frame (138 over the 324 cases). The cap
        /// of 32 is about three times that largest count: headroom for
        /// another GPU's rounding, still far under the thousands of pixels a
        /// real fault moves (a threshold drifted to 0.99 moves 1086 in one
        /// frame).
        const int PERIMETER_BOUND = 1;
        const long PERIMETER_MAX_PIXELS = 32;

        /// A shortcut that engages for fewer than this share of its cases is
        /// not being tested: its predicate may have gone always-false. A
        /// quarter, chosen from what the grids measure on the M2 Pro: the
        /// hole engages for 141 of 432 (33% - only rects past twice the
        /// reach have an interior), the corner skip for all 576, and the
        /// uniform-ring grid for 164 of 324 (51% - four of its eight
        /// variants are controls that must NOT engage).
        const double MIN_ACTIVE_SHARE = 0.25;

        typedef struct Case
        {
            std::string label;
            Config config;
        } Case;

        /// Whether a shortcut engages for a config, from the CPU mirrors.
        typedef bool (*EngagedFn)(const Config &);

        typedef struct Shortcut
        {
            const char *name;
            NeonBypass bit;
            int bound;
            /// Pixels of ONE frame the shortcut may move at all (-1: any
            /// number). A shortcut that is exact in exact arithmetic still
            /// lands a few pixels on a rounding boundary.
            long maxPixels;
            std::vector<Case> (*cases)();
            EngagedFn engaged;
            /// Fail unless some case that engages moves a pixel: the CPU
            /// count says the predicate holds, only a moved pixel says the
            /// renderer still takes the shortcut. Not asked of the two
            /// shortcuts that may move none.
            bool mustMove;
        } Shortcut;

        typedef struct Tally
        {
            int configs = 0;
            int active = 0;      ///< Cases the shortcut engages for (CPU mirrors).
            int activeMoved = 0; ///< Of those, cases where it moved a pixel.
            int partial = 0;     ///< piece-spans: frames whose dirty mask was a strict subset.
            int failures = 0;
            int worstFrame = 0;
            int worstBuffer = 0;
            long maxCasePixels = 0;
            long worstPixels = 0;
            long totalPixels = 0;
            std::string worstLabel;
            int worstSeen = -1;
        } Tally;

        struct Rig
        {
            std::unique_ptr<EdgeLightingEffect> effect;
            std::shared_ptr<BufferProbe> probe;
            RGBA frame;
        };

        void MakeRig(Rig &rig, uint32_t bypass)
        {
            rig.effect.reset(new EdgeLightingEffect());
            CreateEffect(*rig.effect);
            for (const std::shared_ptr<BaseRenderer> &r : rig.effect->GetRenderers())
            {
                if (const std::shared_ptr<NeonRenderer> neon = std::dynamic_pointer_cast<NeonRenderer>(r))
                {
                    neon->SetBypass(bypass);
                }
            }
            rig.probe = std::make_shared<BufferProbe>();
            rig.effect->AddRenderer(rig.probe);
        }

        /// One config, the steady (second) frame, as `sequence` captures it.
        /// First the layer is switched off for a frame, which releases the
        /// neon's buffers and tables (I33): without it a rig carries the
        /// previous case's glow coverage table, whose width has a hysteresis
        /// of two steps, and the two rigs - one of which never baked it - would
        /// differ by the history, 3 levels at worst, not by the shortcut.
        void Draw(Rig &rig, const Config &config)
        {
            Config off = config;
            off.neon.enable = false;
            rig.effect->SetConfig(off);
            rig.effect->Update(DT);
            RenderOnce(*rig.effect, FRAME_WIDTH, FRAME_HEIGHT);
            rig.effect->SetConfig(config);
            rig.effect->Update(DT);
            RenderOnce(*rig.effect, FRAME_WIDTH, FRAME_HEIGHT);
            rig.effect->Update(DT);
            rig.frame = RenderOnce(*rig.effect, FRAME_WIDTH, FRAME_HEIGHT);
        }

        /// One frame of a sweep: the config changes every frame, so each is a
        /// first frame after a change - what the dirty-piece masks act on.
        void DrawStep(Rig &rig, const Config &config)
        {
            rig.effect->SetConfig(config);
            rig.effect->Update(DT);
            rig.frame = RenderOnce(*rig.effect, FRAME_WIDTH, FRAME_HEIGHT);
        }

        int FrameDifference(const RGBA &a, const RGBA &b, long &differing)
        {
            int worst = 0;
            differing = 0;
            if (a.size() != b.size())
            {
                differing = long(std::max(a.size(), b.size()) / 4);
                return 255;
            }
            for (size_t i = 0; i < a.size(); i += 4)
            {
                int d = 0;
                for (size_t k = 0; k < 4; ++k)
                {
                    d = std::max(d, std::abs(int(a[i + k]) - int(b[i + k])));
                }
                worst = std::max(worst, d);
                differing += d != 0;
            }
            return worst;
        }

        /// The shared buffers against each other, in 8-bit levels rounded up
        /// (any texel that differs at all reads at least 1). 255 when one is
        /// ready and the other not, or their sizes differ.
        int BufferDifference(const BufferProbe &a, const BufferProbe &b, float &rawWorst)
        {
            rawWorst = 0.0f;
            if (a.IsReady() != b.IsReady() || a.GetTexels() != b.GetTexels())
            {
                return 255;
            }
            int worst = 0;
            for (size_t i = 0; i < a.GetData().size(); i += 4)
            {
                float d = 0.0f;
                for (size_t k = 0; k < 4; ++k)
                {
                    d = std::max(d, std::fabs(a.GetData()[i + k] - b.GetData()[i + k]));
                }
                rawWorst = std::max(rawWorst, d);
                worst = std::max(worst, int(std::ceil(d * 255.0f)));
            }
            return worst;
        }

        /// Fold one comparison into @p tally; true when it is within @p bound.
        bool Compare(Tally &tally, Rig &plain, Rig &changed, int bound, long maxPixels, bool active,
                     const std::string &label, bool verbose)
        {
            long px = 0;
            const int frame = FrameDifference(plain.frame, changed.frame, px);
            float raw = 0.0f;
            const int buffer = BufferDifference(*plain.probe, *changed.probe, raw);
            const int worst = std::max(frame, buffer);
            ++tally.configs;
            if (active)
            {
                ++tally.active;
                tally.activeMoved += (px > 0 || buffer > 0) ? 1 : 0;
            }
            tally.totalPixels += px;
            tally.maxCasePixels = std::max(tally.maxCasePixels, px);
            tally.worstFrame = std::max(tally.worstFrame, frame);
            tally.worstBuffer = std::max(tally.worstBuffer, buffer);
            if (worst > tally.worstSeen || (worst == tally.worstSeen && px > tally.worstPixels))
            {
                tally.worstSeen = worst;
                tally.worstPixels = px;
                tally.worstLabel = label;
            }
            const bool ok = worst <= bound && (maxPixels < 0 || px <= maxPixels);
            if (!ok)
            {
                if (++tally.failures <= MAX_LISTED)
                {
                    std::printf("    FAIL %s: frame %d, buffer %d (raw %.2e, bound %d), %ld px\n", label.c_str(), frame,
                                buffer, raw, bound, px);
                }
            }
            else if (verbose)
            {
                std::printf("    ok   %s: frame %d, buffer %d (raw %.2e), %ld px\n", label.c_str(), frame, buffer, raw, px);
            }
            return ok;
        }

        // ------------------------------------------------------------------
        // Config grids

        std::string Fmt(const char *format, ...) __attribute__((format(printf, 1, 2)));
        std::string Fmt(const char *format, ...)
        {
            char buffer[256];
            va_list args;
            va_start(args, format);
            std::vsnprintf(buffer, sizeof(buffer), format, args);
            va_end(args);
            return buffer;
        }

        /// A centred rect of @p w x @p h on the frame.
        Config Rect(float w, float h, float radius, float scale)
        {
            Config c = BaseConfig();
            RectGeometry &g = ToolShapes::Sh(c, 0).geometry;
            g.width = w;
            g.height = h;
            g.position = glm::vec2((FRAME_WIDTH - w) * 0.5f, (FRAME_HEIGHT - h) * 0.5f);
            g.cornerRadius = radius;
            c.neon.resolutionScale = scale;
            return c;
        }

        Arc BrightArc(float start, float length, float intensity)
        {
            Arc a;
            a.start = start;
            a.length = length;
            a.intensity = intensity;
            a.colorStops = {Stop(0.0f, 1.0f, 0.4f, 0.1f), Stop(1.0f, 0.2f, 0.5f, 1.0f)};
            return a;
        }

        SegmentBoost Boost(float position, float length, float boost)
        {
            SegmentBoost s;
            s.position = position;
            s.length = length;
            s.boost = boost;
            s.colorStops = {Stop(0.0f, 1.0f, 1.0f, 1.0f)};
            return s;
        }

        /// GLOW_HOLE: rects larger than twice the glow's reach, where the
        /// quad has an interior at all, over every term the bound sums: the
        /// halo's width (glowRadius), the bloom, the emission bound (intensity,
        /// a bright arc, summed segment boosts) and the corner arcs (radius,
        /// to a circle). One-sided glows and cutoffs, which change which of
        /// the three interior bounds applies.
        std::vector<Case> HoleCases()
        {
            std::vector<Case> out;
            static const float SIZES[][2] = {{1200.0f, 680.0f}, {900.0f, 500.0f}, {1600.0f, 900.0f}};
            static const float RADII[] = {0.0f, 40.0f, 1.0e6f}; // 1e6: clamped to a stadium / circle
            static const float GLOWS[] = {1.0f, 2.0f, 4.0f, 8.0f};
            static const float BLOOMS[] = {0.3f, 1.5f};
            static const float INTENSITIES[] = {1.0f, 3.0f};
            int variant = 0;
            for (const float scale : MIRROR_SCALES)
            {
                for (const auto &size : SIZES)
                {
                    for (const float radius : RADII)
                    {
                        for (const float glow : GLOWS)
                        {
                            for (const float bloom : BLOOMS)
                            {
                                for (const float intensity : INTENSITIES)
                                {
                                    Config c = Rect(size[0], size[1], radius, scale);
                                    NeonRectConfig &n = c.neon.rects[0];
                                    n.glowRadius = glow;
                                    n.bloomStrength = bloom;
                                    n.intensity = intensity;
                                    // Rotate the rest of the variants through the grid.
                                    switch (variant++ % 6)
                                    {
                                        case 1:
                                        {
                                            n.arcs = {BrightArc(0.1f, 0.3f, 3.0f), BrightArc(0.6f, 0.2f, 1.0f)};
                                            break;
                                        }
                                        case 2:
                                        {
                                            n.segmentBoosts = {Boost(0.12f, 0.05f, 3.0f), Boost(0.5f, 0.06f, 4.0f),
                                                               Boost(0.55f, 0.06f, 4.0f)};
                                            break;
                                        }
                                        case 3:
                                        {
                                            ToolShapes::Sh(c, 0).glowSide = GlowSide::INSIDE;
                                            break;
                                        }
                                        case 4:
                                        {
                                            n.insideCutoff = {true, 200.0f, 10.0f};
                                            break;
                                        }
                                        case 5:
                                        {
                                            n.lineWidth = 1.0f;
                                            n.filamentFalloff = 2.0f;
                                            break;
                                        }
                                        default:
                                        {
                                            break;
                                        }
                                    }
                                    out.push_back({Fmt("%.0fx%.0f r%.0f glow%.0f bloom%.1f I%.0f v%d s%.2f", size[0],
                                                       size[1], std::min(radius, 9999.0f), glow, bloom, intensity,
                                                       (variant - 1) % 6, scale),
                                                   c});
                                }
                            }
                        }
                    }
                }
            }
            return out;
        }

        /// CORNER_SKIP: small and large rects, sharp to circular corners, thin
        /// to wide glow, strong bloom and emission, so that arcs are skipped
        /// at distances where their halo tail is the largest it can be.
        std::vector<Case> CornerCases()
        {
            std::vector<Case> out;
            static const float SIZES[][2] = {{640.0f, 360.0f}, {300.0f, 200.0f}, {160.0f, 96.0f}, {1100.0f, 600.0f}};
            static const float RADII[] = {8.0f, 40.0f, 120.0f, 1.0e6f};
            static const float GLOWS[] = {3.0f, 12.0f, 30.0f, 80.0f};
            static const float BLOOMS[] = {0.2f, 1.0f, 1.5f};
            static const float INTENSITIES[] = {1.0f, 3.0f};
            int variant = 0;
            for (const float scale : MIRROR_SCALES)
            {
                for (const auto &size : SIZES)
                {
                    for (const float radius : RADII)
                    {
                        for (const float glow : GLOWS)
                        {
                            for (const float bloom : BLOOMS)
                            {
                                const float intensity = INTENSITIES[variant % 2];
                                Config c = Rect(size[0], size[1], radius, scale);
                                NeonRectConfig &n = c.neon.rects[0];
                                n.glowRadius = glow;
                                n.bloomStrength = bloom;
                                n.intensity = intensity;
                                switch (variant++ % 4)
                                {
                                    case 1:
                                    {
                                        n.arcs = {BrightArc(0.0f, 0.4f, 3.0f)};
                                        break;
                                    }
                                    case 2:
                                    {
                                        n.segmentBoosts = {Boost(0.3f, 0.05f, 4.0f), Boost(0.8f, 0.08f, 3.0f)};
                                        break;
                                    }
                                    case 3:
                                    {
                                        ToolShapes::Sh(c, 0).glowSide = GlowSide::OUTSIDE;
                                        n.lineWidth = 8.0f;
                                        break;
                                    }
                                    default:
                                    {
                                        break;
                                    }
                                }
                                out.push_back({Fmt("%.0fx%.0f r%.0f glow%.0f bloom%.1f I%.0f v%d s%.2f", size[0],
                                                   size[1], std::min(radius, 9999.0f), glow, bloom, intensity,
                                                   (variant - 1) % 4, scale),
                                               c});
                            }
                        }
                    }
                }
            }
            return out;
        }

        /// PERIMETER_UNREAD and GLOW_COVER_UNREAD both qualify for a ring lit
        /// uniformly with no segments (the shipped default look and its
        /// variants), so one grid serves both, plus controls that do not
        /// qualify (a segment, a partial arc), where the bit must do nothing.
        std::vector<Case> UniformRingCases()
        {
            std::vector<Case> out;
            static const float SIZES[][2] = {{640.0f, 360.0f}, {160.0f, 96.0f}, {1100.0f, 600.0f}};
            static const float RADII[] = {0.0f, 40.0f, 1.0e6f};
            static const float GLOWS[] = {2.0f, 5.0f, 20.0f, 60.0f};
            static const float LINES[] = {1.0f, 4.0f, 12.0f};
            int variant = 0;
            for (const float scale : MIRROR_SCALES)
            {
                for (const auto &size : SIZES)
                {
                    for (const float radius : RADII)
                    {
                        for (const float glow : GLOWS)
                        {
                            for (const float line : LINES)
                            {
                                Config c = Rect(size[0], size[1], radius, scale);
                                NeonRectConfig &n = c.neon.rects[0];
                                n.glowRadius = glow;
                                n.lineWidth = line;
                                n.bloomStrength = (variant % 3 == 0) ? 1.5f : 0.3f;
                                n.intensity = (variant % 4 == 0) ? 3.0f : 1.0f;
                                switch (variant++ % 8)
                                {
                                    case 1:
                                    {
                                        n.colorStops = {Stop(0.0f, 0.2f, 0.9f, 1.0f), Stop(0.5f, 1.0f, 0.3f, 0.9f)};
                                        break;
                                    }
                                    case 2:
                                    {
                                        ToolShapes::Sh(c, 0).glowSide = GlowSide::OUTSIDE;
                                        break;
                                    }
                                    case 3:
                                    {
                                        n.insideCutoff = {true, 6.0f, 2.0f};
                                        n.outsideCutoff = {true, 40.0f, 3.0f};
                                        break;
                                    }
                                    case 4:
                                    {
                                        n.segmentBoosts = {Boost(0.4f, 0.05f, 3.0f)}; // control
                                        break;
                                    }
                                    case 5:
                                    {
                                        n.arcs = {BrightArc(0.1f, 0.5f, 1.0f)}; // control
                                        break;
                                    }
                                    case 6:
                                    {
                                        // Nearly the whole ring (a 0.5% gap): must NOT
                                        // count as uniform, so a threshold that drifts
                                        // from 1 - 5e-7 toward 0.99 shows here.
                                        n.arcs = {BrightArc(0.3f, 0.995f, 1.0f)};
                                        break;
                                    }
                                    case 7:
                                    {
                                        // The same without colour stops, the only kind
                                        // IsPerimeterUnread's length test decides alone.
                                        Arc a;
                                        a.start = 0.3f;
                                        a.length = 0.995f;
                                        n.arcs = {a};
                                        break;
                                    }
                                    default:
                                    {
                                        break;
                                    }
                                }
                                out.push_back({Fmt("%.0fx%.0f r%.0f glow%.0f line%.0f v%d s%.2f", size[0], size[1],
                                                   std::min(radius, 9999.0f), glow, line, (variant - 1) % 8, scale),
                                               c});
                            }
                        }
                    }
                }
            }
            return out;
        }

        // ------------------------------------------------------------------
        // Does a shortcut engage? Asked of the functions the renderer calls.

        InstanceConfig Instance(const Config &c)
        {
            InstanceConfig ic;
            const NeonRectConfig &rect = c.neon.rects[0];
            const ToolShapes::ShapeData shape = ToolShapes::ShapeOf(c, rect);
            ic.geometry = shape.geometry;
            static_cast<NeonRectConfig &>(ic.neon) = rect;
            ic.neon.glowSide = shape.glowSide;
            ic.neon.glowSideSoftness = shape.glowSideSoftness;
            ic.neon.resolutionScale = c.neon.resolutionScale;
            ic.debug = c.debug;
            return ic;
        }

        const std::vector<SegmentBoost> &Effective(const Config &c)
        {
            return c.neon.rects[0].segmentBoosts;
        }

        /// The hole: a reach short of the sentinel, no one-sided cut or inside
        /// cutoff already cutting a deeper (or shallower) one, and a hole of
        /// positive extent on both axes - the renderer's own tests, at full res.
        bool HoleEngaged(const Config &c)
        {
            using namespace NeonGeometry;
            const InstanceConfig ic = Instance(c);
            const float reach =
                GetGlowInnerReach(ic, ic.neon.resolutionScale, GetGlowEmissionBound(ic, Effective(c)));
            if (reach >= CUTOFF_DISABLED_SIZE || ic.neon.glowSide == GlowSide::OUTSIDE)
            {
                return false;
            }
            if (ic.neon.insideCutoff.enable && GetCutoffEnd(ic.neon.insideCutoff, CUTOFF_FLOOR_PX) <= reach)
            {
                return false;
            }
            const float margin = reach + GLOW_EDGE_SAFETY;
            const float radius = GeometryUtils::GetEffectiveCornerRadius(ic.geometry);
            const float inset = std::max(radius - margin, 0.0f) * CORNER_INSET_FACTOR;
            return ic.geometry.width * 0.5f - margin - inset > 0.0f && ic.geometry.height * 0.5f - margin - inset > 0.0f;
        }

        /// The corner skip: a distance short of the sentinel, and an arc to skip.
        bool CornerEngaged(const Config &c)
        {
            using namespace NeonGeometry;
            const InstanceConfig ic = Instance(c);
            const float scale = ic.neon.resolutionScale;
            const float skip = GetCornerSkip(ic, scale, GetGlowEmissionBound(ic, Effective(c)));
            return skip < CUTOFF_DISABLED_SIZE * scale && GeometryUtils::GetEffectiveCornerRadius(ic.geometry) > 0.0f;
        }

        /// Every grid colour stop is opaque, so the ring is.
        bool PerimeterEngaged(const Config &c)
        {
            return NeonGeometry::IsPerimeterUnread(Effective(c), Instance(c), true);
        }

        bool CoverEngaged(const Config &c)
        {
            return NeonGeometry::IsGlowCoverUnread(Effective(c), Instance(c));
        }

        const Shortcut SHORTCUTS[] = {
            {"glow-hole", NeonBypass::GLOW_HOLE, 1, -1, HoleCases, HoleEngaged, true},
            {"corner-skip", NeonBypass::CORNER_SKIP, 1, -1, CornerCases, CornerEngaged, true},
            {"perimeter-unread", NeonBypass::PERIMETER_UNREAD, PERIMETER_BOUND, PERIMETER_MAX_PIXELS, UniformRingCases,
             PerimeterEngaged, false},
            {"glow-cover-unread", NeonBypass::GLOW_COVER_UNREAD, COVER_UNREAD_BOUND, -1, UniformRingCases,
             CoverEngaged, false},
        };

        bool RunShortcut(const Shortcut &shortcut, Tally &tally, bool verbose)
        {
            Rig plain;
            Rig changed;
            MakeRig(plain, 0);
            MakeRig(changed, static_cast<uint32_t>(shortcut.bit));
            bool ok = true;
            for (const Case &c : shortcut.cases())
            {
                Draw(plain, c.config);
                Draw(changed, c.config);
                ok = Compare(tally, plain, changed, shortcut.bound, shortcut.maxPixels, shortcut.engaged(c.config), c.label,
                             verbose) &&
                     ok;
            }
            // The guard against a shortcut that quietly stopped engaging.
            if (tally.active < int(std::ceil(MIN_ACTIVE_SHARE * tally.configs)))
            {
                std::printf("    FAIL %s engages for %d of %d cases, under %.0f%%: its predicate no longer holds\n",
                            shortcut.name, tally.active, tally.configs, MIN_ACTIVE_SHARE * 100.0);
                ++tally.failures;
                ok = false;
            }
            if (shortcut.mustMove && tally.activeMoved == 0)
            {
                std::printf("    FAIL %s: no case that engages moved a pixel, so the renderer is not taking the "
                            "shortcut\n",
                            shortcut.name);
                ++tally.failures;
                ok = false;
            }
            return ok;
        }

        // ------------------------------------------------------------------
        // Piece spans: the glow coverage table's dirty masks against a full
        // re-bake (NeonBypass::GLOW_COVER), over lights moving across corners.

        typedef void (*SweepFn)(Config &, int step, int steps);

        /// An arc whose END sweeps the whole ring, crossing every corner.
        void ArcEndSweep(Config &c, int step, int steps)
        {
            Arc a = BrightArc(0.02f, 0.05f + 0.9f * float(step) / float(steps), 1.5f);
            c.neon.rects[0].arcs = {a};
        }

        /// An arc whose START moves while its end stays (the I54 half-ring path).
        void ArcStartSweep(Config &c, int step, int steps)
        {
            const float start = 0.9f * float(step) / float(steps);
            c.neon.rects[0].arcs = {BrightArc(start, 0.95f - start, 1.5f)};
        }

        /// A whole arc travelling at fixed length, beside a still second arc.
        void ArcTravel(Config &c, int step, int steps)
        {
            c.neon.rects[0].arcs = {BrightArc(float(step) / float(steps), 0.18f, 1.5f), BrightArc(0.5f, 0.1f, 1.0f)};
        }

        /// A segment's bell crossing every piece boundary, a still one beside it.
        void SegmentSweep(Config &c, int step, int steps)
        {
            c.neon.rects[0].intensity = 0.5f;
            c.neon.rects[0].segmentBoosts = {Boost(float(step) / float(steps), 0.04f + 0.08f * float(step % 7) / 7.0f,
                                                   3.0f),
                                             Boost(0.3f, 0.05f, 2.0f)};
        }

        /// Arc end and segment moving together.
        void ArcAndSegment(Config &c, int step, int steps)
        {
            ArcEndSweep(c, step, steps);
            c.neon.rects[0].segmentBoosts = {Boost(1.0f - float(step) / float(steps), 0.06f, 3.0f)};
        }

        /// Whether the renderer's dirty masks for this step are a strict
        /// subset of the pieces - the case the masks exist for. A sweep whose
        /// masks were always "every piece" would pass this check vacuously.
        bool HasPartialMask(const Config &from, const Config &to)
        {
            using namespace NeonGeometry;
            const InstanceConfig a = Instance(from);
            const InstanceConfig b = Instance(to);
            const float perimeter = GetPerimeter(b);
            const uint32_t arcs = GetGlowCoverDirtyArcPieces(PackArcBlock(a.neon.arcs, GetPerimeter(a)),
                                                             PackArcBlock(b.neon.arcs, perimeter), b);
            const uint32_t segments =
                GetGlowCoverDirtySegmentPieces(PackSegmentBlock(Effective(from)), PackSegmentBlock(Effective(to)), b);
            return ((arcs | segments) & GLOW_COVER_ALL_PIECES) != GLOW_COVER_ALL_PIECES;
        }

        bool RunPieceSpans(Tally &tally, bool verbose)
        {
            static const struct
            {
                const char *name;
                SweepFn fn;
            } SWEEPS[] = {{"arc-end", ArcEndSweep},     {"arc-start", ArcStartSweep}, {"arc-travel", ArcTravel},
                          {"segment", SegmentSweep},    {"arc+segment", ArcAndSegment}};
            static const float RADII[] = {0.0f, 60.0f, 1.0e6f};
            static const float SCALE_LIST[] = {1.0f, 0.5f};
            const int STEPS = 40;
            bool ok = true;
            for (const auto &sweep : SWEEPS)
            {
                for (const float radius : RADII)
                {
                    for (const float scale : SCALE_LIST)
                    {
                        Rig plain;
                        Rig changed;
                        MakeRig(plain, 0);
                        MakeRig(changed, static_cast<uint32_t>(NeonBypass::GLOW_COVER));
                        Config previous;
                        for (int step = 0; step <= STEPS; ++step)
                        {
                            Config c = Rect(640.0f, 360.0f, radius, scale);
                            sweep.fn(c, step, STEPS);
                            if (step > 0 && HasPartialMask(previous, c))
                            {
                                ++tally.partial;
                            }
                            previous = c;
                            DrawStep(plain, c);
                            DrawStep(changed, c);
                            ok = Compare(tally, plain, changed, 0, 0, false,
                                         Fmt("%s r%.0f s%.2f step %d", sweep.name, std::min(radius, 9999.0f), scale,
                                             step),
                                         verbose) &&
                                 ok;
                        }
                    }
                }
            }
            if (tally.partial == 0)
            {
                std::printf("    FAIL piece-spans: no frame had a dirty mask smaller than every piece\n");
                ++tally.failures;
                ok = false;
            }
            return ok;
        }

        /// @p active: "a/N" cases the shortcut engages for, then how many of
        /// those moved a pixel; piece-spans passes its partial-mask frames.
        void PrintRow(const char *name, const Tally &t, int bound, const char *engaged)
        {
            std::printf("  %-18s %6d  %-9s  %5d  %6d  %5d  %6ld/%-7ld  %-6s %s\n", name, t.configs, engaged, bound,
                        t.worstFrame, t.worstBuffer, t.maxCasePixels, t.totalPixels, t.failures == 0 ? "ok" : "FAIL",
                        t.worstLabel.c_str());
        }
    }

    int MirrorsCheck(int argc, char **argv)
    {
        const char *only = nullptr;
        bool verbose = false;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--only") == 0 && i + 1 < argc)
            {
                only = argv[++i];
            }
            else if (std::strcmp(argv[i], "--verbose") == 0)
            {
                verbose = true;
            }
            else
            {
                std::fprintf(stderr, "mirrors: unknown argument %s\n", argv[i]);
                return 2;
            }
        }

        if (only != nullptr)
        {
            bool known = std::strcmp(only, "piece-spans") == 0;
            for (const Shortcut &shortcut : SHORTCUTS)
            {
                known = known || std::strcmp(only, shortcut.name) == 0;
            }
            if (!known)
            {
                std::fprintf(stderr, "mirrors: unknown shortcut %s (glow-hole, corner-skip, perimeter-unread, "
                                     "glow-cover-unread, piece-spans)\n",
                             only);
                return 2;
            }
        }

        GLSession session;
        std::printf("mirrors: each shortcut off against on, steady frame and shared buffer, scales 1, 0.5, 0.35\n");
        std::printf("  %-18s %6s  %-9s  %5s  %6s  %5s  %14s  %-6s %s\n", "shortcut", "cases", "engaged", "bound",
                    "frame", "buffer", "px max/all", "result", "worst case");
        bool ok = true;
        int ran = 0;
        for (const Shortcut &shortcut : SHORTCUTS)
        {
            if (only != nullptr && std::strcmp(only, shortcut.name) != 0)
            {
                continue;
            }
            Tally tally;
            ok = RunShortcut(shortcut, tally, verbose) && ok;
            ++ran;
            PrintRow(shortcut.name, tally, shortcut.bound,
                     Fmt("%d/%d (%d)", tally.active, tally.configs, tally.activeMoved).c_str());
        }
        if (only == nullptr || std::strcmp(only, "piece-spans") == 0)
        {
            Tally tally;
            ok = RunPieceSpans(tally, verbose) && ok;
            ++ran;
            PrintRow("piece-spans", tally, 0, Fmt("%d/%d", tally.partial, tally.configs - 0).c_str());
        }
        if (ran == 0)
        {
            std::printf("mirrors: FAIL (nothing ran)\n");
            return 1;
        }
        std::printf("engaged: cases the CPU mirror says take the shortcut, and in brackets how many of those moved a "
                    "pixel; piece-spans: frames with a partial dirty mask / frames\n");
        std::printf("mirrors: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
}
