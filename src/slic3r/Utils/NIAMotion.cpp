#include "NIAMotion.hpp"

#include <algorithm>

namespace Slic3r { namespace NIAMotion {

bool setting_on(const std::string &value) { return value != "0" && value != "false"; }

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
    const double t = double(now_ms - m_start) / double(kDurationMs);
    return m_from + (m_to - m_from) * ease_out(t);
}

bool Follower::moving(int64_t now_ms) const { return m_from != m_to && now_ms - m_start < kDurationMs; }

double Fader::update(bool on, int64_t now_ms)
{
    if (m_last >= 0 && m_span > 0) {
        const double step = double(std::clamp<int64_t>(now_ms - m_last, 0, kMaxStepMs)) / double(m_span);
        m_amount          = std::clamp(m_amount + (on ? step : -step), 0., 1.);
    } else
        m_amount = on ? 1. : 0.;
    m_on   = on;
    m_last = now_ms;
    return m_amount;
}

void Fader::jump(bool on, int64_t now_ms)
{
    m_amount = on ? 1. : 0.;
    m_on     = on;
    m_last   = now_ms;
}

}} // namespace Slic3r::NIAMotion
