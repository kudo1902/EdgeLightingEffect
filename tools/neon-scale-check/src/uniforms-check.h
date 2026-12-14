#ifndef _NEON_SCALE_CHECK_UNIFORMS_CHECK_H_
#define _NEON_SCALE_CHECK_UNIFORMS_CHECK_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check uniforms [--verbose]`: the uniform handles
    /// (gl/uniform.h) against a real driver. Two halves.
    ///
    /// A handle's behaviour on a tiny program of the tool's own: a resolved
    /// handle uploads (read back with glGetUniform*), an unchanged value does
    /// NOT upload again (the value is changed behind the handle's back and must
    /// stay changed), a changed one does, an array handle uploads and skips the
    /// same way, and a name the program lacks gives a null handle that writes
    /// nothing and is reported to the observer as not found.
    ///
    /// Then every program of every renderer: an effect with all five layers is
    /// driven through configs that build each lazily built program (the field,
    /// the ring field, the glow coverage bake and its fill, the fill, the
    /// combine, the scaled flare and spotlight blits, every debug overlay), and
    /// every uniform name a program resolved is checked against the driver. A
    /// null handle on this DESKTOP driver is a typo, since a typo and a removed
    /// uniform both resolve null and neither logs - so a name that is not found
    /// fails unless it is on the explicit list of uniforms legitimately absent
    /// here, each with its reason (REMOVED_ON_DESKTOP in the source). It also
    /// fails if a program the list of expected ones names was never built, so
    /// a config change that stops exercising a program cannot hide its names.
    /// Returns the process exit code: non-zero on any failure.
    int UniformsCheck(int argc, char **argv);
}

#endif
