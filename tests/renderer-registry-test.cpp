#include <gtest/gtest.h>

#include "core/edge-lighting.h"
#include "renderer/base-renderer.h"
#include "renderer/renderer-registry.h"

using namespace EdgeLighting;

namespace
{
    /// Touches no GL: the effect below is never Initialized.
    class FakeRenderer : public BaseRenderer
    {
    public:
        explicit FakeRenderer(RendererId id) : mId(id) {}
        bool Initialize() override { return true; }
        void Update(const FrameContext &) override {}
        void Render(const FrameContext &) override {}
        void OnConfigChanged(const Config &) override {}
        RendererId GetRendererId() const override { return mId; }

    private:
        RendererId mId;
    };

    RendererRegistry::Factory FakeFactory(RendererId *idOut)
    {
        return [idOut] { return std::make_shared<FakeRenderer>(*idOut); };
    }
} // namespace

TEST(RendererRegistryTest, RegisterAllocatesDistinctCustomIds)
{
    RendererRegistry registry;
    RendererId a = RendererId::NONE;
    RendererId b = RendererId::NONE;
    a = registry.Register("a", FakeFactory(&a));
    b = registry.Register("b", FakeFactory(&b));
    EXPECT_NE(a, RendererId::NONE);
    EXPECT_NE(b, RendererId::NONE);
    EXPECT_NE(a, b);
    EXPECT_FALSE(IsBuiltin(a));
    EXPECT_NE(static_cast<uint32_t>(a) & CUSTOM_ID_BIT, 0u);
    EXPECT_EQ(registry.Find("a"), a);
    EXPECT_EQ(registry.GetName(b), "b");
}

TEST(RendererRegistryTest, RegisterRefusesBadInput)
{
    RendererRegistry registry;
    RendererId id = RendererId::NONE;
    id = registry.Register("x", FakeFactory(&id));
    EXPECT_EQ(registry.Register("x", FakeFactory(&id)), RendererId::NONE);
    EXPECT_EQ(registry.Register("", FakeFactory(&id)), RendererId::NONE);
    EXPECT_EQ(registry.Register("nofactory", nullptr), RendererId::NONE);
    EXPECT_EQ(registry.Create(RendererId::NONE), nullptr);
    EXPECT_EQ(registry.Create(static_cast<RendererId>(CUSTOM_ID_BIT | 99u)), nullptr);
}

TEST(RendererRegistryTest, AllocateIdIsKnownButHasNoFactory)
{
    RendererRegistry registry;
    const RendererId id = registry.AllocateId("probe");
    EXPECT_TRUE(registry.IsKnown(id));
    EXPECT_EQ(registry.Create(id), nullptr);
    EXPECT_EQ(registry.AllocateId("probe"), RendererId::NONE);
}

TEST(RendererRegistryTest, BuiltinsKeepRegistrationOrderAndRefuseDuplicates)
{
    RendererRegistry registry;
    RendererId unused = RendererId::NONE;
    EXPECT_TRUE(registry.RegisterBuiltin(RendererLayer::DEBUG, "d", FakeFactory(&unused)));
    EXPECT_TRUE(registry.RegisterBuiltin(RendererLayer::NEON, "n", FakeFactory(&unused)));
    EXPECT_FALSE(registry.RegisterBuiltin(RendererLayer::NEON, "other", FakeFactory(&unused)));
    EXPECT_FALSE(registry.RegisterBuiltin(RendererLayer::DROPLETS, "n", FakeFactory(&unused)));
    const RendererId custom = registry.Register("c", FakeFactory(&unused));
    const std::vector<RendererId> expected = {ToId(RendererLayer::DEBUG), ToId(RendererLayer::NEON)};
    EXPECT_EQ(registry.GetDefaultOrder(), expected);
    EXPECT_TRUE(registry.IsKnown(custom));
}

TEST(RendererRegistryTest, InstanceHoldsTheFiveBuiltinsInDefaultOrder)
{
    const RendererRegistry &registry = RendererRegistry::Instance();
    const std::vector<RendererId> expected = {
        ToId(RendererLayer::NEON), ToId(RendererLayer::DROPLETS), ToId(RendererLayer::LENS_FLARE),
        ToId(RendererLayer::SPOTLIGHT), ToId(RendererLayer::DEBUG)};
    EXPECT_EQ(registry.GetDefaultOrder(), expected);
    EXPECT_EQ(EdgeLightingEffect::GetDefaultLayerOrder(), expected);

    uint32_t seen = 0;
    for (RendererId id : expected)
    {
        const uint32_t bits = static_cast<uint32_t>(id);
        // One bit, below bit 31, and no two the same: a new layer colliding
        // with a flag or with the custom range fails here.
        EXPECT_EQ(bits & (bits - 1), 0u);
        EXPECT_EQ(bits & CUSTOM_ID_BIT, 0u);
        EXPECT_EQ(seen & bits, 0u);
        seen |= bits;
        EXPECT_TRUE(IsBuiltin(id));

        // Every id is registered and named. (Creating one needs a GL
        // context: the built-ins' constructors create GL objects, so
        // `neon-scale-check host` covers Create, not this CPU binary.)
        EXPECT_TRUE(registry.IsKnown(id));
        EXPECT_FALSE(registry.GetName(id).empty());
    }
}

TEST(RendererRegistryTest, EffectAddsCustomRenderersByIdAndPermutesThem)
{
    RendererRegistry &registry = RendererRegistry::Instance();
    RendererId id = RendererId::NONE;
    id = registry.Register("test-fake-renderer", FakeFactory(&id));
    ASSERT_NE(id, RendererId::NONE);

    EdgeLightingEffect effect;
    ASSERT_TRUE(effect.AddRenderer(id));
    EXPECT_FALSE(effect.AddRenderer(id)) << "a second renderer with the same id is refused";
    RendererId other = RendererId::NONE;
    other = registry.Register("test-fake-renderer-2", FakeFactory(&other));
    ASSERT_TRUE(effect.AddRenderer(other));

    const std::vector<RendererId> first = {id, other};
    EXPECT_EQ(effect.GetLayerOrder(), first);

    const std::vector<RendererId> swapped = {other, id};
    EXPECT_TRUE(effect.SetLayerOrder(swapped));
    EXPECT_EQ(effect.GetLayerOrder(), swapped);

    EXPECT_FALSE(effect.SetLayerOrder({id})) << "a list that leaves one out is refused";
    EXPECT_EQ(effect.GetLayerOrder(), swapped);
}

TEST(RendererRegistryTest, EffectRefusesUnregisteredRenderers)
{
    EdgeLightingEffect effect;
    const RendererId foreign = static_cast<RendererId>(CUSTOM_ID_BIT | 0x7fffu);
    effect.AddRenderer(std::make_shared<FakeRenderer>(foreign));
    effect.AddRenderer(std::make_shared<FakeRenderer>(RendererId::NONE));
    EXPECT_TRUE(effect.GetLayerOrder().empty());
    EXPECT_FALSE(effect.AddRenderer(foreign));
}

TEST(RendererRegistryTest, IsValidLayerListRejectsUnknownRepeatedAndNone)
{
    const RendererId neon = ToId(RendererLayer::NEON);
    EXPECT_TRUE(EdgeLightingEffect::IsValidLayerList({}));
    EXPECT_TRUE(EdgeLightingEffect::IsValidLayerList({neon, ToId(RendererLayer::DEBUG)}));
    EXPECT_FALSE(EdgeLightingEffect::IsValidLayerList({neon, neon}));
    EXPECT_FALSE(EdgeLightingEffect::IsValidLayerList({RendererId::NONE}));
    EXPECT_FALSE(EdgeLightingEffect::IsValidLayerList({static_cast<RendererId>(1u << 20)}));
}

TEST(RendererRegistryTest, FindReturnsTheExistingIdAfterARefusedReRegister)
{
    RendererRegistry registry;
    RendererId id = RendererId::NONE;
    id = registry.Register("my-layer", FakeFactory(&id));
    ASSERT_NE(id, RendererId::NONE);

    // A second effect's setup registering the same name is refused; the host
    // finds the id it already holds.
    RendererId again = RendererId::NONE;
    EXPECT_EQ(registry.Register("my-layer", FakeFactory(&again)), RendererId::NONE);
    EXPECT_EQ(registry.Find("my-layer"), id);
}

TEST(RendererRegistryTest, CustomIdsStopBeforeBit31AndNeverWrap)
{
    // Start two short of the limit: 0x7FFFFFFE, 0x7FFFFFFF, then refuse.
    RendererRegistry registry(0x7FFFFFFEu);
    const RendererId a = registry.AllocateId("a");
    const RendererId b = registry.AllocateId("b");
    EXPECT_EQ(static_cast<uint32_t>(a), CUSTOM_ID_BIT | 0x7FFFFFFEu);
    EXPECT_EQ(static_cast<uint32_t>(b), CUSTOM_ID_BIT | 0x7FFFFFFFu);
    EXPECT_EQ(registry.AllocateId("c"), RendererId::NONE);
    EXPECT_EQ(registry.Register("d", [] { return std::shared_ptr<BaseRenderer>(); }), RendererId::NONE);
}

TEST(RendererRegistryTest, EffectRefusesARendererReportingAnotherId)
{
    RendererRegistry &registry = RendererRegistry::Instance();
    RendererId liar = RendererId::NONE;
    RendererId other = RendererId::NONE;
    other = registry.Register("test-reporting-other", [&other] { return std::make_shared<FakeRenderer>(other); });
    ASSERT_NE(other, RendererId::NONE);
    // The factory registered under `liar` builds a renderer that says it is `other`.
    liar = registry.Register("test-reporting-liar", [other] { return std::make_shared<FakeRenderer>(other); });
    ASSERT_NE(liar, RendererId::NONE);

    EdgeLightingEffect effect;
    EXPECT_FALSE(effect.AddRenderer(liar));
    EXPECT_TRUE(effect.GetLayerOrder().empty());
}
