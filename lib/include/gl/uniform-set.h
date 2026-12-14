#ifndef _EDGE_LIGHTING_UNIFORM_SET_H_
#define _EDGE_LIGHTING_UNIFORM_SET_H_

#include "gl/pass-key.h"

/// One list of a pass's uniforms that both KEYS and (from D5 on) APPLIES them,
/// so a uniform cannot be uploaded without being part of the pass's reuse key:
/// the rule "add an input to getGatherInputs" has nothing left to forget.
///
/// A pass writes its list once, an X-macro of (type, shader name, member):
///
///     #define SHADE_UNIFORMS(X) \
///         X(glm::vec2, uRectSize, rectSize) \
///         X(float, uIntensity, intensity)
///
///     struct ShadeUniforms
///     {
///         EL_UNIFORM_SET_MEMBERS(SHADE_UNIFORMS)
///         EL_UNIFORM_SET_APPEND(SHADE_UNIFORMS)
///     };
///
/// The members are value-initialised, and AppendTo adds each in list order. The
/// shader name is carried for the apply side, which resolves it to a handle
/// once after link; nothing here touches GL. Inputs that are not uniforms (the
/// target size, a region, resource Stamps) the pass appends itself.
#define EL_UNIFORM_SET_DECLARE_MEMBER_(type, uniform, member) type member{};
#define EL_UNIFORM_SET_APPEND_MEMBER_(type, uniform, member) key.Add(member);

#define EL_UNIFORM_SET_MEMBERS(LIST) LIST(EL_UNIFORM_SET_DECLARE_MEMBER_)

#define EL_UNIFORM_SET_APPEND(LIST)                       \
    void AppendTo(::EdgeLighting::PassKey &key) const     \
    {                                                     \
        LIST(EL_UNIFORM_SET_APPEND_MEMBER_)               \
    }

#endif // _EDGE_LIGHTING_UNIFORM_SET_H_
