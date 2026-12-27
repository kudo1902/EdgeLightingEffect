// Gate gl-kit-host: a host that opts into the GL headers (gl/, the built-in
// layers, the two GL buffers). Every header under lib/include, with NO GL header
// of the host's in front (these bring glad's), compiled and linked against
// edge-lighting and glad. The bodies use the three kit pieces a host's renderer
// reaches for - ShaderProgram, GLStateScope and BindSharedBuffer - but are never
// reached: nothing here runs GL.
#include "all-public.inc"
#include "all-gl.inc"

#include <cstdlib>

namespace
{
    // Never called: it is here to be compiled and linked.
    void UnreachedKitUse(const EdgeLighting::FrameContext &ctx, const EdgeLighting::SharedBufferView &view,
                         std::unique_ptr<EdgeLighting::GLState> &fallback)
    {
        EdgeLighting::GLStateScope scope(ctx, fallback);
        EdgeLighting::ShaderProgram program("void main() {}", "void main() {}", "GateProgram");
        program.Use();
        EdgeLighting::BindSharedBuffer(view, 0);
        EdgeLighting::Framebuffer buffer("GateBuffer");
        buffer.BindTexture(1);
    }
} // namespace

int main(int argc, char **)
{
    if (argc > 100)
    {
        // Reached only by a caller that passes a hundred arguments: keeps the
        // function (and what it names) in the link without running GL.
        EdgeLighting::FrameContext ctx;
        std::unique_ptr<EdgeLighting::GLState> fallback;
        const EdgeLighting::SharedBufferRegistry registry;
        const std::shared_ptr<const EdgeLighting::SharedBufferView> view = registry.Find(EdgeLighting::SharedBufferId::NEON);
        if (view)
        {
            UnreachedKitUse(ctx, *view, fallback);
        }
    }
    return 0;
}
