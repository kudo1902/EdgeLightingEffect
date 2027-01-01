// The table-driven demo panel (demo/src/field-panel.cpp), run headless: an ImGui
// context with a fixed display size and a font atlas, no GL. Every collection holds
// two elements with two stops each, every header and tree node is forced open and
// every layer's enable is on, then the test asserts the panel DREW a widget for every
// field id of the table. The panel's own self-check is static (tree and descriptors);
// this is the runtime record, which catches a type the dispatcher dropped or a
// collection node that lost its collection id.

#include "config-field-backend.h"
#include "config/config.h"
#include "field-panel.h"
#include "util/light-ids.h"
#include "panel-labels.h"
#include "panel-widgets.h"
#include "rect-hotkeys.h"
#include "shape-rect-model.h"
#include "panel-hooks.h"
#include "shape-rect-panel.h"
#include "imgui.h"

#include <gtest/gtest.h>

#include <algorithm>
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

    /// Two of everything.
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
    // segment's id is read-only, so copying later elements down and shrinking would
    // leave each id at its slot instead of with its light.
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

    /// Two shapes with ids 3 and 7 (so an id is never a slot), and three rects:
    /// 0 on the first shape by default, 1 on shape 7, 2 on shape 3 by id.
    EdgeLighting::Config TwoShapesThreeRects()
    {
        EdgeLighting::Config config;
        config.shapes.resize(2);
        config.shapes[0].id = 3;
        config.shapes[1].id = 7;
        config.shapes[1].geometry.width = 400.0f;
        config.shapes[1].geometry.height = 300.0f;
        config.neon.enable = true;
        config.neon.rects.resize(3);
        config.neon.rects[1].shapeId = 7;
        config.neon.rects[2].shapeId = 3;
        return config;
    }

    class ShapeRectTest : public FieldPanelTest
    {
    protected:
        void Bind() { mBackend.Bind(&mConfig, &mConfig, VIEWPORT_WIDTH, VIEWPORT_HEIGHT); }

        /// The names of the followers of the shape at @p slot, "(off)" added to an idle one.
        std::vector<std::string> UsesOf(int slot)
        {
            std::vector<std::string> names;
            for (const ShapeUse &use : GetShapeUses(mBackend, slot))
            {
                names.push_back(use.isOn ? use.name : use.name + " (off)");
            }
            return names;
        }

    protected:
        EdgeLighting::Config mConfig = TwoShapesThreeRects();
        ConfigFieldBackend mBackend;
    };

    TEST_F(ShapeRectTest, NamesAShapeByIdAndARectByIndexAndTheShapeItIsOn)
    {
        Bind();
        mConfig.shapes[1].enable = false;
        mConfig.neon.rects[2].enable = false;

        EXPECT_EQ(GetShapeName(mBackend, 0), "Shape 3");
        EXPECT_EQ(GetShapeLabel(mBackend, 1), "Shape 7 - 400 x 300 (off)");
        EXPECT_EQ(GetRectLabel(mBackend, 1), "Rect 1 - on Shape 7");
        EXPECT_EQ(GetRectLabel(mBackend, 2), "Rect 2 - on Shape 3 (off)");
    }

    TEST_F(ShapeRectTest, ListsEveryFollowerOfAShapeAndWhichAreOff)
    {
        Bind();
        mConfig.debug.enable = true;
        mConfig.debug.showWireframe = true;
        mConfig.debug.shape = 7;
        mConfig.droplets.enable = true;
        mConfig.spotlight.enable = true;
        mConfig.spotlight.clipFollowsShape = false; // names a shape, follows none
        mConfig.lensFlare.enable = false;

        EXPECT_EQ(UsesOf(0), (std::vector<std::string>{"Rect 0", "Rect 2", "Droplets", "Lens flare (off)",
                                                       "Spotlight clip (off)"}));
        EXPECT_EQ(UsesOf(1), (std::vector<std::string>{"Rect 1", "Debug wireframe"}));
    }

    TEST_F(ShapeRectTest, ARemovedShapesFollowersCountForTheFirstShape)
    {
        Bind();
        FieldPanel panel;
        Frame(panel, mBackend); // builds the panel's nodes

        ASSERT_TRUE(panel.RemoveElementAt(mBackend, PanelCollectionId::SHAPES, PanelIndex(), 0));
        EXPECT_EQ(GetRectLabel(mBackend, 0), "Rect 0 - on Shape 7");
        EXPECT_EQ(GetRectLabel(mBackend, 2), "Rect 2 - on Shape 7");

        mConfig.neon.rects[0].shapeId = 99; // as only an animation can leave it
        EXPECT_EQ(GetRectLabel(mBackend, 0), "Rect 0 - on Shape 7");
    }

    TEST_F(ShapeRectTest, TheAnnotatedRectIsClampedAndAbsentWithoutRects)
    {
        Bind();
        mConfig.debug.rect = 9;
        EXPECT_EQ(GetAnnotatedRect(mBackend), 2);

        mConfig.neon.rects.clear();
        EXPECT_EQ(GetAnnotatedRect(mBackend), -1);
        FieldPanel panel;
        InstallShapeRectHooks(panel);
        panel.SetForceOpen(true);
        Frame(panel, mBackend); // an empty rect list draws
        EXPECT_EQ(panel.GetDrawnFieldIds().count(PanelFieldId::DEBUG_RECT), 1u);
    }

    // A reference missing from GetShapeReferences falls back to a bare number.
    TEST_F(ShapeRectTest, EveryFieldThatNamesAShapeIsAReference)
    {
        size_t found = 0;
        for (int i = 0; i < mBackend.GetFieldCount(); ++i)
        {
            const PanelField &field = mBackend.GetField(i);
            const std::string name = SplitPath(field.path).back();
            if (field.type != PanelType::UINT || field.readOnly ||
                (name.find("shape") == std::string::npos && name.find("Shape") == std::string::npos))
            {
                continue;
            }
            const std::vector<ShapeReference> &references = GetShapeReferences();
            EXPECT_TRUE(std::any_of(references.begin(), references.end(),
                                    [&field](const ShapeReference &r) { return r.fieldId == field.id; }))
                << field.path << " names a shape but is not in GetShapeReferences";
            found += 1;
        }
        EXPECT_EQ(found, GetShapeReferences().size());
    }

    TEST_F(ShapeRectTest, WithItsHooksThePanelStillDrawsEveryField)
    {
        Populate(mConfig);
        Bind();
        EnableGates(mBackend);
        FieldPanel panel;
        InstallShapeRectHooks(panel);
        panel.SetForceOpen(true);
        Frame(panel, mBackend);

        for (int i = 0; i < mBackend.GetFieldCount(); ++i)
        {
            EXPECT_EQ(panel.GetDrawnFieldIds().count(mBackend.GetField(i).id), 1u) << mBackend.GetField(i).path;
        }
    }

    TEST_F(ShapeRectTest, TheShapesComeFirstAndNothingSplitsTheRenderers)
    {
        // Arrange
        FieldPanel panel;
        InstallPanelHooks(panel, []() { return 0; });

        // Act
        Bind();
        Frame(panel, mBackend);

        // Assert
        const std::vector<std::string> expected = {"Shapes", "Neon", "Droplets", "Lens flare", "Spotlight", "Debug"};
        EXPECT_EQ(panel.GetHeaderLabels(), expected);
    }

    TEST_F(ShapeRectTest, AHeaderNoGroupNamesIsStillDrawnLast)
    {
        // Arrange
        FieldPanel panel;
        panel.SetHeaderGroups({{"", {"shapes"}}, {"Some", {"spotlight", "noSuchLayer"}}});

        // Act
        Bind();
        Frame(panel, mBackend);

        // Assert
        const std::vector<std::string> expected = {"Shapes", "Spotlight", "Neon", "Debug", "Droplets", "Lens flare"};
        EXPECT_EQ(panel.GetHeaderLabels(), expected);
    }

    TEST_F(ShapeRectTest, RevealOpensTheElementInTheNextDrawOnly)
    {
        Bind();
        FieldPanel panel;
        InstallShapeRectHooks(panel);
        Frame(panel, mBackend);
        ASSERT_EQ(panel.GetDrawnFieldIds().count(PanelFieldId::SHAPE_GLOW_SIDE), 0u); // two shapes start closed
        ASSERT_EQ(panel.GetDrawnFieldIds().count(PanelFieldId::RECT_SHAPE_ID), 0u);

        panel.Reveal(PanelCollectionId::SHAPES, 1);
        Frame(panel, mBackend);
        EXPECT_EQ(panel.GetDrawnFieldIds().count(PanelFieldId::SHAPE_GLOW_SIDE), 1u);
        EXPECT_EQ(panel.GetDrawnFieldIds().count(PanelFieldId::RECT_SHAPE_ID), 0u);

        // The neon's enable hides its rects: the request is dropped, not kept.
        mConfig.neon.enable = false;
        panel.Reveal(PanelCollectionId::NEON_RECTS, 1);
        Frame(panel, mBackend);
        mConfig.neon.enable = true;
        Frame(panel, mBackend);
        EXPECT_EQ(panel.GetDrawnFieldIds().count(PanelFieldId::RECT_SHAPE_ID), 0u);

        panel.Reveal(PanelCollectionId::NEON_RECTS, 1);
        Frame(panel, mBackend);
        EXPECT_EQ(panel.GetDrawnFieldIds().count(PanelFieldId::RECT_SHAPE_ID), 1u);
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

// --- The main window's per-rect hotkeys (demo/src/rect-hotkeys.h) ----------------

namespace
{
    /// Three rects, the last two on the second shape.
    EdgeLighting::Config ThreeRectsOnTwoShapes()
    {
        EdgeLighting::Config config;
        config.shapes.resize(2);
        config.shapes[0].id = 1;
        config.shapes[1].id = 2;
        config.neon.rects.resize(3);
        config.neon.rects[0].shapeId = 1;
        config.neon.rects[1].shapeId = 2;
        config.neon.rects[2].shapeId = 2;
        return config;
    }
} // namespace

TEST(RectHotkeyTest, EveryKeyEditsThePickedRectAndNoOther)
{
    for (const int key : {GLFW_KEY_R, GLFW_KEY_F, GLFW_KEY_I, GLFW_KEY_O, GLFW_KEY_LEFT_BRACKET, GLFW_KEY_RIGHT_BRACKET,
                          GLFW_KEY_P, GLFW_KEY_L})
    {
        // Arrange
        const EdgeLighting::Config before = ThreeRectsOnTwoShapes();
        EdgeLighting::Config config = before;

        // Act
        ASSERT_TRUE(EdgeLightingDemo::ApplyRectHotkey(config, 1, key)) << key;

        // Assert
        EXPECT_TRUE(config.neon.rects[0] == before.neon.rects[0]) << key;
        EXPECT_FALSE(config.neon.rects[1] == before.neon.rects[1]) << key;
        EXPECT_TRUE(config.neon.rects[2] == before.neon.rects[2]) << key;
        EXPECT_TRUE(config.shapes == before.shapes) << key;
    }
}

TEST(RectHotkeyTest, TheWindingKeyTurnsThePickedRectsShape)
{
    // Arrange
    const EdgeLighting::Config before = ThreeRectsOnTwoShapes();
    EdgeLighting::Config config = before;

    // Act
    ASSERT_TRUE(EdgeLightingDemo::ApplyRectHotkey(config, 2, GLFW_KEY_W));

    // Assert
    EXPECT_EQ(config.shapes[0].geometry.winding, before.shapes[0].geometry.winding);
    EXPECT_NE(config.shapes[1].geometry.winding, before.shapes[1].geometry.winding);
}

TEST(RectHotkeyTest, AnotherKeyAnEmptyListAndAStaleIndexAreSafe)
{
    // Arrange
    const EdgeLighting::Config before = ThreeRectsOnTwoShapes();
    EdgeLighting::Config other = before;
    EdgeLighting::Config stale = before;
    EdgeLighting::Config empty = before;
    empty.neon.rects.clear();

    // Act / Assert
    EXPECT_FALSE(EdgeLightingDemo::ApplyRectHotkey(other, 0, GLFW_KEY_Z));
    EXPECT_TRUE(other == before);
    EXPECT_FALSE(EdgeLightingDemo::ApplyRectHotkey(empty, 0, GLFW_KEY_R));
    EXPECT_TRUE(EdgeLightingDemo::ApplyRectHotkey(stale, 9, GLFW_KEY_R));
    EXPECT_FALSE(stale.neon.rects[2] == before.neon.rects[2]) << "an index past the list is the last rect";
}
