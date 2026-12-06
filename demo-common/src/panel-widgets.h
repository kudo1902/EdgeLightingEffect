#ifndef _EDGE_LIGHTING_DEMO_COMMON_PANEL_WIDGETS_H_
#define _EDGE_LIGHTING_DEMO_COMMON_PANEL_WIDGETS_H_

#include "panel-field.h"

#include <string>
#include <vector>

namespace DemoCommon
{
    /// What the widget for one field is given besides its value.
    typedef struct WidgetSpec
    {
        const PanelField *field = nullptr;
        const char *label = "";
        const std::vector<const char *> *enumItems = nullptr; ///< Names of an ENUM, as C strings
        float viewportWidth = 0.0f;  ///< What an APP_POSITION slides over (0 = the soft range)
        float viewportHeight = 0.0f;
        bool compact = false; ///< One-row form (colour stops): no label, a short slider
    } WidgetSpec;

    typedef struct WidgetResult
    {
        bool handled = false; ///< False when the panel has no widget for the field's type
        bool changed = false; ///< The user edited @c edited this frame
    } WidgetResult;

    float ToFloat(double v);
    int ToInt(double v);

    /// Draw the widget for one field. @p edited is the value the widget edits in
    /// place; @p shown is what a FLOAT's slider displays (the animated value).
    WidgetResult DrawFieldWidget(const WidgetSpec &spec, FieldValue &edited, const FieldValue &shown);

    /// The value to write after an edit: @p base with only what the user
    /// changed (@p edited against @p initial, the value the widget started from)
    /// replaced, clamped to the field's [min, max]. A vector's other components
    /// keep their BASE value, so dragging one never writes an animated value
    /// into the others.
    FieldValue MergeEdit(const PanelField &field, const FieldValue &base, const FieldValue &initial,
                         const FieldValue &edited);

    /// The field's help as a tooltip over the item drawn last.
    void ShowTooltip(const std::string &help);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_PANEL_WIDGETS_H_
