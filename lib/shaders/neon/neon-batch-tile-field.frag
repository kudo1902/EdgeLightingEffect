#include "renderer/neon/neon-tuning.h"
#include "neon/neon-grade.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-field-common.glsl"
#include "neon/neon-ring-lookup.glsl"

// neon-batch-tile.frag with the rect's light read from its ring's baked field,
// on the frames its ring is drawn through that field.

uniform float uTileCeiling; ///< As neon-batch-tile.frag's.

void main() {
    vec3 light = fieldLinear(texelFetch(uField, ringTexel(vPos), 0).rg);
    fragColor  = vec4(min(light, vec3(uTileCeiling)), 1.0);
}
