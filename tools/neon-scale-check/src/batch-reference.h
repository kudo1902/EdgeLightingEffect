#ifndef _NEON_SCALE_CHECK_BATCH_REFERENCE_H_
#define _NEON_SCALE_CHECK_BATCH_REFERENCE_H_

namespace NeonScaleCheck
{
    /// The `batch-reference` mode: several rects' glows ADD before one tone map.
    /// Holds the shared buffer to tonemap(sum E_i) built from single-rect
    /// effects, the frame to a CPU mirror of the masks, and disjoint rects to
    /// single effects drawn in turn. Returns the process exit status.
    int BatchReferenceCheck(int argc, char **argv);
}

#endif // _NEON_SCALE_CHECK_BATCH_REFERENCE_H_
