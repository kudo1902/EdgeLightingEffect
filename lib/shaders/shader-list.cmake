# The one list of GLSL programs the library embeds (E3).
#
# One entry per program, in the order the generated header declares them: the
# file name under lib/shaders/. The C++ variable is derived from it - upper
# case, '-' and '.' become '_', then '_SRC' - so wireframe.vert is
# EdgeLighting::ShaderSource::WIREFRAME_VERT_SRC and neon-glow-cover-fill.frag
# is NEON_GLOW_COVER_FILL_FRAG_SRC.
#
# A new shader is one new file and one new line here. Everything else - the
# chunks it includes, the tuning headers - is named by `#include` lines in the
# shader itself (see generate-shaders.cmake) and found by the build, not listed.
# Files that are only ever included (*.glsl) are not programs and do not belong
# here.
set(EDGE_LIGHTING_SHADERS
    wireframe.vert
    wireframe.frag
    neon.vert
    neon.frag
    neon-field-bake.frag
    neon-gather.frag
    neon-emission.frag
    neon-glow-cover.frag
    neon-glow-cover-fill.frag
    neon-blit.frag
    neon-combine.frag
    neon-resolve.frag
    neon-batch-blit.frag
    neon-batch-ring.frag
    neon-batch-ring-field.frag
    neon-batch-tile.frag
    neon-batch-tile-field.frag
    neon-field.frag
    neon-ring-field.frag
    black-rect.frag
    neon-lut-debug.frag
    neon-stop-marker.frag
    shared-buffer-debug.frag
    droplets.frag
    lens-flare.vert
    lens-flare.frag
    lens-flare-blit.frag
    spotlight.vert
    spotlight.frag
    spotlight-blit.frag
)
