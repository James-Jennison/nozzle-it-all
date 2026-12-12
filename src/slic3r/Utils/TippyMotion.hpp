#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "slic3r/Utils/TippyMood.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

// Tippy alive (NIA Phase 8A A4, widened by the Owner 12 December 2026): how Tippy moves while it shows. Breathing,
// blinks at random, eyes that follow the cursor, a short reaction to what just happened, and motion per mood. Only the
// pose is decided here, from time and events; drawing it is TippyOverlay's. No wxWidgets dependency, so it is
// unit-tested directly. The caller decides whether motion is allowed at all (A3's rules and the app in front).
namespace Slic3r { namespace Tippy {

enum class Reaction {
    None,
    Hop,     ///< a print finished
    Wince,   ///< something went wrong
    Nod,     ///< Tippy was clicked
    Stretch, ///< waking up
};

/// How to draw Tippy in one frame.
struct Pose
{
    float dx = 0.f, dy = 0.f;         ///< the whole picture's offset, as a part of its height (dy < 0 is up)
    float sx = 1.f, sy = 1.f;         ///< the whole picture's scale about its bottom middle
    float look_x = 0.f, look_y = 0.f; ///< the pupils, -1..1 of how far they may move (look_y > 0 is down)
    bool  blink  = false;             ///< eyes closed for this frame
    float zs     = -1.f;              ///< asleep: phase 0..1 of the drifting z's; -1 for none
};

/// How far the pupils may move from where the picture has them, in pixels of the picture.
struct Travel
{
    float left = 0.f, right = 0.f, up = 0.f, down = 0.f;
};
/// The pupils' offset in pixels of the picture for a look direction (-1..1 each way, clamped), within *travel*.
std::pair<float, float> pupil_offset(float look_x, float look_y, const Travel &travel);

constexpr int64_t kReactionMs[] = {0, 600, 500, 450, 900}; ///< by Reaction
constexpr int64_t kBlinkMs      = 140;
constexpr int64_t kBlinkMinMs   = 2500; ///< between blinks, at random within these
constexpr int64_t kBlinkMaxMs   = 6500;
constexpr int64_t kLookHoldMs   = 4000; ///< after the cursor last moved the eyes go back to the middle
constexpr int64_t kZsPeriodMs   = 2400;

class Motion
{
public:
    explicit Motion(uint32_t seed = 1) : m_seed(seed ? seed : 1) {}

    /// Starts a reaction now; one already running is replaced.
    void react(Reaction reaction, int64_t now_ms);
    /// The cursor, relative to Tippy: -1..1 each way (clamped); x > 0 to the right, y > 0 below.
    void look_at(float x, float y, int64_t now_ms);
    /// The pose for *mood* at *now_ms*. Advances the blink schedule and eases the eyes toward where they look.
    Pose pose(Mood mood, int64_t now_ms);

    Reaction reaction(int64_t now_ms) const;

private:
    uint32_t next_random();

    uint32_t m_seed;
    Reaction m_reaction    = Reaction::None;
    int64_t  m_reaction_at = 0;
    float    m_target_x = 0.f, m_target_y = 0.f;
    int64_t  m_looked_at = -1;
    float    m_look_x = 0.f, m_look_y = 0.f;
    int64_t  m_last_pose = -1;
    int64_t  m_next_blink = -1;
};

/// Whether a mood's picture has eyes that move and blink (idle, slicing, printing, error); finished and asleep have
/// closed eyes in their pictures.
bool has_open_eyes(Mood mood);
/// The reaction to a change of mood: finished after printing hops, an error winces, waking stretches.
Reaction reaction_to(Mood from, Mood to);

/// Milestones (A4, added by the Owner 12 December 2026): from the job records, the prints this app sent that finished,
/// counted per printer and over all printers. A milestone is the Nth finished print for N in kMilestones.
constexpr int kMilestones[] = {1, 10, 25, 50, 100, 250, 500, 1000};
struct Milestone
{
    std::string id;      ///< "all:100" or "printer:<host[:port]>:100": what has been celebrated is remembered by it
    std::string printer; ///< host[:port]; empty for all printers
    int         count = 0;
};
/// Every milestone the records have reached, in the order the prints finished.
std::vector<Milestone> milestones(const std::vector<U1Jobs::Job> &jobs);

}} // namespace Slic3r::Tippy
