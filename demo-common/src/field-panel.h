#ifndef _EDGE_LIGHTING_DEMO_COMMON_FIELD_PANEL_H_
#define _EDGE_LIGHTING_DEMO_COMMON_FIELD_PANEL_H_

#include "field-backend.h"

#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace DemoCommon
{
    /// Draws every field of the table as an ImGui widget, by walking the table
    /// in order: one CollapsingHeader per top-level path component, a TreeNode
    /// per struct along a path, and each collection as a list (Add / Remove
    /// last, one TreeNode per element). It holds no config: values come from
    /// and go to a FieldBackend, and a value is written only on an edit.
    ///
    /// The only conditional visibility: a layer's `enable`, and a rect's, hides
    /// the rest of its group while it is off (DEBUG_OPAQUE_ONLY is the one field
    /// that stays - it is a mode of the neon, not of the overlays).
    class FieldPanel
    {
    public:
        /// Fields drawn by a hand-written tool instead, by table id. Both demos
        /// leave it empty: the generic widgets cover every field. A skipped field
        /// is exempt from the coverage self-check, nothing more.
        void SetSkipped(const std::vector<int> &ids) { mSkipped = ids; }

        /// Runs after Add appended an element: @p element addresses the new one,
        /// @p previousCount is the size before. The library's default element is
        /// the starting point; a seed writes what a useful new element needs.
        typedef std::function<void(FieldBackend &, const PanelIndex &element, int previousCount)> AddSeed;
        void SetAddSeed(PanelCollectionId collection, const AddSeed &seed);

        /// Drawn right after a field's widget (when the field is visible): a
        /// one-line note about a trap, or a small helper button. @p index is the
        /// field's own index. It may read and write through the backend.
        typedef std::function<void(FieldBackend &, const PanelIndex &index)> Note;
        void SetNote(int fieldId, const Note &note);

        /// Draw the panel (call between ImGui::Begin / End).
        void Draw(FieldBackend &backend);

        /// Table ids of the fields whose widget was drawn so far (a read-only
        /// field's label counts). A runtime record, unlike the build-time
        /// self-check: a widget the panel failed to draw leaves its id out.
        const std::set<int> &GetDrawnFieldIds() const { return mDrawn; }

        /// Open every header and tree node, whatever the user collapsed (for
        /// the test that walks the whole panel headless).
        void SetForceOpen(bool forceOpen) { mForceOpen = forceOpen; }

        /// What a click on element @p at's Remove button does, without the click:
        /// the backend's Erase of that element of the first collection node drawn
        /// for @p collection (every collection has one node), so the later elements
        /// shift down with their ids. False when no node serves @p collection. A
        /// seam for tests, which cannot press an ImGui button headless.
        bool RemoveElementAt(FieldBackend &backend, PanelCollectionId collection, const PanelIndex &parent, int at);

    private:
        typedef struct Leaf
        {
            int field = 0;           ///< Index into the backend's table
            std::string name;        ///< Last path component
            std::string label;       ///< "Glow radius"
            std::vector<const char *> enumItems;
        } Leaf;

        typedef struct Item
        {
            bool isNode = false;
            int index = 0; ///< Into mNodes or mLeaves
        } Item;

        typedef struct Node
        {
            std::string name;  ///< Path component, "[]" included for a collection
            std::string label; ///< "Arcs"
            std::string element; ///< "Arc" - what one element of a collection is called
            int depth = 0;     ///< 1 for a top-level component
            bool isCollection = false;
            PanelCollectionId collection = PanelCollectionId::NONE;
            bool isGate = false;   ///< Its `enable` hides the rest of it
            bool isCompact = false; ///< Elements are one row (colour stops)
            std::vector<Item> items;
        } Node;

        void build(FieldBackend &backend);
        void addField(FieldBackend &backend, int fieldIndex);
        void classifyNodes(FieldBackend &backend);
        void selfCheck(FieldBackend &backend);
        void openNext() const;
        int findGateItem(const FieldBackend &backend, const Node &node) const;
        void drawCollectionButtons(FieldBackend &backend, const Node &node, const PanelIndex &parent, int &count);
        int findChild(int parent, const std::string &name) const;

        void drawNode(FieldBackend &backend, int node, PanelIndex index);
        void drawItems(FieldBackend &backend, const Node &node, PanelIndex index);
        void drawCollection(FieldBackend &backend, int node, PanelIndex parent);
        bool drawElement(FieldBackend &backend, int node, int element, int count, PanelIndex index);
        void drawLeaf(FieldBackend &backend, const Leaf &leaf, const PanelIndex &index, bool compact);
        void copyElement(FieldBackend &backend, int node, const PanelIndex &from, const PanelIndex &to);
        void removeElement(FieldBackend &backend, int node, const PanelIndex &parent, int at);

    private:
        bool mBuilt = false;
        std::vector<Node> mNodes; ///< mNodes[0] is the root (no label)
        std::vector<Leaf> mLeaves;
        std::vector<int> mSkipped;
        std::vector<std::pair<PanelCollectionId, AddSeed>> mSeeds;
        std::vector<std::pair<int, Note>> mNotes;
        std::set<int> mDrawn;        ///< Field ids drawn so far
        std::set<int> mLogged;       ///< Field ids already reported as undrawable
        bool mForceOpen = false;
    };
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_FIELD_PANEL_H_
