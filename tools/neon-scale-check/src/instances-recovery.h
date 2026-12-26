#ifndef _NEON_SCALE_CHECK_INSTANCES_RECOVERY_H_
#define _NEON_SCALE_CHECK_INSTANCES_RECOVERY_H_

namespace NeonScaleCheck
{
    /// The first section of `instances` (`--recovery-only` runs it alone): what
    /// the several-rects neon does after something changed or failed under it.
    /// @return the cases that failed.
    int RecoveryCases();
}

#endif // _NEON_SCALE_CHECK_INSTANCES_RECOVERY_H_
