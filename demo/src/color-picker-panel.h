#ifndef _EDGE_LIGHTING_DEMO_COLOR_PICKER_PANEL_H_
#define _EDGE_LIGHTING_DEMO_COLOR_PICKER_PANEL_H_

#include <cstdint>
#include <string>
#include <vector>

namespace DemoCommon
{
    /// One sampled colour stop, in the demos' neutral form.
    typedef struct PickerStop
    {
        float position = 0.0f;
        float r = 0.0f;
        float g = 0.0f;
        float b = 0.0f;
        float a = 1.0f;
    } PickerStop;

    /// What differs between the demos under the "Border Color Picker" section:
    /// the image decoder and GL upload, the rect the border is sampled for, and
    /// how stops reach the effect. The panel does everything else.
    class ColorPickerHost
    {
    public:
        virtual ~ColorPickerHost() = default;

        /// The rect Apply writes to, by name ("Rect 0 - on Shape 1").
        virtual std::string GetTargetLabel() const = 0;
        /// Decode the image at @p path and upload its thumbnail. False on failure.
        virtual bool LoadImage(const std::string &path) = 0;
        virtual bool HasImage() const = 0;
        virtual void GetImageSize(int &width, int &height) const = 0;
        /// GL texture of the thumbnail, 0 when there is none.
        virtual uintptr_t GetThumbnailId() const = 0;
        /// Most stops the effect takes.
        virtual int GetMaxStops() const = 0;
        /// @p count colours sampled around the target rect's border.
        virtual std::vector<PickerStop> SampleBorder(int count) const = 0;
        /// Replace the gradient with @p stops, stop hue rotation, and set the
        /// intensity when @p setIntensity.
        virtual void ApplyStops(const std::vector<PickerStop> &stops, bool setIntensity, float intensity) = 0;
    };

    /// The "Border Color Picker" section: pick an image from a folder, sample
    /// its border into colour stops, preview them, apply them to the neon.
    class ColorPickerPanel
    {
    public:
        void Draw(ColorPickerHost &host, const std::string &imageDir);

        /// Whether the demo should draw the loaded image behind the effect.
        bool WantsBackdrop() const { return mShowBackdrop; }

    private:
        void scanFiles(const std::string &imageDir);
        void drawFileRow(ColorPickerHost &host, const std::string &imageDir);

    private:
        std::vector<std::string> mFiles;
        int mSelected = 0;
        int mStopCount = 20;
        bool mShowBackdrop = false;
        /// Apply also sets an intensity that keeps the brightest sampled colour
        /// near the tone-map knee, so dark stops stay dark.
        bool mAutoIntensity = true;
        /// Contrast gamma applied to sampled colours before Apply (> 1 darkens shadows).
        float mGamma = 1.0f;
    };
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COLOR_PICKER_PANEL_H_
