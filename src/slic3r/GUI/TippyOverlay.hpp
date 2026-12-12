#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <wx/timer.h>

#include "slic3r/Utils/NIAMotion.hpp"
#include "slic3r/Utils/TippyMood.hpp"
#include "slic3r/Utils/TippyMotion.hpp"

namespace Slic3r { namespace GUI {

class GLCanvas3D;
class GLTexture;

/// Tippy in the 3D view (NIA Phase 8A A4): a small Tippy on a violet tile above the 3D navigator, in one of six moods
/// decided by Tippy::decide() from what the app already knows: slicing and a slicing error from the plater, each
/// printer from the same read-only status read as its card on the Printers side (FleetPanel::read_status, every 15 s
/// on a worker thread while Tippy shows), and how long since the person last used the app (GUI_App::input_idle_ms()). Clicking Tippy lists
/// what it is reacting to, with a button to hide it; Preferences > General > "Show Tippy" (nia_tippy, on by default)
/// brings it back. Works with AI off: nothing here asks an AI. One Tippy for the app; drawn by each canvas that shows
/// the plate (3D view and Preview) in its ImGui overlay pass, on the main thread.
class TippyOverlay
{
public:
    static TippyOverlay &get();
    /// At application exit, before the canvases go: stops the timer and the worker thread (joined).
    static void shutdown();
    /// The "nia_tippy" setting (on unless it reads false or 0).
    static bool enabled();
    /// Ask Tippy (A6) is waiting for an answer: Tippy shows its busy face (unless something is wrong).
    static void set_thinking(bool thinking);

    /// Draws Tippy into *canvas*'s ImGui frame, *bottom_px* above the canvas's bottom edge.
    void render(GLCanvas3D &canvas, float bottom_px);
    /// The person used the 3D view (mouse or key): an asleep Tippy wakes at once. How long the person has been away
    /// is GUI_App::input_idle_ms(), every mouse and key event in the app.
    void touch();

    ~TippyOverlay();

private:
    TippyOverlay();
    void start();
    void tick();
    void read_printers();
    GLTexture *texture(Tippy::Mood mood);
    /// A picture of Tippy alive by file name under images/tippy ("tippy_idle_eyes.png"); loaded on first use.
    GLTexture *layer(const std::string &name);
    /// How far the pupils of *mood* may move (tippy_alive.json), the same for both eyes; none when unknown.
    Tippy::Travel travel(Tippy::Mood mood);
    /// Whether Tippy moves now: NIA small motion allowed (the setting and the system) and the window in front.
    bool moves_now();
    void anim_tick();
    /// Milestones from the job records: a new one is celebrated once (a hop and a line beside Tippy).
    void check_milestones();

    bool                                    m_started = false;
    wxTimer                                 m_timer;
    std::thread                             m_reader;
    std::shared_ptr<std::atomic<bool>>      m_alive   = std::make_shared<std::atomic<bool>>(true);
    std::shared_ptr<std::atomic<bool>>      m_stop    = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>>      m_reading = std::make_shared<std::atomic<bool>>(false);
    std::vector<Tippy::Printer>             m_printers;                 ///< as last read
    std::map<std::string, std::vector<std::string>> m_heaters;          ///< each printer's heater list, by address
    int64_t                                 m_last_drawn = 0;            ///< when a canvas last drew Tippy
    std::string                             m_list_key;                  ///< the printers (name and address) last read
    uint64_t                                m_generation = 0;            ///< bumped when that list changes
    std::array<std::unique_ptr<GLTexture>, 6> m_textures;               ///< by Tippy::Mood; loaded on first use
    std::array<bool, 6>                     m_texture_failed{};
    Tippy::Mood                             m_mood     = Tippy::Mood::Idle;
    Tippy::Mood                             m_previous = Tippy::Mood::Idle;
    Slic3r::NIAMotion::Fader                m_fade{Slic3r::NIAMotion::kDurationMs}; ///< the new mood over the previous
    bool                                    m_open = false;              ///< the "what Tippy sees" box shows
    // Tippy alive
    Tippy::Motion                           m_motion{uint32_t(std::chrono::steady_clock::now().time_since_epoch().count())};
    wxTimer                                 m_anim;                      ///< draws again about 12 times a second while Tippy moves
    bool                                    m_moving = false;            ///< as last decided, for the log
    std::map<std::string, std::unique_ptr<GLTexture>> m_layers;
    std::map<std::string, bool>             m_layer_failed;
    std::map<int, Tippy::Travel>            m_travel;                    ///< by mood, read once
    bool                                    m_travel_read = false;
    unsigned long long                      m_milestone_generation = ~0ull; ///< the journal generation last checked
    long long                               m_milestone_changed = -1;
    std::string                             m_moment;                    ///< a milestone's line, shown beside Tippy
    int64_t                                 m_moment_until = 0;
};

}} // namespace Slic3r::GUI
