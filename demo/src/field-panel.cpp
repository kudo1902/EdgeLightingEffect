#include "field-panel.h"
#include "panel-labels.h"
#include "panel-widgets.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>

namespace DemoCommon
{
    namespace
    {
        /// Least elements a collection keeps through the panel's Remove button:
        /// the demos always keep one rect (every per-rect tool addresses one) and
        /// a base gradient needs a stop to be a gradient.
        int MinCount(PanelCollectionId id)
        {
            return (id == PanelCollectionId::NEON_RECTS || id == PanelCollectionId::RECT_STOPS ||
                    id == PanelCollectionId::SHAPES)
                       ? 1
                       : 0;
        }

        /// Collections whose elements get a per-element Remove button: not the
        /// rects (the demos keep one).
        bool HasElementRemove(PanelCollectionId id)
        {
            return id == PanelCollectionId::ARCS || id == PanelCollectionId::SEGMENTS ||
                   id == PanelCollectionId::LAMPS || id == PanelCollectionId::SHAPES ||
                   id == PanelCollectionId::RECT_STOPS ||
                   id == PanelCollectionId::ARC_STOPS || id == PanelCollectionId::SEGMENT_STOPS;
        }

        /// A field that stays visible while its layer's `enable` is off: it is a
        /// mode of the neon (Opaque Only), not of the overlay layer whose enable
        /// it shares a struct with.
        bool IsAlwaysVisible(int fieldId)
        {
            return fieldId == PanelFieldId::DEBUG_OPAQUE_ONLY;
        }

        /// The index with the one component a collection's elements set.
        PanelIndex WithElement(PanelIndex index, PanelCollectionId id, int element)
        {
            switch (id)
            {
            case PanelCollectionId::NEON_RECTS:
            {
                index.rect = element;
                break;
            }
            case PanelCollectionId::ARCS:
            case PanelCollectionId::SEGMENTS:
            case PanelCollectionId::LAMPS:
            case PanelCollectionId::SHAPES:
            {
                index.item = element;
                break;
            }
            case PanelCollectionId::RECT_STOPS:
            case PanelCollectionId::ARC_STOPS:
            case PanelCollectionId::SEGMENT_STOPS:
            {
                index.stop = element;
                break;
            }
            default:
            {
                break;
            }
            }
            return index;
        }

        /// Why the panel cannot draw @p field, or nullptr when it can.
        const char *WhyUndrawable(const PanelField &field)
        {
            const bool isColorType = field.type == PanelType::VEC3 || field.type == PanelType::VEC4;
            if ((field.hint == PanelHint::COLOR || field.hint == PanelHint::COLOR_HDR) && !isColorType)
            {
                return "a colour hint on a field that is not a VEC3 / VEC4";
            }
            if (field.hint == PanelHint::APP_POSITION && field.type != PanelType::VEC2)
            {
                return "an APP_POSITION hint on a field that is not a VEC2";
            }
            if (field.type == PanelType::ENUM &&
                (field.enumCount <= 0 || static_cast<int>(field.enumNames.size()) != field.enumCount))
            {
                return "an ENUM whose names do not match its value count";
            }
            if (!field.readOnly && field.type != PanelType::BOOL && field.type != PanelType::ENUM &&
                !(field.softMin <= field.softMax && field.softMax < static_cast<double>(FLT_MAX)))
            {
                return "no finite soft range to slide over";
            }
            if (field.path.empty() || field.path.find('.') == std::string::npos)
            {
                return "a path with no group (it has no header to sit under)";
            }
            return nullptr;
        }
    } // namespace

    // -----------------------------------------------------------------------
    // Tree
    // -----------------------------------------------------------------------

    int FieldPanel::findChild(int parent, const std::string &name) const
    {
        for (const Item &item : mNodes[static_cast<size_t>(parent)].items)
        {
            if (item.isNode && mNodes[static_cast<size_t>(item.index)].name == name)
            {
                return item.index;
            }
        }
        return -1;
    }

    /// Add one field to the tree: its path's nodes as needed, then its leaf.
    void FieldPanel::addField(FieldBackend &backend, int fi)
    {
        const PanelField &field = backend.GetField(fi);
        const std::vector<std::string> parts = SplitPath(field.path);
        if (parts.size() < 2)
        {
            return; // reported by the self-check
        }

        int node = 0;
        int lastCollectionNode = -1;
        for (size_t c = 0; c + 1 < parts.size(); ++c)
        {
            int child = findChild(node, parts[c]);
            if (child < 0)
            {
                Node made;
                made.name = parts[c];
                made.isCollection = parts[c].size() > 2 && parts[c].compare(parts[c].size() - 2, 2, "[]") == 0;
                const std::string base = made.isCollection ? parts[c].substr(0, parts[c].size() - 2) : parts[c];
                made.label = Humanize(base);
                made.element = Humanize(Singular(base));
                made.depth = mNodes[static_cast<size_t>(node)].depth + 1;
                mNodes.push_back(made);
                child = static_cast<int>(mNodes.size()) - 1;
                Item item;
                item.isNode = true;
                item.index = child;
                mNodes[static_cast<size_t>(node)].items.push_back(item);
            }
            node = child;
            if (mNodes[static_cast<size_t>(node)].isCollection)
            {
                lastCollectionNode = node;
            }
        }
        if (lastCollectionNode >= 0 && field.collection != PanelCollectionId::NONE)
        {
            mNodes[static_cast<size_t>(lastCollectionNode)].collection = field.collection;
        }

        Leaf leaf;
        leaf.field = fi;
        leaf.name = parts.back();
        leaf.label = Humanize(leaf.name);
        for (const std::string &name : field.enumNames)
        {
            leaf.enumItems.push_back(name.c_str());
        }
        mLeaves.push_back(leaf);
        Item item;
        item.isNode = false;
        item.index = static_cast<int>(mLeaves.size()) - 1;
        mNodes[static_cast<size_t>(node)].items.push_back(item);
    }

    /// Decide what each node is: a gate, a one-row list, or a collection that
    /// no field named (a table the panel cannot draw - logged once).
    void FieldPanel::classifyNodes(FieldBackend &backend)
    {
        for (Node &node : mNodes)
        {
            // A layer's enable, and a rect's, gate the rest of their group.
            node.isGate = (node.depth == 1 && !node.isCollection) || (node.isCollection && node.collection == PanelCollectionId::NEON_RECTS);

            if (node.isCollection && node.collection == PanelCollectionId::NONE)
            {
                std::fprintf(stderr, "field-panel: collection node '%s' has no collection id: none of its fields is drawn\n",
                             node.name.c_str());
            }

            // A colour stop (a position and a colour) is one row, not a tree node.
            if (node.isCollection && !node.items.empty() && node.items.size() <= 2)
            {
                bool compact = true;
                for (const Item &item : node.items)
                {
                    if (item.isNode)
                    {
                        compact = false;
                        break;
                    }
                    const PanelField &field = backend.GetField(mLeaves[static_cast<size_t>(item.index)].field);
                    const bool isColor = (field.type == PanelType::VEC3 || field.type == PanelType::VEC4) &&
                                         (field.hint == PanelHint::COLOR || field.hint == PanelHint::COLOR_HDR);
                    compact = compact && (field.type == PanelType::FLOAT || isColor);
                }
                node.isCompact = compact;
            }
        }
    }

    /// Put the root's headers in the order of the groups, and note where each
    /// titled group starts.
    void FieldPanel::orderHeaders()
    {
        mGroupTitles.clear();
        std::vector<Item> rest = mNodes[0].items;
        std::vector<Item> ordered;
        for (const HeaderGroup &group : mHeaderGroups)
        {
            bool isFirst = true;
            for (const std::string &header : group.headers)
            {
                const auto found = std::find_if(rest.begin(), rest.end(), [&](const Item &item)
                                                {
                    const std::string &name = mNodes[static_cast<size_t>(item.index)].name;
                    return item.isNode && (name == header || name == header + "[]"); });
                if (found == rest.end())
                {
                    continue;
                }
                if (isFirst && !group.title.empty())
                {
                    mGroupTitles[found->index] = group.title;
                }
                isFirst = false;
                ordered.push_back(*found);
                rest.erase(found);
            }
        }
        ordered.insert(ordered.end(), rest.begin(), rest.end());
        mNodes[0].items = ordered;
    }

    std::vector<std::string> FieldPanel::GetHeaderLabels() const
    {
        std::vector<std::string> labels;
        if (!mBuilt)
        {
            return labels;
        }
        for (const Item &item : mNodes[0].items)
        {
            if (item.isNode)
            {
                labels.push_back(mNodes[static_cast<size_t>(item.index)].label);
            }
        }
        return labels;
    }

    void FieldPanel::build(FieldBackend &backend)
    {
        mNodes.clear();
        mLeaves.clear();
        mNodes.emplace_back();
        for (int fi = 0; fi < backend.GetFieldCount(); ++fi)
        {
            addField(backend, fi);
        }
        classifyNodes(backend);
        orderHeaders();
        mBuilt = true;
    }

    // -----------------------------------------------------------------------
    // Coverage self-check
    // -----------------------------------------------------------------------

    /// Computed without drawing: every field of the table must have a widget (be
    /// reachable in the tree and drawable) or be on the skip list. One stderr
    /// line per field that is neither; a clean run prints nothing. It checks
    /// the tree and the descriptors only - that a widget is really drawn is
    /// what GetDrawnFieldIds and the field-panel test cover.
    void FieldPanel::selfCheck(FieldBackend &backend)
    {
        std::vector<bool> reachable(static_cast<size_t>(backend.GetFieldCount()), false);
        for (const Leaf &leaf : mLeaves)
        {
            reachable[static_cast<size_t>(leaf.field)] = true;
        }

        for (int fi = 0; fi < backend.GetFieldCount(); ++fi)
        {
            const PanelField &field = backend.GetField(fi);
            if (std::find(mSkipped.begin(), mSkipped.end(), field.id) != mSkipped.end())
            {
                continue;
            }

            const char *why = nullptr;
            if (!reachable[static_cast<size_t>(fi)])
            {
                why = "not reachable from any header";
            }
            else if (WhyUndrawable(field) != nullptr)
            {
                why = WhyUndrawable(field);
            }
            else if (field.collection != PanelCollectionId::NONE)
            {
                PanelCollection info;
                if (!backend.GetCollection(field.collection, info))
                {
                    why = "its collection is unknown to the backend";
                }
            }
            if (why != nullptr)
            {
                std::fprintf(stderr, "field-panel: field %d (%s) is neither drawn nor skipped: %s\n",
                             field.id, field.path.c_str(), why);
            }
        }
    }

    // -----------------------------------------------------------------------
    // Drawing
    // -----------------------------------------------------------------------

    void FieldPanel::SetAddSeed(PanelCollectionId collection, const AddSeed &seed)
    {
        mSeeds.emplace_back(collection, seed);
    }

    void FieldPanel::SetNote(int fieldId, const Note &note)
    {
        mNotes.emplace_back(fieldId, note);
    }

    void FieldPanel::SetChoices(int fieldId, const std::string &label, const Choices &choices)
    {
        mChoices[fieldId] = std::make_pair(label, choices);
    }

    void FieldPanel::SetCollectionStyle(PanelCollectionId collection, const CollectionStyle &style)
    {
        mStyles[collection] = style;
    }

    const CollectionStyle *FieldPanel::findStyle(PanelCollectionId collection) const
    {
        const auto found = mStyles.find(collection);
        return found == mStyles.end() ? nullptr : &found->second;
    }

    void FieldPanel::Reveal(PanelCollectionId collection, int element)
    {
        mPendingReveal = collection;
        mPendingElement = element;
    }

    /// Whether @p node is, or holds, the collection being revealed.
    bool FieldPanel::isOnRevealPath(int nodeIndex) const
    {
        if (mReveal == PanelCollectionId::NONE)
        {
            return false;
        }
        const Node &node = mNodes[static_cast<size_t>(nodeIndex)];
        return (node.isCollection && node.collection == mReveal) ||
               std::any_of(node.items.begin(), node.items.end(),
                           [this](const Item &item) { return item.isNode && isOnRevealPath(item.index); });
    }

    void FieldPanel::drawRemoveHelp(PanelCollectionId collection) const
    {
        const CollectionStyle *style = findStyle(collection);
        if (style != nullptr)
        {
            ShowTooltip(style->removeHelp);
        }
    }

    void FieldPanel::openNext() const
    {
        if (mForceOpen)
        {
            ImGui::SetNextItemOpen(true);
        }
    }

    void FieldPanel::Draw(FieldBackend &backend)
    {
        if (!mBuilt)
        {
            build(backend);
            selfCheck(backend);
        }

        // A button inside the panel asks mid-draw, after its target may have been
        // drawn already, so a request always waits for the next Draw.
        mReveal = mPendingReveal;
        mRevealElement = mPendingElement;
        mPendingReveal = PanelCollectionId::NONE;

        for (const Item &item : mNodes[0].items)
        {
            if (item.isNode)
            {
                const auto title = mGroupTitles.find(item.index);
                if (title != mGroupTitles.end())
                {
                    ImGui::SeparatorText(title->second.c_str());
                }
                drawNode(backend, item.index, PanelIndex());
            }
        }
    }

    /// One top-level header (neon, debug, droplets, ...).
    void FieldPanel::drawNode(FieldBackend &backend, int nodeIndex, PanelIndex index)
    {
        const Node &node = mNodes[static_cast<size_t>(nodeIndex)];
        ImGui::PushID(nodeIndex);
        const ImGuiTreeNodeFlags flags = (node.name == "debug") ? 0 : ImGuiTreeNodeFlags_DefaultOpen;
        openNext();
        if (isOnRevealPath(nodeIndex))
        {
            ImGui::SetNextItemOpen(true);
        }
        if (ImGui::CollapsingHeader(node.label.c_str(), flags))
        {
            // A collection at the top level (the shapes) is a list under its own
            // header, not a struct: its leaves belong to its elements.
            if (node.isCollection)
            {
                drawCollection(backend, nodeIndex, index);
            }
            else
            {
                drawItems(backend, node, index);
            }
        }
        ImGui::PopID();
    }

    /// The position in @p node's items of its boolean `enable`, or -1.
    int FieldPanel::findGateItem(const FieldBackend &backend, const Node &node) const
    {
        if (!node.isGate)
        {
            return -1;
        }
        for (size_t i = 0; i < node.items.size(); ++i)
        {
            const Item &item = node.items[i];
            if (!item.isNode && mLeaves[static_cast<size_t>(item.index)].name == "enable" &&
                backend.GetField(mLeaves[static_cast<size_t>(item.index)].field).type == PanelType::BOOL)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void FieldPanel::drawItems(FieldBackend &backend, const Node &node, PanelIndex index)
    {
        const int gateItem = findGateItem(backend, node);

        // The gate is drawn first wherever the table puts it, and read after the
        // draw so the click that turns it off hides the rest the same frame.
        bool open = true;
        if (gateItem >= 0)
        {
            const Leaf &gate = mLeaves[static_cast<size_t>(node.items[static_cast<size_t>(gateItem)].index)];
            drawLeaf(backend, gate, index, false);
            FieldValue value;
            if (backend.GetValue(backend.GetField(gate.field), index, value))
            {
                open = value.b;
            }
        }

        const auto isLeading = [&](const Item &item)
        {
            return !item.isNode &&
                   mLeading.count(backend.GetField(mLeaves[static_cast<size_t>(item.index)].field).id) > 0;
        };
        for (const Item &item : node.items)
        {
            if (open && isLeading(item))
            {
                drawLeaf(backend, mLeaves[static_cast<size_t>(item.index)], index, false);
            }
        }

        for (size_t i = 0; i < node.items.size(); ++i)
        {
            const Item &item = node.items[i];
            if (static_cast<int>(i) == gateItem || isLeading(item))
            {
                continue;
            }
            if (!item.isNode)
            {
                const Leaf &leaf = mLeaves[static_cast<size_t>(item.index)];
                if (open || IsAlwaysVisible(backend.GetField(leaf.field).id))
                {
                    drawLeaf(backend, leaf, index, false);
                }
                continue;
            }
            if (!open)
            {
                continue;
            }
            const Node &child = mNodes[static_cast<size_t>(item.index)];
            if (child.isCollection)
            {
                drawCollection(backend, item.index, index);
                continue;
            }
            ImGui::PushID(item.index);
            openNext();
            if (isOnRevealPath(item.index))
            {
                ImGui::SetNextItemOpen(true);
            }
            // The geometry is what a shape is for: it starts open.
            const bool startsOpen = node.isCollection && node.collection == PanelCollectionId::SHAPES;
            if (ImGui::TreeNodeEx(child.label.c_str(), startsOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0))
            {
                drawItems(backend, child, index);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }

    /// The "+ Add" and "- Remove last" buttons of a resizable list.
    void FieldPanel::drawCollectionButtons(FieldBackend &backend, const Node &node, const PanelIndex &parent,
                                           int &count)
    {
        PanelCollection info;
        backend.GetCollection(node.collection, info);
        ImGui::BeginDisabled(count >= info.cap);
        if (ImGui::SmallButton("+ Add") && backend.Resize(node.collection, parent, count + 1))
        {
            for (const auto &seed : mSeeds)
            {
                if (seed.first == node.collection)
                {
                    seed.second(backend, WithElement(parent, node.collection, count), count);
                }
            }
            count += 1;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(count <= MinCount(node.collection));
        if (ImGui::SmallButton("- Remove last") && backend.Resize(node.collection, parent, count - 1))
        {
            count -= 1;
        }
        drawRemoveHelp(node.collection);
        ImGui::EndDisabled();
    }

    void FieldPanel::drawCollection(FieldBackend &backend, int nodeIndex, PanelIndex parent)
    {
        const Node &node = mNodes[static_cast<size_t>(nodeIndex)];
        PanelCollection info;
        if (node.collection == PanelCollectionId::NONE || !backend.GetCollection(node.collection, info))
        {
            return;
        }
        int count = backend.GetCount(node.collection, parent);
        if (count < 0)
        {
            return;
        }
        const bool resizable = backend.CanResize(node.collection);

        char title[96];
        if (resizable)
        {
            std::snprintf(title, sizeof(title), "%s (%d / %d)", node.label.c_str(), count, info.cap);
        }
        else
        {
            std::snprintf(title, sizeof(title), "%s (%d)", node.label.c_str(), count);
        }

        ImGui::PushID(nodeIndex);
        const ImGuiTreeNodeFlags flags =
            (node.collection == PanelCollectionId::NEON_RECTS || node.collection == PanelCollectionId::SHAPES)
            ? ImGuiTreeNodeFlags_DefaultOpen
            : 0;
        openNext();
        if (node.collection == mReveal)
        {
            ImGui::SetNextItemOpen(true);
        }
        // The title counts the elements: the id must not change with it.
        if (ImGui::TreeNodeEx("##list", flags, "%s", title))
        {
            if (resizable)
            {
                drawCollectionButtons(backend, node, parent, count);
            }
            int removeAt = -1;
            for (int e = 0; e < count; ++e)
            {
                if (drawElement(backend, nodeIndex, e, count, WithElement(parent, node.collection, e)))
                {
                    removeAt = e;
                }
            }
            // After the loop, so every element above read the same sizes.
            if (removeAt >= 0)
            {
                removeElement(backend, nodeIndex, parent, removeAt);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    /// @return true when this element's Remove button was clicked.
    bool FieldPanel::drawElement(FieldBackend &backend, int nodeIndex, int element, int count,
                                 PanelIndex index)
    {
        const Node &node = mNodes[static_cast<size_t>(nodeIndex)];
        const bool removable = HasElementRemove(node.collection) && backend.CanResize(node.collection) &&
                               count > MinCount(node.collection);
        const CollectionStyle *style = findStyle(node.collection);
        bool remove = false;
        ImGui::PushID(style != nullptr && style->key ? style->key(backend, index) : element);
        if (node.isCompact)
        {
            ImGui::Text("%d", element);
            for (const Item &item : node.items)
            {
                ImGui::SameLine();
                drawLeaf(backend, mLeaves[static_cast<size_t>(item.index)], index, true);
            }
            if (removable)
            {
                ImGui::SameLine();
                remove = ImGui::SmallButton("X");
            }
        }
        else
        {
            const std::string label = style != nullptr && style->title
                                          ? style->title(backend, index)
                                          : node.element + " " + std::to_string(element);
            const bool open = count == 1; // several open ones bury what comes after them
            const bool isRevealed = node.collection == mReveal && element == mRevealElement;
            openNext();
            if (isRevealed)
            {
                ImGui::SetNextItemOpen(true);
            }
            const bool isOpen =
                ImGui::TreeNodeEx("##element", open ? ImGuiTreeNodeFlags_DefaultOpen : 0, "%s", label.c_str());
            if (isRevealed)
            {
                ImGui::SetScrollHereY(0.0f);
            }
            if (isOpen)
            {
                if (removable)
                {
                    remove = ImGui::SmallButton("Remove");
                    drawRemoveHelp(node.collection);
                }
                if (style != nullptr && style->intro)
                {
                    style->intro(backend, index);
                }
                drawItems(backend, node, index);
                ImGui::TreePop();
            }
        }
        ImGui::PopID();
        return remove;
    }

    /// Copy every field of one element, and its nested collections, onto another.
    void FieldPanel::copyElement(FieldBackend &backend, int nodeIndex, const PanelIndex &from, const PanelIndex &to)
    {
        for (const Item &item : mNodes[static_cast<size_t>(nodeIndex)].items)
        {
            if (!item.isNode)
            {
                const PanelField &field = backend.GetField(mLeaves[static_cast<size_t>(item.index)].field);
                FieldValue value;
                if (!field.readOnly && backend.GetValue(field, from, value))
                {
                    backend.SetValue(field, to, value);
                }
                continue;
            }
            const Node &child = mNodes[static_cast<size_t>(item.index)];
            if (!child.isCollection)
            {
                copyElement(backend, item.index, from, to);
                continue;
            }
            // A nested list: size the destination like the source, then copy each.
            const int n = backend.GetCount(child.collection, from);
            if (n < 0 || !backend.Resize(child.collection, to, n))
            {
                continue;
            }
            for (int j = 0; j < n; ++j)
            {
                copyElement(backend, item.index, WithElement(from, child.collection, j),
                            WithElement(to, child.collection, j));
            }
        }
    }

    /// Remove element @p at through the backend, so the later elements shift down
    /// WITH their ids (a copy-down would leave each id at its slot).
    void FieldPanel::removeElement(FieldBackend &backend, int nodeIndex, const PanelIndex &parent, int at)
    {
        backend.Erase(mNodes[static_cast<size_t>(nodeIndex)].collection, parent, at);
    }

    bool FieldPanel::RemoveElementAt(FieldBackend &backend, PanelCollectionId collection, const PanelIndex &parent,
                                     int at)
    {
        for (size_t i = 0; i < mNodes.size(); ++i)
        {
            if (mNodes[i].isCollection && mNodes[i].collection == collection)
            {
                removeElement(backend, static_cast<int>(i), parent, at);
                return true;
            }
        }
        return false;
    }

    /// The list of names of a field SetChoices covers.
    WidgetResult FieldPanel::drawChoices(FieldBackend &backend, const PanelField &field, FieldValue &edited)
    {
        const std::pair<std::string, Choices> &entry = mChoices.at(field.id);
        const FieldChoices choices = entry.second(backend, edited.i);
        const auto current = std::find_if(choices.options.begin(), choices.options.end(),
                                          [&edited](const auto &option) { return option.first == edited.i; });
        const std::string &preview = current == choices.options.end() ? choices.missing : current->second;

        WidgetResult result;
        result.handled = true;
        if (!ImGui::BeginCombo(entry.first.c_str(), preview.c_str()))
        {
            return result;
        }
        for (const auto &option : choices.options)
        {
            ImGui::PushID(option.first);
            const bool isSelected = option.first == edited.i;
            if (ImGui::Selectable(option.second.c_str(), isSelected) && !isSelected)
            {
                edited.i = option.first;
                result.changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
        return result;
    }

    void FieldPanel::drawLeaf(FieldBackend &backend, const Leaf &leaf, const PanelIndex &index, bool compact)
    {
        const PanelField &field = backend.GetField(leaf.field);
        FieldValue value;
        if (!backend.GetValue(field, index, value))
        {
            return;
        }
        FieldValue shown = value;
        if (!backend.GetDisplayValue(field, index, shown))
        {
            shown = value;
        }

        ImGui::PushID(field.id);
        // The widget starts from the SHOWN (animated) value, so it follows an
        // animation, and a write lands in the edited config with only what the
        // user changed (MergeEdit). While the user holds the widget it starts
        // from the edited value instead, so an animation does not fight the
        // drag. A FLOAT's slider shows the animated value itself.
        ImGuiStorage *storage = ImGui::GetStateStorage();
        const ImGuiID pinId = ImGui::GetID("##pinned");
        const bool pinned = storage->GetBool(pinId, false);
        const FieldValue initial = (pinned || field.type == PanelType::FLOAT) ? value : shown;
        FieldValue edited = initial;

        WidgetSpec spec;
        spec.field = &field;
        spec.label = leaf.label.c_str();
        spec.enumItems = &leaf.enumItems;
        spec.compact = compact;
        backend.GetViewportSize(spec.viewportWidth, spec.viewportHeight);

        ImGui::BeginGroup();
        const WidgetResult result = mChoices.count(field.id) > 0 ? drawChoices(backend, field, edited)
                                                                 : DrawFieldWidget(spec, edited, shown);
        ImGui::EndGroup();
        storage->SetBool(pinId, ImGui::IsItemActive());
        ShowTooltip(field.help);
        ImGui::PopID();

        if (!result.handled)
        {
            if (mLogged.insert(field.id).second)
            {
                std::fprintf(stderr, "field-panel: no widget for field %d (%s): type %d is not handled\n", field.id,
                             field.path.c_str(), static_cast<int>(field.type));
            }
            return;
        }
        mDrawn.insert(field.id);

        if (!compact)
        {
            for (const auto &note : mNotes)
            {
                if (note.first == field.id)
                {
                    note.second(backend, index);
                }
            }
        }
        if (result.changed)
        {
            backend.SetValue(field, index, MergeEdit(field, value, initial, edited));
        }
    }
} // namespace DemoCommon
