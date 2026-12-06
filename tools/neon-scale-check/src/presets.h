#ifndef _NEON_SCALE_CHECK_PRESETS_H_
#define _NEON_SCALE_CHECK_PRESETS_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check presets generate DIR` and `presets diff A B`: the
    /// gate B5 of docs/design/architecture-redesign-plan.md holds the
    /// animation rebuild to - every preset, and every way the library composes
    /// animations, renders the same frames as before.
    ///
    /// `generate` runs each case of presets-cases.cpp (a start config, a set
    /// of animations, 120 frames at a fixed or irregular dt) and writes one
    /// text file per case, DIR/<case>.txt. Per frame it records
    ///   - the ACTIVE config: every leaf of every element, walked from the
    ///     field table, as exact float bits in hex (plus the decimal for a
    ///     reader), and every collection's size - written in full for frame
    ///     0 and as a delta from the previous frame after that;
    ///   - an FNV-1a 64 hash of the frame read back through CaptureUtil at
    ///     480 x 270, neon scale 0.5, with the flare and the spotlight
    ///     layers on.
    /// The config dump is the primary signal (exact, independent of the GPU);
    /// the hash is the secondary one and only compares between runs on the
    /// same GPU and driver.
    ///
    /// `diff` compares two such directories and returns non-zero on any
    /// difference, naming the case, the frame and the first differing field
    /// path, or "frame hash". `generate` needs a GL context (the hashes);
    /// `diff` does not.
    int PresetsCheck(int argc, char **argv);
}

#endif
