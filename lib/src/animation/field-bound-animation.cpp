#include "animation/field-bound-animation.h"
#include "util/segment-utils.h"
#include "util/log-util.h"

#include <algorithm>

namespace EdgeLighting
{
    namespace
    {
        void writeScalar(Config &cfg, int neon, AnimatableField field, float value)
        {
            switch (field)
            {
            case AnimatableField::NEON_INTENSITY:
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(neon))
                {
                    rect->intensity = value;
                }
                break;
            }
            case AnimatableField::NEON_LINE_WIDTH:
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(neon))
                {
                    rect->lineWidth = value;
                }
                break;
            }
            case AnimatableField::NEON_GLOW_RADIUS:
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(neon))
                {
                    rect->glowRadius = value;
                }
                break;
            }
            case AnimatableField::NEON_BLOOM_STRENGTH:
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(neon))
                {
                    rect->bloomStrength = value;
                }
                break;
            }
            case AnimatableField::NEON_FILAMENT_FALLOFF:
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(neon))
                {
                    rect->filamentFalloff = value;
                }
                break;
            }
            case AnimatableField::NEON_GLOW_SIDE_SOFTNESS:
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(neon))
                {
                    rect->glowSideSoftness = value;
                }
                break;
            }
            case AnimatableField::NEON_HUE_ROTATION_RATE:
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(neon))
                {
                    rect->hueRotationRate = value;
                }
                break;
            }
            case AnimatableField::LENS_FLARE_PERIMETER_POSITION:
            {
                cfg.lensFlare.perimeterPosition = value;
                break;
            }
            case AnimatableField::LENS_FLARE_PERIMETER_OFFSET:
            {
                cfg.lensFlare.perimeterOffset = value;
                break;
            }
            case AnimatableField::LENS_FLARE_SIZE:
            {
                cfg.lensFlare.size = value;
                break;
            }
            case AnimatableField::LENS_FLARE_INTENSITY:
            {
                cfg.lensFlare.intensity = value;
                break;
            }
            case AnimatableField::LENS_FLARE_SPREAD:
            {
                cfg.lensFlare.spread = value;
                break;
            }
            case AnimatableField::LENS_FLARE_GHOST_SPACING:
            {
                cfg.lensFlare.ghostSpacing = value;
                break;
            }
            case AnimatableField::LENS_FLARE_GHOST_SIZE:
            {
                cfg.lensFlare.ghostSize = value;
                break;
            }
            case AnimatableField::LENS_FLARE_GHOST_OFFSET:
            {
                cfg.lensFlare.ghostOffset = value;
                break;
            }
            case AnimatableField::LENS_FLARE_GHOST_TINT:
            {
                cfg.lensFlare.ghostTint = value;
                break;
            }
            case AnimatableField::LENS_FLARE_RAY_DENSITY:
            {
                cfg.lensFlare.rayDensity = value;
                break;
            }
            case AnimatableField::LENS_FLARE_ROTATION_RATE:
            {
                cfg.lensFlare.rotationRate = value;
                break;
            }
            }
        }

        float readScalar(const Config &cfg, int neon, AnimatableField field)
        {
            switch (field)
            {
            case AnimatableField::NEON_INTENSITY:
            {
                return cfg.GetNeonRectOrDefault(neon).intensity;
            }
            case AnimatableField::NEON_LINE_WIDTH:
            {
                return cfg.GetNeonRectOrDefault(neon).lineWidth;
            }
            case AnimatableField::NEON_GLOW_RADIUS:
            {
                return cfg.GetNeonRectOrDefault(neon).glowRadius;
            }
            case AnimatableField::NEON_BLOOM_STRENGTH:
            {
                return cfg.GetNeonRectOrDefault(neon).bloomStrength;
            }
            case AnimatableField::NEON_FILAMENT_FALLOFF:
            {
                return cfg.GetNeonRectOrDefault(neon).filamentFalloff;
            }
            case AnimatableField::NEON_GLOW_SIDE_SOFTNESS:
            {
                return cfg.GetNeonRectOrDefault(neon).glowSideSoftness;
            }
            case AnimatableField::NEON_HUE_ROTATION_RATE:
            {
                return cfg.GetNeonRectOrDefault(neon).hueRotationRate;
            }
            case AnimatableField::LENS_FLARE_PERIMETER_POSITION:
            {
                return cfg.lensFlare.perimeterPosition;
            }
            case AnimatableField::LENS_FLARE_PERIMETER_OFFSET:
            {
                return cfg.lensFlare.perimeterOffset;
            }
            case AnimatableField::LENS_FLARE_SIZE:
            {
                return cfg.lensFlare.size;
            }
            case AnimatableField::LENS_FLARE_INTENSITY:
            {
                return cfg.lensFlare.intensity;
            }
            case AnimatableField::LENS_FLARE_SPREAD:
            {
                return cfg.lensFlare.spread;
            }
            case AnimatableField::LENS_FLARE_GHOST_SPACING:
            {
                return cfg.lensFlare.ghostSpacing;
            }
            case AnimatableField::LENS_FLARE_GHOST_SIZE:
            {
                return cfg.lensFlare.ghostSize;
            }
            case AnimatableField::LENS_FLARE_GHOST_OFFSET:
            {
                return cfg.lensFlare.ghostOffset;
            }
            case AnimatableField::LENS_FLARE_GHOST_TINT:
            {
                return cfg.lensFlare.ghostTint;
            }
            case AnimatableField::LENS_FLARE_RAY_DENSITY:
            {
                return cfg.lensFlare.rayDensity;
            }
            case AnimatableField::LENS_FLARE_ROTATION_RATE:
            {
                return cfg.lensFlare.rotationRate;
            }
            }
            return 0.0f;
        }

        // No auto-grow: the slot must already exist (size the pool via the C
        // API first). Returns nullptr when @p index is out of range; the write
        // helpers log and skip in that case.
        SegmentBoost *segmentSlot(Config &cfg, int neon, size_t index)
        {
            NeonRectConfig *rect = cfg.GetNeonRect(neon);
            if (!rect || index >= rect->segmentBoosts.size())
            {
                return nullptr;
            }
            return &rect->segmentBoosts[index];
        }

        void writeSegmentScalar(SegmentBoost &s, SegmentField field, float value)
        {
            switch (field)
            {
            case SegmentField::POSITION:
            {
                s.position = value;
                break;
            }
            case SegmentField::LENGTH:
            {
                s.length = value;
                break;
            }
            case SegmentField::BOOST:
            {
                s.boost = value;
                break;
            }
            }
        }

        void writeSegment(Config &cfg, int neon, size_t index, SegmentField field, float value, bool &logged)
        {
            SegmentBoost *s = segmentSlot(cfg, neon, index);
            if (!s)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writeSegment: index %zu out of range (size=%zu); skipping",
                          index, cfg.GetNeonRectOrDefault(neon).segmentBoosts.size());
                }
                return;
            }
            logged = false;
            writeSegmentScalar(*s, field, value);
        }

        void writePreservedSegment(Config &cfg, int neon, uint32_t id, SegmentField field, float value)
        {
            // No auto-grow: the entry must have been acquired already. A binding
            // to an id that no longer exists (released elsewhere) is a no-op.
            NeonRectConfig *rect = cfg.GetNeonRect(neon);
            if (!rect)
            {
                return;
            }
            int idx = SegmentUtils::FindPreservedSegment(*rect, id);
            if (idx < 0)
            {
                return;
            }
            writeSegmentScalar(rect->preservedSegmentBoosts[static_cast<size_t>(idx)].segment, field, value);
        }

        // No auto-grow: the stop must already exist within its segment/arc.
        // Returns nullptr when @p stopIdx is out of range; callers log and skip.
        ColorStop *colorStopSlot(std::vector<ColorStop> &stops, size_t stopIdx)
        {
            if (stopIdx >= stops.size())
            {
                return nullptr;
            }
            return &stops[stopIdx];
        }

        void writeColorStopScalar(ColorStop &c, ColorStopField field, float value)
        {
            switch (field)
            {
            case ColorStopField::POSITION:
            {
                c.position = value;
                break;
            }
            case ColorStopField::R:
            {
                c.color.r = value;
                break;
            }
            case ColorStopField::G:
            {
                c.color.g = value;
                break;
            }
            case ColorStopField::B:
            {
                c.color.b = value;
                break;
            }
            case ColorStopField::A:
            {
                c.color.a = value;
                break;
            }
            }
        }

        void writeStop(Config &cfg, int neon, size_t segIdx, size_t stopIdx,
                       ColorStopField field, float value, bool &logged)
        {
            SegmentBoost *s = segmentSlot(cfg, neon, segIdx);
            if (!s)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writeStop: segment index %zu out of range (size=%zu); skipping",
                          segIdx, cfg.GetNeonRectOrDefault(neon).segmentBoosts.size());
                }
                return;
            }
            ColorStop *c = colorStopSlot(s->colorStops, stopIdx);
            if (!c)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writeStop: stop index %zu out of range (size=%zu) for segment %zu; skipping",
                          stopIdx, s->colorStops.size(), segIdx);
                }
                return;
            }
            logged = false;
            writeColorStopScalar(*c, field, value);
        }

        void writePreservedStop(Config &cfg, int neon, uint32_t id, size_t stopIdx,
                                ColorStopField field, float value, bool &logged)
        {
            // Nothing is auto-grown here: the entry must have been acquired and
            // its stops sized already (via el_effect_resize on EL_COLLECTION_PRESERVED_STOPS).
            // A binding to a released id, or to a stop past the current count, is
            // a skipped no-op - out-of-range just logs and moves on.
            NeonRectConfig *rect = cfg.GetNeonRect(neon);
            if (!rect)
            {
                return;
            }
            int idx = SegmentUtils::FindPreservedSegment(*rect, id);
            if (idx < 0)
            {
                return;
            }
            SegmentBoost &s = rect->preservedSegmentBoosts[static_cast<size_t>(idx)].segment;
            ColorStop *c = colorStopSlot(s.colorStops, stopIdx);
            if (!c)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writePreservedStop: stopIdx %zu out of range (size=%zu) for preserved id %u; skipping",
                          stopIdx, s.colorStops.size(), id);
                }
                return;
            }
            logged = false;
            writeColorStopScalar(*c, field, value);
        }

        // No auto-grow, mirroring segmentSlot: nullptr when @p index is out of
        // range, and the write helpers log and skip.
        Arc *arcSlot(Config &cfg, int neon, size_t index)
        {
            NeonRectConfig *rect = cfg.GetNeonRect(neon);
            if (!rect || index >= rect->arcs.size())
            {
                return nullptr;
            }
            return &rect->arcs[index];
        }

        void writeArc(Config &cfg, int neon, size_t index, ArcField field, float value, bool &logged)
        {
            Arc *ap = arcSlot(cfg, neon, index);
            if (!ap)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writeArc: index %zu out of range (size=%zu); skipping",
                          index, cfg.GetNeonRectOrDefault(neon).arcs.size());
                }
                return;
            }
            logged = false;
            Arc &a = *ap;
            switch (field)
            {
            case ArcField::START:
            {
                a.start = value;
                break;
            }
            case ArcField::LENGTH:
            {
                a.length = value;
                break;
            }
            case ArcField::INTENSITY:
            {
                a.intensity = value;
                break;
            }
            }
        }

        // No auto-grow, mirroring arcSlot: nullptr when @p index is out of
        // range, and the write helper logs and skips.
        SpotLight *spotlightSlot(Config &cfg, size_t index)
        {
            if (index >= cfg.spotlight.lamps.size())
            {
                return nullptr;
            }
            return &cfg.spotlight.lamps[index];
        }

        void writeSpotlight(Config &cfg, size_t index, SpotlightField field, float value, bool &logged)
        {
            SpotLight *lp = spotlightSlot(cfg, index);
            if (!lp)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writeSpotlight: index %zu out of range (size=%zu); skipping",
                          index, cfg.spotlight.lamps.size());
                }
                return;
            }

            logged = false;
            SpotLight &l = *lp;
            switch (field)
            {
            case SpotlightField::POSITION_X:
            {
                l.position.x = value;
                break;
            }
            case SpotlightField::POSITION_Y:
            {
                l.position.y = value;
                break;
            }
            case SpotlightField::ANGLE:
            {
                l.angle = value;
                break;
            }
            case SpotlightField::BEAM_ANGLE:
            {
                l.beamAngle = value;
                break;
            }
            case SpotlightField::THROW_LENGTH:
            {
                l.throwLength = value;
                break;
            }
            case SpotlightField::APERTURE_WIDTH:
            {
                l.apertureWidth = value;
                break;
            }
            case SpotlightField::SOFTNESS:
            {
                l.softness = value;
                break;
            }
            case SpotlightField::INTENSITY:
            {
                l.intensity = value;
                break;
            }
            case SpotlightField::BLOOM:
            {
                l.bloom = value;
                break;
            }
            case SpotlightField::BLOOM_RADIUS:
            {
                l.bloomRadius = value;
                break;
            }
            case SpotlightField::COLOR_TEMP:
            {
                l.colorTemp = value;
                break;
            }
            case SpotlightField::TINT_R:
            {
                l.tint.r = value;
                break;
            }
            case SpotlightField::TINT_G:
            {
                l.tint.g = value;
                break;
            }
            case SpotlightField::TINT_B:
            {
                l.tint.b = value;
                break;
            }
            case SpotlightField::SPREAD_FALLOFF:
            {
                l.spreadFalloff = value;
                break;
            }
            }
        }

        void writeArcStop(Config &cfg, int neon, size_t arcIdx, size_t stopIdx,
                          ColorStopField field, float value, bool &logged)
        {
            Arc *a = arcSlot(cfg, neon, arcIdx);
            if (!a)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writeArcStop: arc index %zu out of range (size=%zu); skipping",
                          arcIdx, cfg.GetNeonRectOrDefault(neon).arcs.size());
                }
                return;
            }
            ColorStop *c = colorStopSlot(a->colorStops, stopIdx);
            if (!c)
            {
                if (!logged)
                {
                    logged = true;
                    LOG_E("writeArcStop: stop index %zu out of range (size=%zu) for arc %zu; skipping",
                          stopIdx, a->colorStops.size(), arcIdx);
                }
                return;
            }
            logged = false;
            writeColorStopScalar(*c, field, value);
        }
    } // namespace

    void FieldBoundAnimation::ApplyAt(Config &cfg, double elapsed) const
    {
        for (const ScalarBinding &b : mScalarBindings)
        {
            if (b.modulator)
            {
                writeScalar(cfg, GetNeonTarget(), b.field, b.modulator->Evaluate(elapsed));
            }
        }
        for (const SegmentBinding &b : mSegmentBindings)
        {
            if (b.modulator)
            {
                writeSegment(cfg, GetNeonTarget(), b.index, b.field, b.modulator->Evaluate(elapsed), b.outOfRangeLogged);
            }
        }
        for (const PreservedSegmentBinding &b : mPreservedSegmentBindings)
        {
            if (b.modulator)
            {
                writePreservedSegment(cfg, GetNeonTarget(), b.id, b.field, b.modulator->Evaluate(elapsed));
            }
        }
        for (const PreservedSegmentStopBinding &b : mPreservedSegmentStopBindings)
        {
            if (b.modulator)
            {
                writePreservedStop(cfg, GetNeonTarget(), b.id, b.stopIndex, b.field,
                                   b.modulator->Evaluate(elapsed), b.outOfRangeLogged);
            }
        }
        for (const SegmentStopBinding &b : mSegmentStopBindings)
        {
            if (b.modulator)
            {
                writeStop(cfg, GetNeonTarget(), b.segIndex, b.stopIndex, b.field,
                          b.modulator->Evaluate(elapsed), b.outOfRangeLogged);
            }
        }
        for (const SpotlightBinding &b : mSpotlightBindings)
        {
            if (b.modulator)
            {
                writeSpotlight(cfg, b.index, b.field, b.modulator->Evaluate(elapsed), b.outOfRangeLogged);
            }
        }

        for (const ArcBinding &b : mArcBindings)
        {
            if (b.modulator)
            {
                writeArc(cfg, GetNeonTarget(), b.index, b.field, b.modulator->Evaluate(elapsed), b.outOfRangeLogged);
            }
        }
        for (const ArcStopBinding &b : mArcStopBindings)
        {
            if (b.modulator)
            {
                writeArcStop(cfg, GetNeonTarget(), b.arcIndex, b.stopIndex, b.field,
                             b.modulator->Evaluate(elapsed), b.outOfRangeLogged);
            }
        }
    }

    void FieldBoundAnimation::CaptureBaseline(const Config &cfg)
    {
        mSavedScalarValues.clear();
        mSavedScalarValues.reserve(mScalarBindings.size());
        for (const ScalarBinding &b : mScalarBindings)
        {
            mSavedScalarValues.push_back(readScalar(cfg, GetNeonTarget(), b.field));
        }

        if (!mSegmentBindings.empty() || !mSegmentStopBindings.empty())
        {
            mSavedSegmentBoosts = cfg.GetNeonRectOrDefault(GetNeonTarget()).segmentBoosts;
            mSegmentBoostsCaptured = true;
        }
        else
        {
            mSavedSegmentBoosts.clear();
            mSegmentBoostsCaptured = false;
        }

        if (!mPreservedSegmentBindings.empty() || !mPreservedSegmentStopBindings.empty())
        {
            mSavedPreservedSegmentBoosts = cfg.GetNeonRectOrDefault(GetNeonTarget()).preservedSegmentBoosts;
            mPreservedSegmentBoostsCaptured = true;
        }
        else
        {
            mSavedPreservedSegmentBoosts.clear();
            mPreservedSegmentBoostsCaptured = false;
        }

        if (!mArcBindings.empty() || !mArcStopBindings.empty())
        {
            mSavedArcs = cfg.GetNeonRectOrDefault(GetNeonTarget()).arcs;
            mArcsCaptured = true;
        }
        else
        {
            mSavedArcs.clear();
            mArcsCaptured = false;
        }

        if (!mSpotlightBindings.empty())
        {
            mSavedSpotlights = cfg.spotlight.lamps;
            mSpotlightsCaptured = true;
        }
        else
        {
            mSavedSpotlights.clear();
            mSpotlightsCaptured = false;
        }
    }

    void FieldBoundAnimation::RestoreBaseline(Config &cfg) const
    {
        const size_t n = std::min(mScalarBindings.size(), mSavedScalarValues.size());
        for (size_t i = 0; i < n; ++i)
        {
            writeScalar(cfg, GetNeonTarget(), mScalarBindings[i].field, mSavedScalarValues[i]);
        }
        if (mSegmentBoostsCaptured)
        {
            if (NeonRectConfig *rect = cfg.GetNeonRect(GetNeonTarget()))
            {
                rect->segmentBoosts = mSavedSegmentBoosts;
            }
        }
        if (mPreservedSegmentBoostsCaptured)
        {
            if (NeonRectConfig *rect = cfg.GetNeonRect(GetNeonTarget()))
            {
                rect->preservedSegmentBoosts = mSavedPreservedSegmentBoosts;
            }
        }
        if (mArcsCaptured)
        {
            if (NeonRectConfig *rect = cfg.GetNeonRect(GetNeonTarget()))
            {
                rect->arcs = mSavedArcs;
            }
        }
        if (mSpotlightsCaptured)
        {
            cfg.spotlight.lamps = mSavedSpotlights;
        }
    }

} // namespace EdgeLighting
