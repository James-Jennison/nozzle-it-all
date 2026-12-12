#pragma once

#include <cstdint>
#include <string>

// NIA's small motion: objects settle onto the plate when added, canvas tools lift a little under the cursor, progress
// moves instead of jumping. Every motion is brief (at most kDurationMs) and there is none when the system asks for
// reduced motion or the "nia_motion" setting is off (GUI/NIAMotionGUI.hpp decides that). This file holds the timing
// and the curves, without wxWidgets, so they are unit-tested directly.
namespace Slic3r { namespace NIAMotion {

/// The longest any motion lasts, in milliseconds.
constexpr int64_t kDurationMs = 200;
/// How long a tool takes to lift under the cursor or settle back, in milliseconds.
constexpr int64_t kHoverMs = 120;

/// True unless the "nia_motion" setting reads false, 0, no or off (any case, spaces ignored): motion is on by default,
/// also when the setting is missing.
bool setting_on(const std::string &value);

/// Ease-out (cubic): 0 at t <= 0, 1 at t >= 1, fast at first and gentle at the end.
double ease_out(double t);

/// How far above its place an object of *height_mm* starts when it is added: half its height, 5 to 12 mm.
double settle_drop(double height_mm);

/// The height above its place, in mm, of an object dropped from *drop_mm*, *elapsed_ms* after it was added: *drop_mm*
/// at 0, 0 from kDurationMs on.
double settle_offset(double drop_mm, int64_t elapsed_ms);

/// A value that follows a target over kDurationMs instead of jumping to it, e.g. the shown slicing percentage.
class Follower
{
public:
    /// Sets the target at time *now_ms*. The value then moves from where it is now to *target*. A target below the
    /// value (a new run) or *immediate* moves it at once.
    void set(double target, int64_t now_ms, bool immediate);
    /// The value at *now_ms*; the target when *now_ms* is before the motion began (a clock that went back).
    double value(int64_t now_ms) const;
    /// True while the value is still on its way to the target at *now_ms* (false for a clock that went back).
    bool moving(int64_t now_ms) const;
    double target() const { return m_to; }

private:
    double  m_from  = 0.;
    double  m_to    = 0.;
    int64_t m_start = 0;
};

/// A 0..1 amount that rises toward 1 while *on* and falls toward 0 while off, covering the whole range in *span_ms*;
/// a tool's lift under the cursor. It is updated as it is drawn. Nothing is drawn while the app is idle, so a change
/// of direction starts its clock at the first update that sees it: the motion then runs on wall time and ends at most
/// *span_ms* after that frame, however few frames are drawn. It starts at rest at 0.
class Fader
{
public:
    explicit Fader(int64_t span_ms = kHoverMs) : m_span(span_ms) {}
    /// Moves the amount on to *now_ms* toward *on* and returns it.
    double update(bool on, int64_t now_ms);
    /// The amount as last updated.
    double amount() const { return m_amount; }
    /// True while the amount has not reached the end it is moving to (more frames are wanted).
    bool moving() const { return m_amount != (m_on ? 1. : 0.); }
    /// Sets the amount at once (no motion): 1 when *on*, 0 when not.
    void jump(bool on, int64_t now_ms);

private:
    int64_t m_span;
    double  m_amount = 0.;
    bool    m_on     = false;
    double  m_from   = 0.; // the amount when the current direction began
    int64_t m_start  = 0;  // when it began (the first update that saw it)
    int64_t m_last   = 0;  // the last update's time
};

}} // namespace Slic3r::NIAMotion
