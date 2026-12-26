// Compiled by tests/host-project/CMakeLists.txt with nothing but what the
// edge-lighting target hands out. Makes no GL call.
//
// Before any include, so the fallback in util/log-util.h cannot answer: the level
// is the one the library was built with (the test configures WARN, which no
// fallback gives). Headers with LOG_x in inline functions would otherwise differ
// between the library and the host.
#ifndef EDGE_LIGHTING_LOG_LEVEL
#error "the library's compile-time log level did not reach the host"
#elif EDGE_LIGHTING_LOG_LEVEL != 2
#error "the host's compile-time log level is not the library's"
#endif

// The library's own platform switch has a generic name: it must stay out of a host.
#if defined(PLATFORM_MACOS) || defined(PLATFORM_WINDOWS) || defined(PLATFORM_LINUX)
#error "the library's PLATFORM_ define leaked into the host"
#endif

#include "core/edge-lighting.h"
#include "gl/capture-util.h"

int main()
{
    EdgeLighting::EdgeLightingEffect effect;
    effect.SetConfig(EdgeLighting::Config());
    return effect.GetConfig() == EdgeLighting::Config() ? 0 : 1;
}
