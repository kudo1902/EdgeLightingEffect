#include "shape-rect-panel.h"
#include "shape-rect-model.h"

#include "imgui.h"

#include <algorithm>

namespace DemoCommon
{
    namespace
    {
        const ImVec4 SHARED_COLOR(0.95f, 0.75f, 0.15f, 1.0f);
        constexpr const char *ABOUT_SHAPE = "A shape is an outline: its place, size, corners, winding and glow side.";
        constexpr const char *ABOUT_RECT = "A rect is a neon light drawn on a shape: its colours, line, glow and lights.";

        /// Continue the current line when an item @p width wide still fits on it.
        void SameLineIfFits(float width)
        {
            const float next = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width;
            if (next < ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x)
            {
                ImGui::SameLine();
            }
        }

        float ButtonWidth(const std::string &label)
        {
            return ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        }

        /// A button that jumps to @p rect. The rects are hidden while the neon is
        /// off, so there is nothing to jump to and the button says so.
        void DrawRectButton(FieldBackend &backend, FieldPanel &panel, int rect, const std::string &label)
        {
            const PanelField *enable = backend.FindField(PanelFieldId::NEON_ENABLE);
            FieldValue neon;
            const bool hidden = enable != nullptr && backend.GetValue(*enable, PanelIndex(), neon) && !neon.b;
            ImGui::PushID(rect);
            ImGui::BeginDisabled(hidden);
            if (ImGui::SmallButton(label.c_str()))
            {
                panel.Reveal(PanelCollectionId::NEON_RECTS, rect);
            }
            ImGui::EndDisabled();
            if (hidden && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            {
                ImGui::SetTooltip("The neon is off: tick Enable under Neon to see its rects.");
            }
            ImGui::PopID();
        }

        void DrawShapeButton(FieldPanel &panel, int slot, const std::string &label)
        {
            ImGui::PushID(slot);
            if (ImGui::SmallButton(label.c_str()))
            {
                panel.Reveal(PanelCollectionId::SHAPES, slot);
            }
            ImGui::PopID();
        }

        /// The names a shape reference can hold. 0 stays an entry of its own: it
        /// follows whichever shape is first, which an id does not.
        FieldChoices ShapeChoices(FieldBackend &backend, int current)
        {
            FieldChoices choices;
            choices.options.emplace_back(0, "First shape (now " + GetShapeName(backend, 0) + ")");
            const PanelField *idField = backend.FindField(PanelFieldId::SHAPE_ID);
            const int count = backend.GetCount(PanelCollectionId::SHAPES, PanelIndex());
            for (int slot = 0; idField != nullptr && slot < count; ++slot)
            {
                PanelIndex index;
                index.item = slot;
                FieldValue id;
                if (backend.GetValue(*idField, index, id))
                {
                    choices.options.emplace_back(id.i, GetShapeLabel(backend, slot));
                }
            }
            choices.missing = "Shape " + std::to_string(current) + " is gone (using " + GetShapeName(backend, 0) + ")";
            return choices;
        }

        FieldChoices RectChoices(FieldBackend &backend, int current)
        {
            FieldChoices choices;
            const int count = backend.GetCount(PanelCollectionId::NEON_RECTS, PanelIndex());
            for (int rect = 0; rect < count; ++rect)
            {
                choices.options.emplace_back(rect, GetRectLabel(backend, rect));
            }
            const int used = GetAnnotatedRect(backend);
            choices.missing = used < 0 ? "No rects"
                                       : GetRectName(current) + " is gone (using " + GetRectName(used) + ")";
            return choices;
        }

        std::string ShapeTitle(FieldBackend &backend, const PanelIndex &index)
        {
            const std::vector<ShapeUse> uses = GetShapeUses(backend, index.item);
            const auto rects = std::count_if(uses.begin(), uses.end(), [](const ShapeUse &use) { return use.rect >= 0; });
            const std::string count = rects == 0 ? "no rects" : std::to_string(rects) + (rects == 1 ? " rect" : " rects");
            return GetShapeLabel(backend, index.item) + ", " + count;
        }

        /// Under a shape's title: who uses it, and a warning when several rects do.
        void DrawShapeIntro(FieldBackend &backend, FieldPanel &panel, const PanelIndex &index)
        {
            const std::vector<ShapeUse> uses = GetShapeUses(backend, index.item);
            std::string rectNames;
            int rects = 0;
            ImGui::TextUnformatted(uses.empty() ? "Used by nothing" : "Used by");
            for (const ShapeUse &use : uses)
            {
                const std::string label = use.isOn ? use.name : use.name + " (off)";
                if (use.rect >= 0)
                {
                    SameLineIfFits(ButtonWidth(label));
                    DrawRectButton(backend, panel, use.rect, label);
                    rectNames += (rects == 0 ? "" : ", ") + use.name;
                    rects += 1;
                    continue;
                }
                SameLineIfFits(ImGui::CalcTextSize(label.c_str()).x);
                ImGui::TextDisabled("%s", label.c_str());
            }
            if (rects > 1)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, SHARED_COLOR);
                ImGui::TextWrapped("Shared: an edit here changes %s together.", rectNames.c_str());
                ImGui::PopStyleColor();
            }
        }

        /// Under a shape reference: a jump to the shape it resolves to.
        void DrawGoToShape(FieldBackend &backend, FieldPanel &panel, int fieldId, const PanelIndex &index)
        {
            const PanelField *field = backend.FindField(fieldId);
            FieldValue id;
            if (field == nullptr || !backend.GetValue(*field, index, id))
            {
                return;
            }
            const int slot = ShapeSlotOfId(backend, id.i);
            DrawShapeButton(panel, slot, "Edit " + GetShapeName(backend, slot));
        }

        /// Under debug.rect: a jump to the rect, and a way to bring the wireframe
        /// to it when that is around another shape.
        void DrawAnnotatedRectNote(FieldBackend &backend, FieldPanel &panel)
        {
            const int rect = GetAnnotatedRect(backend);
            const PanelField *boxField = backend.FindField(PanelFieldId::DEBUG_SHAPE);
            const PanelField *idField = backend.FindField(PanelFieldId::SHAPE_ID);
            FieldValue box;
            if (rect < 0 || boxField == nullptr || idField == nullptr ||
                !backend.GetValue(*boxField, PanelIndex(), box))
            {
                return;
            }
            DrawRectButton(backend, panel, rect, "Edit " + GetRectName(rect));

            const int boxSlot = ShapeSlotOfId(backend, box.i);
            PanelIndex rectShape;
            rectShape.item = ShapeSlotOfRect(backend, rect);
            if (boxSlot == rectShape.item)
            {
                return;
            }
            const std::string shapeName = GetShapeName(backend, rectShape.item);
            ImGui::PushStyleColor(ImGuiCol_Text, SHARED_COLOR);
            ImGui::TextWrapped("The wireframe is around %s, but %s is on %s.", GetShapeName(backend, boxSlot).c_str(),
                               GetRectName(rect).c_str(), shapeName.c_str());
            ImGui::PopStyleColor();
            FieldValue id;
            if (ImGui::SmallButton(("Move the wireframe to " + shapeName).c_str()) &&
                backend.GetValue(*idField, rectShape, id))
            {
                backend.SetValue(*boxField, PanelIndex(), id);
            }
        }

        /// One shape of the map, its rects under it.
        void DrawMapShape(FieldBackend &backend, FieldPanel &panel, int slot, int &targetRect)
        {
            ImGui::PushID(slot);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(GetShapeLabel(backend, slot).c_str());
            ImGui::SameLine();
            DrawShapeButton(panel, slot, "Edit shape");

            ImGui::Indent();
            bool hasRect = false;
            std::string layers;
            for (const ShapeUse &use : GetShapeUses(backend, slot))
            {
                if (use.rect < 0)
                {
                    if (use.isOn)
                    {
                        layers += (layers.empty() ? "" : ", ") + use.name;
                    }
                    continue;
                }
                hasRect = true;
                const std::string label = use.isOn ? use.name : use.name + " (off)";
                if (ImGui::RadioButton(label.c_str(), targetRect == use.rect))
                {
                    targetRect = use.rect;
                }
                ImGui::SameLine();
                DrawRectButton(backend, panel, use.rect, "Edit rect");
            }
            if (!hasRect)
            {
                ImGui::TextDisabled("no rects");
            }
            if (!layers.empty())
            {
                ImGui::TextDisabled("also: %s", layers.c_str());
            }
            ImGui::Unindent();
            ImGui::PopID();
        }
    } // namespace

    void InstallShapeRectHooks(FieldPanel &panel)
    {
        FieldPanel *target = &panel;

        CollectionStyle shapes;
        shapes.removeHelp = "What uses a removed shape moves to the first shape left.";
        shapes.title = ShapeTitle;
        shapes.intro = [target](FieldBackend &b, const PanelIndex &index) { DrawShapeIntro(b, *target, index); };
        shapes.key = [](FieldBackend &b, const PanelIndex &index)
        {
            const PanelField *field = b.FindField(PanelFieldId::SHAPE_ID);
            FieldValue id;
            return field != nullptr && b.GetValue(*field, index, id) ? id.i : index.item;
        };
        panel.SetCollectionStyle(PanelCollectionId::SHAPES, shapes);

        CollectionStyle rects;
        rects.title = [](FieldBackend &b, const PanelIndex &index) { return GetRectLabel(b, index.rect); };
        panel.SetCollectionStyle(PanelCollectionId::NEON_RECTS, rects);

        for (const ShapeReference &reference : GetShapeReferences())
        {
            const int fieldId = reference.fieldId;
            panel.SetChoices(fieldId, reference.label, ShapeChoices);
            panel.SetNote(fieldId, [target, fieldId](FieldBackend &b, const PanelIndex &index)
                          { DrawGoToShape(b, *target, fieldId, index); });
        }
        panel.SetLeading(PanelFieldId::RECT_SHAPE_ID);

        panel.SetChoices(PanelFieldId::DEBUG_RECT, "Annotated rect", RectChoices);
        panel.SetNote(PanelFieldId::DEBUG_RECT,
                      [target](FieldBackend &b, const PanelIndex &) { DrawAnnotatedRectNote(b, *target); });
    }

    void DrawShapeRectMap(FieldBackend &backend, FieldPanel &panel, int &targetRect)
    {
        if (!ImGui::CollapsingHeader("Shapes and rects", ImGuiTreeNodeFlags_DefaultOpen))
        {
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", ABOUT_SHAPE);
        ImGui::TextWrapped("%s", ABOUT_RECT);
        ImGui::PopStyleColor();

        const int shapes = backend.GetCount(PanelCollectionId::SHAPES, PanelIndex());
        for (int slot = 0; slot < shapes; ++slot)
        {
            DrawMapShape(backend, panel, slot, targetRect);
        }

        if (backend.GetCount(PanelCollectionId::NEON_RECTS, PanelIndex()) <= 0)
        {
            return;
        }
        ImGui::TextWrapped("Tools act on %s: colour picker, clip copy, new lamps, new animations and "
                           "the main window's hotkeys.",
                           GetRectName(targetRect).c_str());
    }
} // namespace DemoCommon
