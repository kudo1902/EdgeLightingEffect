#ifndef _NEON_SCALE_CHECK_SEQUENCE_STEPS_H_
#define _NEON_SCALE_CHECK_SEQUENCE_STEPS_H_

// What `sequence` draws, as plain lists of steps: the random sequences
// (sequence-random.cpp) and the hand-written ones (sequence-scripted.cpp). Plus the
// two isolation checks it ends with (sequence-isolation.cpp).

#include "harness.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    static const float SEQUENCE_DT = 1.0f / 60.0f;

    /// One frame of a sequence: the config, the frame it is drawn into,
    /// and what changed on it.
    typedef struct Step
    {
        Config config;
        glm::ivec2 viewport{0};
        std::string events;
        bool intensityMoved = false;
        /// NeonBypass shortcut bits (GLOW_HOLE, CORNER_SKIP, ...) the
        /// "normal" run is switched to on this frame: a verification
        /// toggle mid-sequence, which a scripted case uses to see that a
        /// geometry built under one setting is never reused under another.
        /// The other runs keep theirs (the shortcuts move a pixel by a
        /// level, which only "normal"'s bound allows).
        uint32_t shortcutBypass = 0;
    } Step;

    /// A hand-written sequence for `sequence --scripted`: the shapes of
    /// change a pass's reuse key has to see that the random generator
    /// reaches only by luck. Each is a list of frames drawn through every
    /// run like a random sequence, so `exact` must match `forced` byte for
    /// byte on all of them.
    typedef struct ScriptedCase
    {
        std::string name;
        std::vector<Step> steps;
    } ScriptedCase;

    /// @p frames steps of the random sequence @p seed names, the same on every
    /// platform. Up to @p maxExtras rects past the first, @p initialExtras at first.
    std::vector<Step> BuildRandomSequence(uint32_t seed, int maxExtras, int initialExtras, int frames);

    /// The scripted cases: five shapes of change the reuse keys have to
    /// see - an input that moves by a path with no config change, a rect
    /// removed and added back, a viewport change and back, an intensity
    /// move that stops, a resolution scale change - on the arcs scene and
    /// the segments scene, at the scales a host uses.
    std::vector<ScriptedCase> BuildScriptedCases();

    /// See their definitions. Each prints one line and returns its failures; both
    /// need PassRecorder::Install.
    int RectIsolationCheck();
    int TileIsolationCheck();
}

#endif // _NEON_SCALE_CHECK_SEQUENCE_STEPS_H_
