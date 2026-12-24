#define NEON_NO_CULL
#include "renderer/neon/neon-tuning.h"
#include "neon-common.glsl"
#include "neon-pieces.glsl"
#include "neon-sdf.glsl"
#include "neon-grade.glsl"
#include "neon-shade.glsl"

// One crossing tile (neon-batch-tiles.h): a rect's linear light at full
// resolution where a lower ring draws over its own, shaded as its ring would.
// Unmasked: the ring that reads it applies this rect's mask.

/// NEON_LINEAR_MAX. A uniform, and the one only the tile programs have:
/// tools/common/pass-recorder.cpp names the pass by it.
uniform float uTileCeiling;

void main() {
    NeonEdge edge;
    fragColor = vec4(min(neonShade(false, edge), vec3(uTileCeiling)), 1.0);
}
