#include "color-picker-panel.h"

#include "slider-controls.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>

namespace DemoCommon
{
    namespace
    {
        constexpr float THUMBNAIL_MAX_WIDTH = 200.0f;
        constexpr float STRIP_HEIGHT = 20.0f;
        constexpr float FILE_COMBO_RESERVE = -160.0f;
        constexpr int MIN_STOPS = 2;
        constexpr float GAMMA_EPSILON = 1e-3f;
        /// Tone-map knee: keep the brightest sampled colour near pre-tonemap 3.5 (output
        /// ~0.85); FILAMENT_GAIN in the shader is 12 and the tone map is x / (x + 0.6),
        /// so intensity ~ 3.5 / (12 * maxChannel).
        constexpr float KNEE_TARGET = 3.5f;
        constexpr float FILAMENT_GAIN = 12.0f;
        constexpr float MIN_AUTO_INTENSITY = 0.05f;
        constexpr float MIN_CHANNEL = 1e-3f;

        bool IsImageFile(const std::filesystem::directory_entry &entry)
        {
            static const char *const EXTENSIONS[] = {".png", ".jpg", ".jpeg", ".bmp", ".tga"};
            std::string ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
            return std::find(std::begin(EXTENSIONS), std::end(EXTENSIONS), ext) != std::end(EXTENSIONS);
        }

        /// Contrast gamma: pow(c, gamma) - dark stops shrink toward 0, bright ones stay near 1.
        void ApplyGamma(std::vector<PickerStop> &stops, float gamma)
        {
            for (PickerStop &s : stops)
            {
                s.r = std::pow(std::clamp(s.r, 0.0f, 1.0f), gamma);
                s.g = std::pow(std::clamp(s.g, 0.0f, 1.0f), gamma);
                s.b = std::pow(std::clamp(s.b, 0.0f, 1.0f), gamma);
            }
        }

        void DrawStrip(const std::vector<PickerStop> &stops)
        {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float stripW = ImGui::GetContentRegionAvail().x;
            const float cellW = stripW / static_cast<float>(stops.size());
            for (size_t i = 0; i < stops.size(); ++i)
            {
                const ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(stops[i].r, stops[i].g, stops[i].b, stops[i].a));
                dl->AddRectFilled(ImVec2(p.x + cellW * static_cast<float>(i), p.y),
                                  ImVec2(p.x + cellW * static_cast<float>(i + 1), p.y + STRIP_HEIGHT), col);
            }
            ImGui::Dummy(ImVec2(stripW, STRIP_HEIGHT));
        }

        float AutoIntensity(const std::vector<PickerStop> &stops)
        {
            float maxChannel = 0.0f;
            for (const PickerStop &s : stops)
            {
                maxChannel = std::max({maxChannel, s.r, s.g, s.b});
            }
            return maxChannel > MIN_CHANNEL
                       ? std::clamp(KNEE_TARGET / (FILAMENT_GAIN * maxChannel), MIN_AUTO_INTENSITY, 1.0f)
                       : 1.0f;
        }
    } // namespace

    /// Rebuild the file list from @p imageDir, keeping the selection by name.
    void ColorPickerPanel::scanFiles(const std::string &imageDir)
    {
        std::string previous;
        if (mSelected >= 0 && mSelected < static_cast<int>(mFiles.size()))
        {
            previous = mFiles[static_cast<size_t>(mSelected)];
        }
        mFiles.clear();

        std::error_code ec;
        for (const auto &entry : std::filesystem::directory_iterator(imageDir, ec))
        {
            if (!ec && entry.is_regular_file() && IsImageFile(entry))
            {
                mFiles.push_back(entry.path().filename().string());
            }
        }
        std::sort(mFiles.begin(), mFiles.end());

        mSelected = 0;
        const auto it = std::find(mFiles.begin(), mFiles.end(), previous);
        if (!previous.empty() && it != mFiles.end())
        {
            mSelected = static_cast<int>(std::distance(mFiles.begin(), it));
        }
    }

    /// File dropdown, Refresh and Load on one line.
    void ColorPickerPanel::drawFileRow(ColorPickerHost &host, const std::string &imageDir)
    {
        const bool haveSelection = mSelected >= 0 && mSelected < static_cast<int>(mFiles.size());
        ImGui::SetNextItemWidth(FILE_COMBO_RESERVE);
        const char *current = haveSelection ? mFiles[static_cast<size_t>(mSelected)].c_str() : "(no images in res/)";
        if (ImGui::BeginCombo("##CPFile", current))
        {
            for (int i = 0; i < static_cast<int>(mFiles.size()); ++i)
            {
                const bool selected = (i == mSelected);
                if (ImGui::Selectable(mFiles[static_cast<size_t>(i)].c_str(), selected))
                {
                    mSelected = i;
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Refresh##CP"))
        {
            scanFiles(imageDir);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!haveSelection);
        if (ImGui::Button("Load##CP") && haveSelection)
        {
            host.LoadImage(imageDir + "/" + mFiles[static_cast<size_t>(mSelected)]);
        }
        ImGui::EndDisabled();
    }

    void ColorPickerPanel::Draw(ColorPickerHost &host, const std::string &imageDir)
    {
        if (!ImGui::CollapsingHeader("Border Color Picker", ImGuiTreeNodeFlags_DefaultOpen))
        {
            return;
        }
        ImGui::TextDisabled("Pick an image from res/; sample its border into color stops.");
        ImGui::Text("Acts on %s", host.GetTargetLabel().c_str());

        if (mFiles.empty())
        {
            scanFiles(imageDir);
        }
        drawFileRow(host, imageDir);

        if (!host.HasImage())
        {
            ImGui::TextDisabled("(no image loaded)");
            return;
        }

        int width = 0;
        int height = 0;
        host.GetImageSize(width, height);
        ImGui::Text("Loaded: %dx%d", width, height);
        ImGui::Checkbox("Show as backdrop##CP", &mShowBackdrop);
        if (host.GetThumbnailId() != 0 && width > 0)
        {
            const float aspect = static_cast<float>(height) / static_cast<float>(width);
            ImGui::Image(static_cast<ImTextureID>(host.GetThumbnailId()),
                         ImVec2(THUMBNAIL_MAX_WIDTH, THUMBNAIL_MAX_WIDTH * aspect));
        }

        SliderIntWithInput("Stop Count##CP", mStopCount, MIN_STOPS, std::max(host.GetMaxStops(), MIN_STOPS));
        ImGui::TextDisabled("(higher = closer image match)");
        SliderWithInput("Contrast (gamma)##CP", mGamma, 0.5f, 4.0f, "%.2f");
        ImGui::SameLine();
        ImGui::TextDisabled("(1 = linear, >1 darkens shadows)");

        // The preview is what Apply will write, so gamma goes in before both.
        std::vector<PickerStop> stops = host.SampleBorder(mStopCount);
        if (std::abs(mGamma - 1.0f) > GAMMA_EPSILON)
        {
            ApplyGamma(stops, mGamma);
        }
        if (!stops.empty())
        {
            DrawStrip(stops);
        }

        const float autoIntensity = AutoIntensity(stops);
        ImGui::Checkbox("Auto-adjust intensity##CP", &mAutoIntensity);
        if (mAutoIntensity)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("(-> %.2f)", autoIntensity);
        }
        if (ImGui::Button("Apply to Neon##CP") && !stops.empty())
        {
            host.ApplyStops(stops, mAutoIntensity, autoIntensity);
        }
    }
} // namespace DemoCommon
