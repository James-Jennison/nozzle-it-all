#include "TippyMotion.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace Slic3r { namespace Tippy {

namespace {
constexpr float kPi = 3.14159265358979f;

float clamp1(float v) { return std::clamp(v, -1.f, 1.f); }
} // namespace

std::pair<float, float> pupil_offset(float look_x, float look_y, const Travel &travel)
{
    const float x = clamp1(look_x), y = clamp1(look_y);
    return {x < 0.f ? x * travel.left : x * travel.right, y < 0.f ? y * travel.up : y * travel.down};
}

bool has_open_eyes(Mood mood) { return mood == Mood::Idle || mood == Mood::Slicing || mood == Mood::Printing || mood == Mood::Error; }

Reaction reaction_to(Mood from, Mood to)
{
    if (from == to)
        return Reaction::None;
    if (to == Mood::Error)
        return Reaction::Wince;
    if (from == Mood::Asleep)
        return Reaction::Stretch;
    if (to == Mood::Finished && from == Mood::Printing)
        return Reaction::Hop;
    return Reaction::None;
}

uint32_t Motion::next_random()
{
    // xorshift32: the blinks need only to look irregular.
    m_seed ^= m_seed << 13;
    m_seed ^= m_seed >> 17;
    m_seed ^= m_seed << 5;
    return m_seed;
}

void Motion::react(Reaction reaction, int64_t now_ms)
{
    m_reaction    = reaction;
    m_reaction_at = now_ms;
}

Reaction Motion::reaction(int64_t now_ms) const
{
    if (m_reaction == Reaction::None || now_ms < m_reaction_at || now_ms - m_reaction_at >= kReactionMs[int(m_reaction)])
        return Reaction::None;
    return m_reaction;
}

void Motion::look_at(float x, float y, int64_t now_ms)
{
    m_target_x  = clamp1(x);
    m_target_y  = clamp1(y);
    m_looked_at = now_ms;
}

Pose Motion::pose(Mood mood, int64_t now_ms)
{
    Pose p;
    // Breathing: a slow stretch up from the bottom, slower asleep.
    const float breath_period = mood == Mood::Asleep ? 6000.f : 4000.f;
    const float breath        = 0.5f - 0.5f * std::cos(2.f * kPi * float(now_ms % int64_t(breath_period)) / breath_period);
    p.sy                      = 1.f + (mood == Mood::Asleep ? 0.03f : 0.02f) * breath;

    // Motion per mood.
    if (mood == Mood::Slicing)
        p.dy = -0.025f * std::fabs(std::sin(kPi * float(now_ms % 900) / 450.f)); // a busy bounce
    if (mood == Mood::Asleep)
        p.zs = float(now_ms % kZsPeriodMs) / float(kZsPeriodMs);

    // The eyes: toward the cursor while it moved lately, else back to the middle; printing watches its progress below.
    float tx = 0.f, ty = 0.f;
    if (m_looked_at >= 0 && now_ms - m_looked_at < kLookHoldMs) {
        tx = m_target_x;
        ty = m_target_y;
    }
    if (mood == Mood::Printing) {
        tx *= 0.5f;
        ty = 0.6f;
    }
    // Eased over about a fifth of a second, whatever the frame rate.
    const float dt  = m_last_pose < 0 ? 1000.f : float(std::max<int64_t>(0, now_ms - m_last_pose));
    const float k   = 1.f - std::exp(-dt / 200.f);
    m_look_x += (tx - m_look_x) * k;
    m_look_y += (ty - m_look_y) * k;
    m_last_pose = now_ms;
    if (has_open_eyes(mood)) {
        p.look_x = m_look_x;
        p.look_y = m_look_y;
        // Blinks at random intervals.
        if (m_next_blink < 0)
            m_next_blink = now_ms + kBlinkMinMs + int64_t(next_random() % uint32_t(kBlinkMaxMs - kBlinkMinMs));
        if (now_ms >= m_next_blink + kBlinkMs)
            m_next_blink = now_ms + kBlinkMinMs + int64_t(next_random() % uint32_t(kBlinkMaxMs - kBlinkMinMs));
        p.blink = now_ms >= m_next_blink && now_ms < m_next_blink + kBlinkMs;
    }

    // A reaction on top.
    const Reaction r = reaction(now_ms);
    if (r != Reaction::None) {
        const float t = float(now_ms - m_reaction_at) / float(kReactionMs[int(r)]); // 0..1
        const float s = std::sin(kPi * t);
        switch (r) {
        case Reaction::Hop:
            p.dy -= 0.12f * s;
            // squashed at take-off and landing
            p.sy *= 1.f - 0.06f * std::max(0.f, std::cos(kPi * t) * std::cos(kPi * t) - 0.5f) * 2.f;
            break;
        case Reaction::Wince:
            p.dx = 0.03f * std::sin(6.f * kPi * t) * (1.f - t);
            p.sy *= 1.f - 0.04f * s;
            p.blink = has_open_eyes(mood) && t < 0.35f; // eyes shut at the start
            break;
        case Reaction::Nod: p.dy += 0.04f * s; break;
        case Reaction::Stretch:
            p.sy *= 1.f + 0.08f * s;
            p.sx = 1.f - 0.03f * s;
            break;
        case Reaction::None: break;
        }
    }
    return p;
}

std::vector<Milestone> milestones(const std::vector<U1Jobs::Job> &jobs)
{
    std::vector<const U1Jobs::Job *> done;
    for (const U1Jobs::Job &job : jobs)
        if (job.state == U1Jobs::State::Completed)
            done.push_back(&job);
    // In the order they finished, by the printer's own end time where known, else when they were sent.
    std::stable_sort(done.begin(), done.end(), [](const U1Jobs::Job *a, const U1Jobs::Job *b) {
        const long long ta = a->ended_ms > 0 ? a->ended_ms : a->created_ms, tb = b->ended_ms > 0 ? b->ended_ms : b->created_ms;
        return ta < tb;
    });
    const auto is_milestone = [](int n) { return std::find(std::begin(kMilestones), std::end(kMilestones), n) != std::end(kMilestones); };
    std::vector<Milestone>     out;
    std::map<std::string, int> per_printer;
    int                        all = 0;
    for (const U1Jobs::Job *job : done) {
        const std::string printer = U1Jobs::printer_key(job->printer);
        const int         n       = ++per_printer[printer];
        ++all;
        if (is_milestone(n))
            out.push_back({"printer:" + printer + ":" + std::to_string(n), printer, n});
        if (is_milestone(all))
            out.push_back({"all:" + std::to_string(all), std::string(), all});
    }
    return out;
}

}} // namespace Slic3r::Tippy
