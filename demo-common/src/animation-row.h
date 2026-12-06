#ifndef _EDGE_LIGHTING_DEMO_COMMON_ANIMATION_ROW_H_
#define _EDGE_LIGHTING_DEMO_COMMON_ANIMATION_ROW_H_

namespace DemoCommon
{
    /// An animation's play state, as the row shows it.
    enum class RowState
    {
        PLAYING,
        PAUSED,
        STOPPED
    };

    /// End actions, in the order of the library's EndAction / el_end_action_e
    /// (each demo static_asserts its own enum against these).
    namespace RowEndAction
    {
        constexpr int HOLD_CURRENT = 0;
        constexpr int HOLD_END = 1;
        constexpr int HOLD_START = 2;
        constexpr int RESTORE = 3;
    } // namespace RowEndAction

    /// One animation as the shared row sees it. Each demo adapts its own handle
    /// type (an Animation, or a C ABI handle) to this.
    class AnimationRowModel
    {
    public:
        virtual ~AnimationRowModel() = default;

        virtual RowState GetState() const = 0;
        virtual void Play() = 0;
        virtual void Pause() = 0;
        virtual void Stop() = 0;
        /// Rewind to 0 and write the t=0 baseline; the play state stays.
        virtual void Reset() = 0;

        virtual float GetSpeed() const = 0;
        virtual void SetSpeed(float speed) = 0;
        virtual bool IsLooping() const = 0;
        virtual void SetLooping(bool looping) = 0;
        virtual int GetEndAction() const = 0;
        virtual void SetEndAction(int action) = 0;
        /// Cycle length in seconds; 0 when the modulator owns its periodicity.
        virtual float GetDuration() const = 0;
        virtual void SetDuration(float seconds) = 0;
        virtual float GetElapsed() const = 0;
    };

    /// One animation's controls: state badge, Play / Pause / Stop / Reset,
    /// optional Remove, Speed, Mode, End action, Duration and the elapsed line.
    /// @return true when the user pressed Remove (the caller detaches).
    bool DrawAnimationRow(const char *label, AnimationRowModel &model, bool allowRemove);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_ANIMATION_ROW_H_
