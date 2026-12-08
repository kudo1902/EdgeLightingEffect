// The table-driven demo panel (demo-common/src/field-panel.cpp), run headless: an
// ImGui context with a fixed display size and a font atlas, no GL. Every
// collection holds two elements with two stops each (the preserved pool
// included), every header and tree node is forced open and every layer's enable
// is on, then the test asserts the panel DREW a widget for every field id of the
// table. The panel's own self-check is static (tree and descriptors); this is
// the runtime record, which catches a type the dispatcher dropped or a
// collection node that lost its collection id.

#include "config-field-backend.h"
#include "core/config.h"
#include "field-panel.h"
#include "util/light-ids.h"
#include "panel-labels.h"
#include "panel-widgets.h"
#include "imgui.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
    using namespace DemoCommon;

    constexpr int ELEMENTS = 2;
    constexpr int STOPS = 2;
    constexpr int FRAMES = 3;
    constexpr float DISPLAY_SIZE = 4096.0f;
    constexpr float VIEWPORT_WIDTH = 1920.0f;
    constexpr float VIEWPORT_HEIGHT = 1080.0f;

    void GiveStops(std::vector<EdgeLighting::ColorStop> &stops)
    {
        stops.resize(STOPS);
    }

    /// Two of everything, preserved pool included.
    void Populate(EdgeLighting::Config &config)
    {
        config.neon.rects.resize(ELEMENTS);
        for (EdgeLighting::NeonRectConfig &rect : config.neon.rects)
        {
            GiveStops(rect.colorStops);
            rect.arcs.resize(ELEMENTS);
            EdgeLighting::LightIds::AssignMissingIds(rect.arcs);
            for (EdgeLighting::Arc &arc : rect.arcs)
            {
                GiveStops(arc.colorStops);
            }
            rect.segmentBoosts.resize(ELEMENTS);
            EdgeLighting::LightIds::AssignMissingIds(rect.segmentBoosts);
            for (EdgeLighting::SegmentBoost &segment : rect.segmentBoosts)
            {
                GiveStops(segment.colorStops);
            }
            rect.preservedSegmentBoosts.resize(ELEMENTS);
            for (EdgeLighting::PreservedSegment &preserved : rect.preservedSegmentBoosts)
            {
                preserved.id = static_cast<uint32_t>(&preserved - rect.preservedSegmentBoosts.data()) + 1;
                GiveStops(preserved.segment.colorStops);
            }
        }
        config.spotlight.lamps.resize(ELEMENTS);
    }

    /// Switch on every group-level and rect-level `enable` so nothing is hidden.
    void EnableGates(FieldBackend &backend)
    {
        for (int i = 0; i < backend.GetFieldCount(); ++i)
        {
            const PanelField &field = backend.GetField(i);
            const std::string &path = field.path;
            const bool isEnable = path.size() >= 6 && path.compare(path.size() - 6, 6, "enable") == 0;
            const bool inLamp = field.collection == PanelCollectionId::LAMPS;
            if (!isEnable || field.type != PanelType::BOOL || inLamp)
            {
                continue;
            }
            for (int rect = 0; rect < ELEMENTS; ++rect)
            {
                PanelIndex index;
                index.rect = rect;
                FieldValue on;
                on.b = true;
                backend.SetValue(field, index, on);
            }
        }
    }

    class FieldPanelTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            ImGui::CreateContext();
            ImGuiIO &io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(DISPLAY_SIZE, DISPLAY_SIZE);
            io.DeltaTime = 1.0f / 60.0f;
            unsigned char *pixels = nullptr;
            int width = 0;
            int height = 0;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        }

        void TearDown() override { ImGui::DestroyContext(); }

        void Frame(FieldPanel &panel, FieldBackend &backend)
        {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(ImVec2(DISPLAY_SIZE, DISPLAY_SIZE));
            ImGui::Begin("panel");
            panel.Draw(backend);
            ImGui::End();
            ImGui::Render();
        }
    };

    TEST_F(FieldPanelTest, DrawsAWidgetForEveryFieldOfTheTable)
    {
        EdgeLighting::Config config;
        Populate(config);
        EdgeLighting::Config active = config;
        ConfigFieldBackend backend;
        backend.Bind(&config, &active, VIEWPORT_WIDTH, VIEWPORT_HEIGHT);
        EnableGates(backend);

        FieldPanel panel;
        panel.SetForceOpen(true);
        for (int i = 0; i < FRAMES; ++i)
        {
            Frame(panel, backend);
        }

        std::vector<std::string> missing;
        for (int i = 0; i < backend.GetFieldCount(); ++i)
        {
            const PanelField &field = backend.GetField(i);
            if (panel.GetDrawnFieldIds().count(field.id) == 0)
            {
                missing.push_back(std::to_string(field.id) + " " + field.path);
            }
        }
        for (const std::string &name : missing)
        {
            ADD_FAILURE() << "no widget was drawn for field " << name;
        }
        EXPECT_TRUE(missing.empty());
    }

    // The panel's per-element Remove goes through the backend's Erase: an arc's and a
    // segment's id is read-only, so the old "copy later elements down, then shrink"
    // would have left each id at its slot instead of with its light.
    TEST_F(FieldPanelTest, RemoveErasesTheElementAndTheIdsStayWithTheirLights)
    {
        EdgeLighting::Config config;
        Populate(config);
        config.neon.rects[0].arcs.resize(3);
        EdgeLighting::LightIds::AssignMissingIds(config.neon.rects[0].arcs);
        config.neon.rects[0].arcs[0].intensity = 0.5f;
        config.neon.rects[0].arcs[1].intensity = 1.5f;
        config.neon.rects[0].arcs[2].intensity = 2.5f;
        EdgeLighting::Config active = config;
        ConfigFieldBackend backend;
        backend.Bind(&config, &active, VIEWPORT_WIDTH, VIEWPORT_HEIGHT);

        FieldPanel panel;
        panel.SetForceOpen(true);
        Frame(panel, backend); // builds the panel's nodes

        PanelIndex parent;
        parent.rect = 0;
        ASSERT_TRUE(panel.RemoveElementAt(backend, PanelCollectionId::ARCS, parent, 1));

        const std::vector<EdgeLighting::Arc> &arcs = config.neon.rects[0].arcs;
        ASSERT_EQ(arcs.size(), 2u);
        EXPECT_EQ(arcs[0].intensity, 0.5f);
        EXPECT_EQ(arcs[1].intensity, 2.5f);
        EXPECT_EQ(arcs[0].id, 1u);
        EXPECT_EQ(arcs[1].id, 3u); // the third arc kept ITS id, not slot 2's
    }

    TEST(PanelWidgets, MergeEditWritesOnlyTheComponentThatChanged)
    {
        PanelField field;
        field.type = PanelType::VEC3;
        field.min = 0.0;
        field.max = 10.0;
        FieldValue base;
        base.f[0] = 1.0f;
        base.f[1] = 2.0f;
        base.f[2] = 3.0f;
        FieldValue shown = base; // what an animation shows: other components moved away from base
        shown.f[0] = 5.0f;
        shown.f[1] = 6.0f;
        shown.f[2] = 7.0f;
        FieldValue edited = shown;
        edited.f[1] = 99.0f; // the user drags the middle component

        const FieldValue merged = MergeEdit(field, base, shown, edited);

        EXPECT_EQ(merged.f[0], 1.0f);
        EXPECT_EQ(merged.f[1], 10.0f); // clamped to [min, max]
        EXPECT_EQ(merged.f[2], 3.0f);
    }

    TEST(PanelLabels, AcronymsAreCapitalsAndAnglesKeepADecimal)
    {
        EXPECT_EQ(Humanize("gradientLutSize"), "Gradient LUT size");
        EXPECT_STREQ(FormatFor(540.0), "%.1f"); // a lamp angle drags in tenths of a degree
        EXPECT_STREQ(FormatFor(1920.0), "%.0f");
    }
} // namespace
