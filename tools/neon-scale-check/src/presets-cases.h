#ifndef _NEON_SCALE_CHECK_PRESETS_CASES_H_
#define _NEON_SCALE_CHECK_PRESETS_CASES_H_

#include "animation/animation.h"
#include "config/config.h"
#include "core/edge-lighting.h"

#include <functional>
#include <vector>

namespace NeonScaleCheck
{
    /// Everything one case of `neon-scale-check presets` needs to run.
    typedef struct PresetCase
    {
        EdgeLighting::Config start;                    ///< Written with SetConfig before anything is attached.
        std::vector<EdgeLighting::AnimationPtr> animations; ///< Attached in this order.
        bool playAtStart = true;                       ///< Play() every animation before frame 0.
        bool captureBaseline = true;                   ///< CaptureBaseline(start) before Play, as a host's attach-and-play does.
        std::vector<float> dts = {1.0f / 60.0f};       ///< Frame deltas, cycled.
        /// Called before each frame's Update: seeks, pauses, stops, detaches.
        std::function<void(int, EdgeLighting::EdgeLightingEffect &, const std::vector<EdgeLighting::AnimationPtr> &)> hook;
    } PresetCase;

    typedef struct PresetCaseEntry
    {
        const char *name; ///< Also the file name: letters, digits, '.', '_' only.
        PresetCase (*build)();
    } PresetCaseEntry;

    /// Every case, in the order they are generated. Where B5 swaps a preset
    /// subclass for its recipe is the `Make*` factories at the top of
    /// presets-cases.cpp, one per construction.
    const std::vector<PresetCaseEntry> &GetPresetCases();

    /// Frames each case runs.
    static const int PRESET_FRAMES = 120;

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
