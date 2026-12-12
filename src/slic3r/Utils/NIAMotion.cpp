#include "NIAMotion.hpp"

#include <algorithm>
#include <cctype>

namespace Slic3r { namespace NIAMotion {

bool setting_on(const std::string &value)
{
    std::string v;
    for (const char c : value)
        if (!std::isspace(static_cast<unsigned char>(c)))
            v += char(std::tolower(static_cast<unsigned char>(c)));
    return !(v == "0" || v == "false" || v == "no" || v == "off");
}

double ease_out(double t)
{
    t = std::clamp(t, 0., 1.);
    const double u = 1. - t;
    return 1. - u * u * u;
}

double settle_drop(double height_mm) { return std::clamp(height_mm * 0.5, 5., 12.); }

double settle_offset(double drop_mm, int64_t elapsed_ms)
{
    if (elapsed_ms >= kDurationMs)
        return 0.;
    return drop_mm * (1. - ease_out(double(std::max<int64_t>(elapsed_ms, 0)) / double(kDurationMs)));
}

void Follower::set(double target, int64_t now_ms, bool immediate)
{
    const double now_value = value(now_ms);
    if (immediate || target < now_value) {
        m_from = m_to = target;
        m_start       = now_ms;
        return;
    }
    if (target == m_to)
        return;
    m_from  = now_value;
    m_to    = target;
    m_start = now_ms;
}

double Follower::value(int64_t now_ms) const
{
    // A clock that went back before the motion began (the Windows clock follows the system time) shows the target: the
    // motion ends instead of jumping back or running on until the clock catches up.
    if (now_ms < m_start)
        return m_to;
    const double t = double(now_ms - m_start) / double(kDurationMs);
    return m_from + (m_to - m_from) * ease_out(t);
}

bool Follower::moving(int64_t now_ms) const { return m_from != m_to && now_ms >= m_start && now_ms - m_start < kDurationMs; }

double Fader::update(bool on, int64_t now_ms)
{
    // A clock that went back (the Windows clock follows the system time) restarts the current direction from where the
    // amount is, so it neither jumps back nor stalls.
    if (now_ms < m_last) {
        m_from  = m_amount;
        m_start = now_ms;
    }
    m_last = now_ms;
    if (on != m_on) {
        m_on    = on;
        m_from  = m_amount;
        m_start = now_ms;
    }
    if (m_span <= 0) {
        m_amount = on ? 1. : 0.;
        return m_amount;
    }
    const double step = double(std::max<int64_t>(now_ms - m_start, 0)) / double(m_span);
    m_amount          = std::clamp(on ? m_from + step : m_from - step, 0., 1.);
    return m_amount;
}

void Fader::jump(bool on, int64_t now_ms)
{
    m_amount = on ? 1. : 0.;
    m_on     = on;
    m_from   = m_amount;
    m_start  = now_ms;
    m_last   = now_ms;
}

}} // namespace Slic3r::NIAMotion
