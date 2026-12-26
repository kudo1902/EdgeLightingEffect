// Gate public-headers-host, part 2: the opposite order - every public header
// first, the host's own GL header after. A public header that defined a GL
// macro or a loader declaration would make this include fail to compile.
#include "all-public.inc"

#define GL_SILENCE_DEPRECATION 1
#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#include <GLES3/gl3.h>
#endif

#include "host-renderer.inc"

namespace HostGlLast
{
    int Run()
    {
        return HostRendererRun();
    }
} // namespace HostGlLast
