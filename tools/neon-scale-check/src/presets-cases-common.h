#ifndef _NEON_SCALE_CHECK_PRESETS_CASES_COMMON_H_
#define _NEON_SCALE_CHECK_PRESETS_CASES_COMMON_H_

#include "presets-cases.h"

namespace NeonScaleCheck
{
    /// Start configs and builders the case files share.

    /// A 300 x 160 rect in the 480 x 270 frame, the hue turning.
    EdgeLighting::Config StartBase();
    EdgeLighting::Arc MakeArc(float start, float length, bool stops);
    EdgeLighting::SegmentBoost MakeSegment(float position, float length, bool stops);
    EdgeLighting::Config StartArcs(int n, bool stops = false);
    EdgeLighting::Config StartSegments(int n, bool stops = false);

    /// A case that attaches @p animations to @p start, nothing else.
    PresetCase Simple(const EdgeLighting::Config &start, std::vector<EdgeLighting::AnimationPtr> animations);

    /// A one-shot structural animation stopped with @p action on @p start.
    PresetCase StructuralEndAction(EdgeLighting::AnimationPtr anim, EdgeLighting::EndAction action,
                                   const EdgeLighting::Config &start);

    /// Appends the end-action, RESTORE and moved-base cases (presets-cases-restore.cpp).
    void AppendRestoreCases(std::vector<PresetCaseEntry> &table);
}

#endif
