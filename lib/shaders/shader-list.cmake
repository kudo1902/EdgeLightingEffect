# The one list of GLSL programs the library embeds (E3).
#
# One entry per program, in the order the generated header declares them: the
# path under lib/shaders/. The C++ variable is derived from the file name alone,
# without its folder - upper case, '-' and '.' become '_', then '_SRC' - so
# debug/wireframe.vert is EdgeLighting::ShaderSource::WIREFRAME_VERT_SRC and two
# programs may not share a file name.
#
# One folder per layer, the same names as lib/include/renderer/: a program and
# the chunks (*.glsl) it includes sit in the folder of the layer that draws it.
# neon.vert is at the top because every layer draws with it.
#
# A new shader is one new file and one new line here. Everything else - the
# chunks it includes, the tuning headers - is named by `#include` lines in the
# shader itself (see generate-shaders.cmake) and found by the build, not listed.
# Files that are only ever included (*.glsl) are not programs and do not belong
# here.
set(EDGE_LIGHTING_SHADERS
    neon.vert

    neon/neon.frag
    neon/neon-field-bake.frag
    neon/neon-gather.frag
    neon/neon-emission.frag
    neon/neon-glow-cover.frag
    neon/neon-glow-cover-fill.frag
    neon/neon-blit.frag
    neon/neon-combine.frag
    neon/neon-resolve.frag
    neon/neon-batch-blit.frag
    neon/neon-batch-ring.frag
    neon/neon-batch-ring-field.frag
    neon/neon-batch-tile.frag
    neon/neon-batch-tile-field.frag
    neon/neon-field.frag
    neon/neon-ring-field.frag
    neon/black-rect.frag

    droplets/droplets.frag

    lens-flare/lens-flare.vert
    lens-flare/lens-flare.frag
    lens-flare/lens-flare-blit.frag

    spotlight/spotlight.vert
    spotlight/spotlight.frag
    spotlight/spotlight-blit.frag

    debug/wireframe.vert
    debug/wireframe.frag
    debug/neon-lut-debug.frag
    debug/neon-stop-marker.frag
    debug/shared-buffer-debug.frag
)
