// What a host does with the public headers alone: its own renderer
// (BaseRenderer), the registry and the shared-buffer view. Included by both
// host translation units, inside the translation unit's own scope, so the
// class and the function have internal linkage per unit.
namespace
{
    class HostRenderer : public EdgeLighting::BaseRenderer
    {
    public:
        bool Initialize() override { return true; }
        void Update(const EdgeLighting::FrameContext &) override {}
        void Render(const EdgeLighting::FrameContext &) override {}
        void OnConfigChanged(const EdgeLighting::Config &) override {}
        EdgeLighting::RendererId GetRendererId() const override { return mId; }

        /// What a reader does with the neon's buffer: the GL-free view.
        static int ReadNeon(const EdgeLighting::SharedBufferRegistry &registry)
        {
            const std::shared_ptr<const EdgeLighting::SharedBufferView> view =
                registry.Find(EdgeLighting::SharedBufferId::NEON);
            if (view && view->IsReady())
            {
                const uint32_t texture = view->GetTextureId();
                const glm::ivec2 viewport = view->GetViewport();
                return static_cast<int>(texture) + viewport.x + static_cast<int>(view->GetVersion());
            }
            return 0;
        }

        EdgeLighting::RendererId mId = EdgeLighting::RendererId::NONE;
    };

    int HostRendererRun()
    {
        HostRenderer renderer;
        EdgeLighting::SharedBufferRegistry registry;
        EdgeLighting::Config config;
        renderer.OnConfigChanged(config);
        // The capacities a host reads without a tuning header.
        const int caps = EdgeLighting::MAX_ARCS + EdgeLighting::MAX_SEGMENT_BOOSTS + EdgeLighting::SPOT_MAX_LAMPS;
        return (HostRenderer::ReadNeon(registry) == 0 && caps > 0) ? 0 : 1;
    }
} // namespace
