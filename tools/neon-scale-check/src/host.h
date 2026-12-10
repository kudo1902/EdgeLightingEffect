#ifndef _NEON_SCALE_CHECK_HOST_H_
#define _NEON_SCALE_CHECK_HOST_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check host [--only CASE] [--dump DIR] [--verbose]`: the
    /// effect drawn into a SUB-RECTANGLE of a larger target - the mode a host
    /// uses to put it in a panel of its window - against the same effect
    /// drawn into a whole target at origin 0.
    ///
    /// Per case (a layer set and its config) two effects run in lockstep, one
    /// into a frame-sized target (the reference), one through
    /// `EdgeLightingEffect::Render(fbo, origin, size)` into a larger host target
    /// prefilled with a position-dependent pattern. Per frame, in four modes
    /// (aligned origin 128,64; odd origin 173,91; the origin alternating every
    /// frame; the odd origin under a host scissor):
    ///   A. the host region equals the reference byte for byte, all channels
    ///      (under the scissor: inside the scissor box, and the prefill's
    ///      clear colour in the rest of the region);
    ///   B. every pixel outside the region, the 1 px ring round it included,
    ///      equals the prefill;
    ///   C. the framebuffer and the viewport are the ones asked for after the
    ///      frame;
    ///   D. a probe renderer before and after the layers is handed the
    ///      context the host passed, finds the target bound and the viewport
    ///      set on entry to both phases, and sees the clock time and step.
    /// Cases with the neon also compare the shared buffer, texel for texel.
    /// See README.md for the gl_FragCoord readers this exists to guard.
    /// Returns the process exit code: non-zero on any mismatch.
    int HostCheck(int argc, char **argv);
}

#endif
