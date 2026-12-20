#include "animation-row.h"

#include "slider-controls.h"

#include "imgui.h"

namespace DemoCommon
{
    namespace
    {
        constexpr float CONTROL_WIDTH = 160.0f;

        void DrawStateBadge(RowState state)
        {
            ImVec4 color(1.0f, 1.0f, 1.0f, 1.0f);
            const char *label = "?";
            switch (state)
            {
            case RowState::PLAYING:
            {
                color = ImVec4(0.30f, 0.85f, 0.35f, 1.0f);
                label = "PLAYING";
                break;
            }
            case RowState::PAUSED:
            {
                color = ImVec4(0.95f, 0.75f, 0.15f, 1.0f);
                label = "PAUSED";
                break;
            }
            case RowState::STOPPED:
            {
                color = ImVec4(0.55f, 0.55f, 0.60f, 1.0f);
                label = "STOPPED";
                break;
            }
            }
            ImGui::TextColored(color, "%-7s", label);
        }

        /// State, label, the four transport buttons and Remove. @return Remove was pressed.
        bool DrawTransport(const char *label, AnimationRowModel &model, bool allowRemove)
        {
            DrawStateBadge(model.GetState());
            ImGui::SameLine();
            ImGui::Text("%s", label);
            ImGui::SameLine();
            if (ImGui::SmallButton("Play"))
            {
                model.Play();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Pause"))
            {
                model.Pause();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Stop"))
            {
                model.Stop();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Reset"))
            {
                model.Reset();
            }
            if (!allowRemove)
            {
                return false;
            }
            ImGui::SameLine();
            return ImGui::SmallButton("Remove");
        }

        /// Speed (0 pauses at the value level), loop / one-shot (live: a looper
        /// switched to one-shot completes on the next update once past its
        /// duration) and what a stopped animation leaves in its field.
        void DrawPlaybackControls(AnimationRowModel &model)
        {
            float speed = model.GetSpeed();
            ImGui::SetNextItemWidth(CONTROL_WIDTH);
            if (SliderWithInput("Speed", speed, 0.0f, 4.0f, "%.2fx"))
            {
                model.SetSpeed(speed);
            }

            int modeIdx = model.IsLooping() ? 0 : 1;
            const char *modeItems[] = {"Loop", "One-shot"};
            ImGui::SetNextItemWidth(CONTROL_WIDTH);
            if (ImGui::Combo("Mode", &modeIdx, modeItems, IM_ARRAYSIZE(modeItems)))
            {
                model.SetLooping(modeIdx == 0);
            }

            const char *endItems[] = {"Hold current", "Hold end", "Hold start", "Restore"};
            int endIdx = model.GetEndAction();
            ImGui::SetNextItemWidth(CONTROL_WIDTH);
            if (ImGui::Combo("End action", &endIdx, endItems, IM_ARRAYSIZE(endItems)))
            {
                model.SetEndAction(endIdx);
            }
        }

        /// Cycle length; disabled when the modulator owns its periodicity (0).
        void DrawDuration(AnimationRowModel &model, float duration)
        {
            ImGui::SetNextItemWidth(CONTROL_WIDTH);
            if (duration > 0.0f)
            {
                float editable = duration;
                if (SliderWithInput("Duration", editable, 0.05f, 10.0f, "%.2fs"))
                {
                    model.SetDuration(editable);
                }
                return;
            }
            ImGui::BeginDisabled();
            float placeholder = 0.0f;
            ImGui::SliderFloat("Duration", &placeholder, 0.0f, 1.0f, "modulator-owned");
            ImGui::EndDisabled();
        }

        void DrawElapsed(const AnimationRowModel &model, float duration)
        {
            const float elapsed = model.GetElapsed();
            if (!model.IsLooping())
            {
                const char *status = model.GetState() == RowState::PLAYING ? "running" : "stopped";
                ImGui::TextDisabled("t=%.2fs / dur=%.2fs (%s)", elapsed, duration, status);
            }
            else if (duration > 0.0f)
            {
                ImGui::TextDisabled("t=%.2fs / cycle=%.2fs (looping)", elapsed, duration);
            }
            else
            {
                ImGui::TextDisabled("t=%.2fs (looping)", elapsed);
            }
        }
    } // namespace

    bool DrawAnimationRow(const char *label, AnimationRowModel &model, bool allowRemove)
    {
        ImGui::PushID(label);
        const bool remove = DrawTransport(label, model, allowRemove);
        DrawPlaybackControls(model);
        const float duration = model.GetDuration();
        DrawDuration(model, duration);
        DrawElapsed(model, duration);
        ImGui::PopID();
        return remove;
    }
} // namespace DemoCommon
