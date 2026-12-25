#include "renderer/neon/neon-tuning.h"
#include "neon/neon-common.glsl"
#include "neon/neon-pieces.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-grade.glsl"
#include "neon/neon-shade.glsl"
// ---------------------------------------------------------------------------
// The hue-invariant field's bake (pass 1f, and pass 1r for the edge ring's field):
// neonShade with the arc hue on red alone and the segment hue on green alone,
// written before the grade. fieldShade (neon-field-common.glsl) tone-maps it times
// the gathered hues.
//
// The masks below the grade are not in it: the blit applies them to the glow's
// field, and neon-ring-field.frag to the ring's. Nor are the culls: neonShade
// discards nothing here, and each composite makes them on its own grid.
//
// uGlowSide and uGlowSideSoftness reach nothing this program writes, so a compiler
// may remove both; their handles are then null.
// ---------------------------------------------------------------------------

void main() {
    NeonEdge edge;
    vec3 result = neonShade(true, edge);
    fragColor = vec4(result.r, result.g, 0.0, 1.0);
}
