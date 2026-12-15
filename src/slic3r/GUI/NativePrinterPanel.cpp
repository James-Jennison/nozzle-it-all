#include "slic3r/Utils/NIATextSize.hpp"
#include "NativePrinterPanel.hpp"

#include <wx/choicdlg.h>
#include "NIALook.hpp"
#include "NIATheme.hpp"

#include "GUI_App.hpp"
#include "GUI.hpp"
#include "I18N.hpp"
#include "CreatePresetsDialog.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StateColor.hpp"
#include "Widgets/StaticBox.hpp"
#include "Widgets/SpinInput.hpp"
#include "format.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/DeviceWorkspaceState.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/U1PrintTask.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

#include <boost/algorithm/string/predicate.hpp>
#include <boost/log/trivial.hpp>

#include <wx/button.h>
#include <wx/clrpicker.h>
#include <wx/combobox.h>
#include <wx/dcclient.h>
#include <wx/dialog.h>
#include <wx/gauge.h>
#include <wx/sizer.h>
#include <wx/wrapsizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/tglbtn.h>
#include <wx/time.h>

#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <ctime>
#include <optional>
#include <utility>
#include <vector>

namespace Slic3r::GUI {

namespace PP = PrinterPanel;

// ---------------------------------------------------------------------------
// Printer address

std::string resolve_printer_lan_host()
{
    auto *bundle = wxGetApp().preset_bundle;
    if (bundle == nullptr)
        return {};

    // One entry says where the printer is: the Connection settings of the selected printer preset.
    // The send (Plater::send_gcode_u1_lan) and the filament sync read the same entry.
    const std::string address = bundle->printers.get_edited_preset().config.opt_string("print_host");

    // Accept "http://host[:port]/..." or a bare host; LAN addresses only.
    std::string host = address;
    if (const auto scheme = host.find("://"); scheme != std::string::npos)
        host = host.substr(scheme + 3);
    if (const auto slash = host.find('/'); slash != std::string::npos)
        host = host.substr(0, slash);
    const std::string bare = DeviceWorkspaceState::lan_host_from_address(host);
    return bare.empty() ? std::string() : host;
}

namespace {
std::string s_viewed_host; ///< main thread only
std::string s_viewed_name;
} // namespace

void view_printer(const std::string &host, const std::string &name)
{
    // The selected printer is shown as itself, not as "another printer".
    const bool other = !host.empty() && host != resolve_printer_lan_host();
    s_viewed_host    = other ? host : std::string();
    s_viewed_name    = other ? name : std::string();
}

std::string viewed_printer_lan_host() { return s_viewed_host.empty() ? resolve_printer_lan_host() : s_viewed_host; }
std::string viewed_printer_name() { return s_viewed_host.empty() ? std::string() : s_viewed_name; }

// ---------------------------------------------------------------------------
// Visual helpers

namespace {

using NIALook::Role;

// A text in its role (every text on this page is made by NIALook::text, so it is a ::Label).
void tone(wxStaticText *l, Role role)
{
    if (l != nullptr)
        NIALook::set_role(static_cast<::Label *>(l), role);
}

// A text that can be long and changes: wrapped at *width* pixels.
void set_wrapped(wxStaticText *l, const wxString &s, int width)
{
    l->SetLabel(s);
    static_cast<::Label *>(l)->Wrap(width);
}

// A card with its heading on the left and a muted note on the right of the heading row; children go in *content*.
StaticBox *titled_card(wxWindow *parent, const wxString &heading, const wxString &note_text, wxStaticText **note, wxBoxSizer *&content)
{
    StaticBox *box  = NIALook::card(parent);
    content         = NIALook::body(box);
    auto *head      = new wxBoxSizer(wxHORIZONTAL);
    head->Add(NIALook::text(box, heading, Role::Heading), 0, wxALIGN_CENTER_VERTICAL);
    head->AddStretchSpacer();
    auto *n = NIALook::text(box, note_text, Role::Note);
    head->Add(n, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, parent->FromDIP(NIALook::kGap));
    if (note != nullptr)
        *note = n;
    content->Add(head, 0, wxEXPAND | wxBOTTOM, parent->FromDIP(NIALook::kGap));
    return box;
}

// A name above its figure, in one cell of a row. The figure is returned in *value*.
wxBoxSizer *stat_cell(wxWindow *parent, const wxString &name, Role value_role, wxStaticText *&value, wxStaticText **name_out = nullptr)
{
    auto *cell = new wxBoxSizer(wxVERTICAL);
    auto *t    = NIALook::text(parent, name, Role::FigureLabel);
    value      = NIALook::text(parent, wxString("-"), value_role);
    cell->Add(t, 0);
    cell->Add(value, 0);
    if (name_out != nullptr)
        *name_out = t;
    return cell;
}

wxString temp_text(const PP::Heater &h)
{
    if (h.target > 0.)
        return wxString::Format(wxString::FromUTF8("%.0f° / %.0f°"), h.temperature, h.target);
    return wxString::Format(wxString::FromUTF8("%.0f° / off"), h.temperature);
}

long now_ms() { return static_cast<long>(wxGetLocalTimeMillis().GetValue()); }

wxString finish_clock(double remaining)
{
    const std::time_t at = std::time(nullptr) + static_cast<std::time_t>(remaining);
    char buf[16];
    std::strftime(buf, sizeof(buf), "%I:%M %p", std::localtime(&at));
    wxString s = wxString::FromUTF8(buf);
    if (s.StartsWith("0"))
        s.Remove(0, 1);
    return s;
}

} // namespace

// ---------------------------------------------------------------------------

template<class F> void NativePrinterPanel::post(F &&fn)
{
    const auto          lifetime   = m_lifetime;
    const std::uint64_t generation = m_client_generation;
    wxGetApp().CallAfter([lifetime, generation, fn = std::forward<F>(fn)]() mutable {
        NativePrinterPanel *self = lifetime->load();
        if (self != nullptr && self->m_client_generation == generation)
            fn(self);
    });
}

NativePrinterPanel::NativePrinterPanel(wxWindow *parent, CameraFn camera_fn)
    : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL), m_camera_fn(std::move(camera_fn)), m_lifetime(std::make_shared<std::atomic<NativePrinterPanel *>>(this))
{
    SetScrollRate(0, FromDIP(12));
    build();
    apply_colors();
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) {
        // One column below 900 DIP, more at a larger text size (Preferences), whose columns need more room.
        const int width = e.GetSize().GetWidth();
        set_compact(width < FromDIP(int(900 * NIATextSize::scale())));
        // The right column has two fifths of the width beside the camera, all of it in one column. Five figures fit
        // a row when each has room for the widest, a heater's "888° / 888°".
        if (m_nozzle_value != nullptr) {
            const int column = m_compact ? width - FromDIP(2 * NIALook::kPad) : (width - FromDIP(3 * NIALook::kPad)) * 2 / 5;
            const int figure = m_nozzle_value->GetTextExtent(wxString::FromUTF8("888° / 888°")).x + FromDIP(NIALook::kGap + NIALook::kSmall);
            set_stats_one_row(column - FromDIP(2 * NIALook::kPad) >= 5 * figure);
        }
        e.Skip();
        CallAfter([this] { fit_camera(); }); // after the sizers have placed the cards at the new size
    });
}

void NativePrinterPanel::scroll_by_rotation(int rotation)
{
    // Three scroll units a notch, as wx scrolls a window; what is left of a small touchpad step is kept for the next.
    m_wheel_rest += -rotation * 3;
    const int lines = m_wheel_rest / 120;
    m_wheel_rest -= lines * 120;
    if (lines == 0)
        return;
    int x = 0, y = 0;
    GetViewStart(&x, &y);
    Scroll(-1, std::max(0, y + lines));
}

#ifdef __WXGTK__
// GTK3 gives a wheel turn to the GtkScale inside a wxSlider before wx sees it on the slider's outer box, so the slider
// would move (wx/gtk/slider.cpp packs m_scale in a box). This handler on the scale itself takes the turn: the page
// scrolls and the scale is told the event was handled.
static gboolean slider_scroll_to_page(GtkWidget *, GdkEventScroll *event, gpointer panel)
{
    int rotation = 0;
    switch (event->direction) {
    case GDK_SCROLL_UP: rotation = 120; break;
    case GDK_SCROLL_DOWN: rotation = -120; break;
    case GDK_SCROLL_SMOOTH: rotation = int(-event->delta_y * 120.); break;
    default: break;
    }
    static_cast<NativePrinterPanel *>(panel)->scroll_by_rotation(rotation);
    return TRUE;
}
#endif

void NativePrinterPanel::unhook_fan_sliders()
{
#ifdef __WXGTK__
    for (FanRow &row : m_fan_rows)
        if (row.wheel_hook != 0 && row.slider != nullptr && row.slider->m_scale != nullptr) {
            g_signal_handler_disconnect(row.slider->m_scale, row.wheel_hook);
            row.wheel_hook = 0;
        }
#endif
}

bool NativePrinterPanel::Layout()
{
    // FitInside() sets the virtual size, which lays the window out again: that inner call only lays out. The flag is
    // reset however the call ends.
    if (m_in_layout)
        return wxScrolledWindow::Layout();
    struct Reentry
    {
        bool &flag;
        explicit Reentry(bool &f) : flag(f) { flag = true; }
        ~Reentry() { flag = false; }
    } reentry(m_in_layout);
    FitInside();
    return wxScrolledWindow::Layout();
}

NativePrinterPanel::~NativePrinterPanel()
{
    unhook_fan_sliders(); // the sliders are children and still exist here
    m_lifetime->store(nullptr);
    disconnect();
}

void NativePrinterPanel::build()
{
    using NIALook::kGap;
    using NIALook::kPad;
    using NIALook::kSection;
    using NIALook::kSmall;
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    auto *outer = new wxBoxSizer(wxVERTICAL);

    // Header: identity and connection on the left, health on the right.
    auto *header   = new wxBoxSizer(wxHORIZONTAL);
    auto *identity = new wxBoxSizer(wxVERTICAL);
    m_printer_name = NIALook::text(this, _L("Printer"), Role::Title);
    m_link_label   = NIALook::text(this, _L("Not connected"), Role::Note);
    m_health_label = NIALook::text(this, wxEmptyString, Role::Note);
    identity->Add(m_printer_name, 0);
    identity->Add(m_link_label, 0, wxTOP, FromDIP(kSmall));
    header->Add(identity, 0, wxALIGN_CENTER_VERTICAL);
    header->AddStretchSpacer();
    header->Add(m_health_label, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(kGap));
    m_ack_button = NIALook::button(this, _L("Acknowledge"));
    m_ack_button->SetToolTip(_L("Marks this fault as seen. Nothing is sent to the printer."));
    m_ack_button->Hide();
    m_ack_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { acknowledge_fault(); });
    header->Add(m_ack_button, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(kGap));
    outer->Add(header, 0, wxEXPAND | wxALL, FromDIP(kPad));

    m_columns = new wxBoxSizer(wxHORIZONTAL);
    m_left    = new wxBoxSizer(wxVERTICAL);
    m_right   = new wxBoxSizer(wxVERTICAL);

    // Camera
    wxBoxSizer *camera_body = nullptr;
    auto       *camera      = NIALook::card(this, _L("Live view"), camera_body);
    m_camera_card = camera;
    m_camera_host = new wxPanel(camera);
    m_camera_host->SetSizer(new wxBoxSizer(wxVERTICAL));
    m_camera_host->SetMinSize(FromDIP(wxSize(360, 240)));
    camera_body->Add(m_camera_host, 1, wxEXPAND);

    // Job: the file's name leads, the progress is the figure, and what is left follows.
    auto *job  = NIALook::card(this);
    m_job_card = job;
    auto *jb   = NIALook::body(job);
    auto *top  = new wxBoxSizer(wxHORIZONTAL);
    auto *name = new wxBoxSizer(wxVERTICAL);
    m_job_name     = NIALook::text(job, _L("No active print"), Role::Heading);
    m_job_detail   = NIALook::text(job, wxEmptyString, Role::Note);
    m_job_identity = NIALook::text(job, wxEmptyString, Role::Note);
    m_job_percent  = NIALook::text(job, wxEmptyString, Role::Figure);
    name->Add(m_job_name, 0, wxEXPAND);
    name->Add(m_job_detail, 0, wxTOP, FromDIP(kSmall));
    name->Add(m_job_identity, 0, wxTOP, FromDIP(kSmall));
    m_job_detail->Hide(); // shown while it has something to say
    m_job_identity->Hide();
    top->Add(name, 1, wxALIGN_CENTER_VERTICAL);
    top->Add(m_job_percent, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(kGap));
    jb->Add(top, 0, wxEXPAND);
    m_job_progress = new wxGauge(job, wxID_ANY, 1000, wxDefaultPosition, wxSize(-1, FromDIP(8)));
    jb->Add(m_job_progress, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(kGap));

    // What is left of the print: each shown only while the printer says it.
    auto *facts = new wxBoxSizer(wxHORIZONTAL);
    const auto add_fact = [&](int index, const wxString &title, wxStaticText *&value) {
        auto *cell = stat_cell(job, title, Role::Heading, value);
        m_fact_cells[index] = facts->Add(cell, 1, wxEXPAND | wxRIGHT, FromDIP(kSection));
    };
    add_fact(0, _L("Remaining"), m_job_remaining);
    add_fact(1, _L("Finishes"), m_job_finishes);
    add_fact(2, _L("Current layer"), m_job_layer);
    jb->Add(facts, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    show_facts(false, false, false);

    // Pause is the prominent action; Stop sits apart on the right.
    m_pause_button   = NIALook::button(job, _L("Pause"), true);
    m_adjust_button  = NIALook::button(job, _L("Adjust"));
    m_stop_button    = NIALook::button(job, _L("Stop print"));
    m_exclude_button = NIALook::button(job, _L("Exclude object") + "…");
    style_stop_button();
    auto *actions = new wxBoxSizer(wxHORIZONTAL);
    actions->Add(m_pause_button, 0, wxRIGHT, FromDIP(kGap));
    actions->Add(m_adjust_button, 0);
    actions->AddStretchSpacer();
    actions->Add(m_stop_button, 0);
    jb->Add(actions, 0, wxEXPAND);
    jb->Add(m_exclude_button, 0, wxTOP, FromDIP(kGap));
    // The job first, then the camera: what is printing stays above the fold.
    m_left->Add(job, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));
    m_left->Add(camera, 0, wxEXPAND); // as tall as fit_camera() makes it, not as tall as the other column

    m_resume_hold_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent &) { on_snapshot(PP::Snapshot(m_snapshot)); });
    m_pause_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        if (!m_client)
            return;
        // The button does what it said when it was pressed, not what a later status would make it say.
        if (m_pause_button_resumes)
            // Not on the stack of the click: the confirmation is modal.
            post([](NativePrinterPanel *self) { self->confirm_resume(); });
        else
            m_client->pause([this](const std::string &e) { post([e](NativePrinterPanel *self) { self->report_error("pause", e); }); });
    });
    m_adjust_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { show_adjust_dialog(); });
    m_stop_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { confirm_stop(); });
    // Not on the stack of the click: the choice and the confirmation are modal.
    m_exclude_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { post([](NativePrinterPanel *self) { self->confirm_exclude(); }); });

    // Live essentials: the heaters side by side, then the rest; a figure the printer does not report is not shown.
    wxBoxSizer *essentials_body = nullptr;
    auto       *essentials      = titled_card(this, _L("Live essentials"), _L("Current / target"), nullptr, essentials_body);
    auto       *heat_row        = new wxBoxSizer(wxHORIZONTAL);
    auto       *rest_row        = new wxBoxSizer(wxHORIZONTAL);
    const auto  add_stat = [&](int index, wxBoxSizer *row, const wxString &title, wxStaticText *&value, wxStaticText **title_out = nullptr) {
        auto *cell = stat_cell(essentials, title, Role::Figure, value, title_out);
        m_stat_cells[index] = row->Add(cell, 1, wxEXPAND | wxRIGHT, FromDIP(kGap));
    };
    add_stat(0, heat_row, _L("Nozzle"), m_nozzle_value, &m_nozzle_label);
    add_stat(1, heat_row, _L("Bed"), m_bed_value);
    add_stat(2, rest_row, _L("Speed"), m_speed_value);
    add_stat(3, rest_row, _L("Flow"), m_flow_value);
    add_stat(4, rest_row, _L("Chamber"), m_chamber_value);
    essentials_body->Add(heat_row, 0, wxEXPAND);
    essentials_body->Add(rest_row, 0, wxEXPAND | wxTOP, FromDIP(kGap));
    m_essentials_body = essentials_body;
    m_heat_row        = heat_row;
    m_rest_row        = rest_row;
    m_right->Add(essentials, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    // The material loaded comes second: what the printer holds matters more than its controls, and stays above the fold.
    // Material (multi-toolhead printers)
    wxBoxSizer *material_body = nullptr;
    auto       *material      = titled_card(this, _L("Material"), wxEmptyString, &m_material_note, material_body);
    m_material_card = material;
    m_material_row  = new wxBoxSizer(wxHORIZONTAL);
    material_body->Add(m_material_row, 0, wxEXPAND);
    m_right->Add(material, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));


    // Quick controls (filled from capabilities)
    wxBoxSizer *controls_body = nullptr;
    auto       *controls      = NIALook::card(this, _L("Quick controls"), controls_body);
    m_controls_card = controls;
    // Two controls a row (label, slider, value twice) beside the camera; one a row in the narrow one-column layout.
    m_controls_grid = new wxFlexGridSizer(6, FromDIP(kGap), FromDIP(kGap + kSmall));
    m_controls_grid->AddGrowableCol(1);
    m_controls_grid->AddGrowableCol(4);
    controls_body->Add(m_controls_grid, 0, wxEXPAND);
    m_right->Add(controls, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    // Motion, Temperature, Filament
    wxBoxSizer *actions_body = nullptr;
    auto       *actions_card = NIALook::card(this, _L("Controls"), actions_body);
    m_actions_card           = actions_card;
    build_actions(actions_card, actions_body);
    m_right->Add(actions_card, 0, wxEXPAND);

    m_columns->Add(m_left, 3, wxEXPAND | wxRIGHT, FromDIP(kPad));
    m_columns->Add(m_right, 2, wxEXPAND);
    outer->Add(m_columns, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(kPad));
    SetSizer(outer);

    on_snapshot(m_snapshot);
    rebuild_controls();
    rebuild_materials();
}

void NativePrinterPanel::set_compact(bool compact)
{
    if (compact == m_compact || m_columns == nullptr)
        return;
    m_compact = compact;
    // Narrow: job summary, camera, telemetry, controls, materials in one column.
    m_columns->SetOrientation(compact ? wxVERTICAL : wxHORIZONTAL);
    if (compact) {
        if (m_controls_grid->IsColGrowable(4))
            m_controls_grid->RemoveGrowableCol(4);
        m_controls_grid->SetCols(3);
    } else {
        m_controls_grid->SetCols(6);
        if (!m_controls_grid->IsColGrowable(4))
            m_controls_grid->AddGrowableCol(4);
    }
    m_left->Detach(m_camera_card);
    m_left->Detach(m_job_card);
    // The job first, then the camera, in either layout: what is printing stays above the fold.
    m_left->Add(m_job_card, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kPad));
    m_left->Add(m_camera_card, 0, wxEXPAND);
    // Stacked, each column is as tall as its cards: a stretch weight would hand it spare height, an empty gap below
    // the camera (measured at 960x640 with 150 % text). Side by side the weights share the width, three fifths and two.
    if (auto *item = m_columns->GetItem(m_left)) {
        item->SetFlag(compact ? (wxEXPAND | wxBOTTOM) : (wxEXPAND | wxRIGHT));
        item->SetProportion(compact ? 0 : 3);
    }
    if (auto *item = m_columns->GetItem(m_right))
        item->SetProportion(compact ? 0 : 2);
    Layout();
    CallAfter([this] { fit_camera(); });
}

void NativePrinterPanel::set_stats_one_row(bool one_row)
{
    if (one_row == m_stats_one_row || m_essentials_body == nullptr)
        return;
    m_stats_one_row = one_row;
    // The rest row moves whole, so the cells' sizer items (m_stat_cells) stay valid.
    if (one_row) {
        m_essentials_body->Detach(m_rest_row);
        m_heat_row->Add(m_rest_row, 3, wxEXPAND);
    } else {
        m_heat_row->Detach(m_rest_row);
        m_essentials_body->Add(m_rest_row, 0, wxEXPAND | wxTOP, FromDIP(NIALook::kGap));
    }
    Layout();
    CallAfter([this] { fit_camera(); });
}

void NativePrinterPanel::fit_camera()
{
    // The whole picture in view without scrolling: the camera ends at the bottom of the visible area (when the panel is
    // scrolled to the top), and is no taller than a 16:9 picture as wide as the card, so it is not letterboxed for
    // nothing. The picture keeps its shape inside (object-fit: contain), so a 4:3 camera shows whole too.
    if (m_camera_card == nullptr || m_camera_host == nullptr || !m_camera_card->IsShown())
        return;
    const int chrome  = std::max(0, m_camera_card->GetSize().y - m_camera_host->GetSize().y); // heading and padding
    const int top     = CalcUnscrolledPosition(m_camera_card->GetPosition()).y;
    const int visible = GetClientSize().y - top - chrome - FromDIP(NIALook::kPad);
    const int by_width = m_camera_host->GetSize().x * 9 / 16;
    const int height   = std::max(FromDIP(240), std::min(visible, by_width));
    if (std::abs(height - m_camera_host->GetMinSize().y) <= 2)
        return;
    m_camera_host->SetMinSize(wxSize(FromDIP(360), height));
    m_camera_host->SetMaxSize(wxSize(-1, height));
    Layout();
    FitInside();
}

void NativePrinterPanel::show_facts(bool remaining, bool finishes, bool layer)
{
    const bool shown[3] = {remaining, finishes, layer};
    bool       changed  = false;
    for (int i = 0; i < 3; ++i)
        if (m_fact_cells[i] != nullptr && m_fact_cells[i]->IsShown() != shown[i]) {
            m_fact_cells[i]->Show(shown[i]);
            changed = true;
        }
    if (changed) // the job card's height changed, and with it where the camera starts
        CallAfter([this] { fit_camera(); });
}

void NativePrinterPanel::show_stat(int index, bool shown)
{
    if (m_stat_cells[index] != nullptr)
        m_stat_cells[index]->Show(shown);
}

void NativePrinterPanel::style_stop_button()
{
    // The danger colour while the button can be pressed; the button greys its own text when it cannot.
    const bool dark = wxGetApp().dark_mode();
    m_stop_button->SetTextColor(StateColor(std::make_pair(NIATheme::text_muted(dark), (int) StateColor::Disabled),
                                           std::make_pair(NIATheme::danger(dark), (int) StateColor::Normal)));
}

void NativePrinterPanel::paint_tiles()
{
    const bool dark = wxGetApp().dark_mode();
    for (size_t i = 0; i < m_material_tiles.size(); ++i) {
        MaterialTile &tile   = m_material_tiles[i];
        const bool    active = i < m_snapshot.toolheads.size() && m_snapshot.toolheads[i].active;
        const wxColour bg    = active ? NIATheme::accent_soft(dark) : NIATheme::surface_sunken(dark);
        tile.panel->SetBackgroundColour(bg);
        for (wxStaticText *text : {tile.name, tile.detail})
            text->SetBackgroundColour(bg);
        const std::string &color = i < m_snapshot.toolheads.size() ? m_snapshot.toolheads[i].color : std::string();
        tile.swatch->SetBackgroundColour(color.empty() ? NIATheme::text_muted(dark) : wxColour(wxString::FromUTF8(color)));
        tile.panel->Refresh();
        tile.swatch->Refresh();
    }
}

// ---------------------------------------------------------------------------
// Connection

void NativePrinterPanel::set_active(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    if (active)
        connect();
    else
        disconnect();
}

void NativePrinterPanel::connect()
{
    disconnect();
    m_host = viewed_printer_lan_host();

    const DynamicPrintConfig &printer = wxGetApp().preset_bundle->printers.get_edited_preset().config;
    const std::string model = printer.has("printer_model") ? printer.opt_string("printer_model") : std::string();
    if (const std::string other = viewed_printer_name(); !other.empty())
        // The commands on this page go to the printer named here.
        // TRN %1% is a printer's name.
        set_wrapped(m_printer_name, GUI::format_wxstr(_L("%1% (not the printer selected for slicing)"), from_u8(other)), FromDIP(520));
    else
        set_wrapped(m_printer_name, model.empty() ? _L("Printer") : wxString::FromUTF8(model), FromDIP(520));

    if (m_host.empty()) {
        m_link_label->SetLabel(_L("No LAN address"));
        set_wrapped(m_health_label, _L("Enter the printer's IP address in the printer settings (Connection) to monitor it here."), FromDIP(360));
        m_health_label->Show();
        tone(m_health_label, Role::Warn);
        Layout();
        return;
    }

    ++m_client_generation;
    m_resume_in_flight  = false; // an answer for the previous printer is dropped with its generation
    m_resume_hold_until = {};
    m_action_in_flight  = false;
    m_link              = MoonrakerLiveClient::Link::Connecting;
    m_caps_received     = false; // another printer's capabilities say nothing about the next one
    m_acknowledged_fault.clear();
    m_resume_hold_timer.Stop();
    // "host", "host:port", "[v6]:port" or a bare IPv6 literal.
    const bool        bare_v6 = std::count(m_host.begin(), m_host.end(), ':') > 1 && m_host.front() != '[';
    const std::string base    = "http://" + (bare_v6 ? "[" + m_host + "]" : m_host);
    MoonrakerLiveClient::Callbacks callbacks;
    callbacks.link = [this](MoonrakerLiveClient::Link link, const std::string &detail) {
        post([link, detail](NativePrinterPanel *self) { self->on_link(link, detail); });
    };
    callbacks.capabilities = [this](const PP::Capabilities &caps) {
        post([caps](NativePrinterPanel *self) { self->on_capabilities(caps); });
    };
    callbacks.snapshot = [this](const PP::Snapshot &snap) {
        post([snap](NativePrinterPanel *self) { self->on_snapshot(snap); });
    };
    m_client = std::make_unique<MoonrakerLiveClient>(base, std::move(callbacks));
    m_link_label->SetLabel(GUI::format_wxstr(_L("Connecting to %s…"), m_host));
    Layout();
}

void NativePrinterPanel::refresh_job_identity(const PP::Snapshot &s)
{
    // The job this app sent under this exact name to this printer, if any. Looked up when the
    // file or its state changes; the record also takes the outcome the printer reports.
    // The last progress shown while the file printed: where a job stopped, kept with its outcome.
    if (!s.filename.empty() && (s.job_state == PP::JobState::Printing || s.job_state == PP::JobState::Paused)) {
        m_progress_file = s.filename;
        m_progress      = s.progress;
    }
    const bool changed = s.filename != m_identity_file || s.job_state != m_identity_state;
    if (!changed)
        return;
    m_identity_file  = s.filename;
    m_identity_state = s.job_state;
    // Read here, then forgotten once the printer shows the print stopped, so a later run of a file of the same name
    // never takes it.
    const double stopped_at = m_progress_file == s.filename ? std::max(m_progress, s.progress) : s.progress;
    if (s.job_state != PP::JobState::Printing && s.job_state != PP::JobState::Paused) {
        m_progress_file.clear();
        m_progress = -1.;
    }
    std::optional<U1Jobs::Job> job;
    if (!s.filename.empty())
        job = U1Jobs::find(m_host, s.filename);
    if (!job) {
        m_job_identity->Show(!s.filename.empty());
        set_wrapped(m_job_identity, _L("Not a job sent from this app."), FromDIP(360));
        Layout();
        return;
    }
    if (job->state == U1Jobs::State::Printing && s.job_state != PP::JobState::Printing && s.job_state != PP::JobState::Paused) {
        // Re-read and write under the journal's lock, so a send on another thread is never overwritten.
        const PP::JobState outcome    = s.job_state;
        const auto         updated    = U1Jobs::update(
            job->id,
            [outcome, stopped_at](U1Jobs::Job &record) -> std::optional<U1Jobs::State> {
                if (record.state != U1Jobs::State::Printing)
                    return std::nullopt;
                if (stopped_at > 0.)
                    record.progress = std::min(1., stopped_at);
                switch (outcome) {
                case PP::JobState::Complete: return U1Jobs::State::Completed;
                case PP::JobState::Cancelled: return U1Jobs::State::Cancelled;
                case PP::JobState::Error: return U1Jobs::State::Failed;
                default: return std::nullopt;
                }
            },
            "Outcome reported by the printer while the Printer tab was open.");
        if (updated) {
            job = updated;
            // The job's end was read here and not by the watcher: the spool list and the person are told all the same.
            if (wxGetApp().mainframe != nullptr && !wxGetApp().is_closing())
                wxGetApp().mainframe->notify_u1_job(*updated, false);
        }
    }
    // TRN %1% is a short job id, %2% a short file checksum, %3% how many Start commands were sent.
    wxString text = GUI::format_wxstr(_L("Job %1% · file SHA-256 %2%… verified on the printer · Starts sent: %3%"), job->id.substr(0, 8),
                                      job->sha256.substr(0, 12), job->start_sent ? 1 : 0);
    if (job->recovered_from_lost_ack)
        text += wxString::FromUTF8("  ·  ") + _L("Start confirmed from printer state after a lost reply");
    set_wrapped(m_job_identity, text, FromDIP(360));
    m_job_identity->Show();
    Layout();
}

void NativePrinterPanel::disconnect()
{
    ++m_client_generation;
    m_resume_in_flight  = false; // an answer for the previous printer is dropped with its generation
    m_resume_hold_until = {};
    m_action_in_flight  = false;
    m_link              = MoonrakerLiveClient::Link::Connecting;
    m_caps_received     = false; // another printer's capabilities say nothing about the next one
    m_acknowledged_fault.clear();
    m_resume_hold_timer.Stop(); // drop callbacks still in flight
    m_client.reset();
    if (m_camera_running && m_camera_fn)
        m_camera_fn(false, {}, {});
    m_camera_running = false;
}

void NativePrinterPanel::on_link(MoonrakerLiveClient::Link link, const std::string &detail)
{
    m_link = link;
    switch (link) {
    case MoonrakerLiveClient::Link::Connecting:
        m_link_label->SetLabel(GUI::format_wxstr(_L("Connecting to %s…"), m_host));
        tone(m_link_label, Role::Note);
        break;
    case MoonrakerLiveClient::Link::Connected:
        // Plain HTTP on the local network: say LAN, not "secure".
        m_link_label->SetLabel(GUI::format_wxstr(_L("Connected · LAN · %s"), m_host));
        tone(m_link_label, Role::Good);
        break;
    case MoonrakerLiveClient::Link::Unreachable:
        m_link_label->SetLabel(GUI::format_wxstr(_L("Can't reach %s"), m_host));
        tone(m_link_label, Role::Danger);
        set_wrapped(m_health_label, detail.empty() ? _L("Retrying…") : wxString::FromUTF8(detail) + " " + _L("Retrying…"), FromDIP(360));
        m_health_label->Show();
        tone(m_health_label, Role::Note);
        break;
    }
    refresh_actions();
    Layout();
}

void NativePrinterPanel::on_capabilities(const PP::Capabilities &caps)
{
    m_caps          = caps;
    m_caps_received = true;
    // The toolheads whose nozzle can be set.
    m_nozzle_choice->Clear();
    for (size_t i = 0; i < caps.extruders.size(); ++i)
        m_nozzle_choice->Append(wxString::Format("T%d", int(i) + 1));
    if (!caps.extruders.empty())
        m_nozzle_choice->SetSelection(0);
    m_nozzle_choice->Show(caps.extruders.size() > 1);
    rebuild_controls();
    rebuild_materials();

    const bool has_camera = !caps.webcams.empty();
    m_camera_card->Show(has_camera);
    if (has_camera)
        CallAfter([this] { fit_camera(); });
    if (m_camera_fn) {
        if (has_camera) {
            m_camera_fn(true, DeviceWorkspaceState::lan_host_from_address(m_host), caps.webcams.front());
            m_camera_running = true;
        } else if (m_camera_running) {
            m_camera_fn(false, {}, {});
            m_camera_running = false;
        }
    }
    apply_colors();
    Layout();
}

// ---------------------------------------------------------------------------
// Rendering

void NativePrinterPanel::on_snapshot(const PP::Snapshot &s)
{
    m_snapshot    = s;
    const bool running = s.job_state == PP::JobState::Printing || s.job_state == PP::JobState::Paused;

    // Health lives where "printing normally" would be; no separate panel.
    // A fault stays shown until the printer stops reporting it. Acknowledging it only marks it as seen here.
    wxString fault;
    for (const auto &w : s.warnings)
        fault += wxString::FromUTF8(fault.empty() ? "" : "  ·  ") + wxString::FromUTF8(w);
    if (fault.empty())
        m_acknowledged_fault.clear();
    const bool acknowledged = !fault.empty() && fault == m_acknowledged_fault;
    m_ack_button->Show(!fault.empty() && !acknowledged);
    if (!fault.empty()) {
        // TRN %1% is the fault as the printer words it.
        set_wrapped(m_health_label, acknowledged ? GUI::format_wxstr(_L("Acknowledged: %1%"), fault) : fault, FromDIP(360));
        tone(m_health_label, acknowledged ? Role::Warn : Role::Danger);
    } else if (m_client) {
        const wxString state = s.job_state == PP::JobState::Printing  ? _L("Printing normally") :
                               s.job_state == PP::JobState::Paused    ? _L("Paused") :
                               s.job_state == PP::JobState::Complete  ? _L("Print complete") :
                               s.job_state == PP::JobState::Cancelled ? _L("Print cancelled") :
                                                                        _L("Ready");
        m_health_label->SetLabel(state);
        tone(m_health_label, s.job_state == PP::JobState::Paused ? Role::Warn : Role::Good);
    }
    m_health_label->Show(!m_health_label->GetLabel().empty());

    // Job
    if (!s.filename.empty()) {
        set_wrapped(m_job_name, wxString::FromUTF8(s.filename), FromDIP(360));
        wxString detail;
        if (s.total_layers)
            detail = wxString::Format(_L("%d layers"), *s.total_layers);
        if (!s.job_message.empty())
            detail += wxString::FromUTF8(detail.empty() ? "" : " · ") + wxString::FromUTF8(s.job_message);
        set_wrapped(m_job_detail, detail, FromDIP(360));
    } else {
        m_job_name->SetLabel(_L("No active print"));
        set_wrapped(m_job_detail, m_client ? _L("Send a job from the slicer to start printing.") : wxString(), FromDIP(360));
    }
    m_job_detail->Show(!m_job_detail->GetLabel().empty());
    refresh_job_identity(s);
    m_job_percent->SetLabel(s.filename.empty() ? wxString() : wxString::Format("%.0f%%", s.progress * 100.));
    m_job_progress->SetValue(static_cast<int>(s.progress * 1000.));
    m_job_progress->Show(!s.filename.empty());
    // What the printer does not say is not shown.
    const bool has_remaining = running && s.remaining;
    const bool has_layer     = s.current_layer && s.total_layers;
    if (has_remaining) {
        m_job_remaining->SetLabel(wxString::FromUTF8(PP::format_duration(*s.remaining)));
        m_job_finishes->SetLabel(finish_clock(*s.remaining));
    }
    if (has_layer)
        m_job_layer->SetLabel(wxString::Format("%d / %d", *s.current_layer, *s.total_layers));
    show_facts(has_remaining, has_remaining, has_layer);
    // While a Resume is being checked or sent, and for a short while after the printer took one, the button
    // stays as it is: a status that still says "paused" must not offer a second Resume.
    // Once the printer has been seen out of the pause, the Resume has had its effect and holds nothing more.
    if (s.job_state != PP::JobState::Paused)
        m_resume_hold_until = {};
    const bool resume_settling = m_resume_in_flight ||
                                 (s.job_state == PP::JobState::Paused && std::chrono::steady_clock::now() < m_resume_hold_until);
    if (!resume_settling) {
        m_pause_button_resumes = s.job_state == PP::JobState::Paused;
        m_pause_button->SetLabel(m_pause_button_resumes ? _L("Resume") : _L("Pause"));
    }
    m_pause_button->Enable(running && m_client && !resume_settling);
    m_adjust_button->Enable(m_client != nullptr);
    m_stop_button->Enable(running && m_client);
    {
        // Shown always; disabled with the reason when no object can be excluded now.
        // Until the printer has said what it has, nothing is known about objects.
        const int  not_connected = 100;
        const PP::ExcludeRefusal why = PP::can_exclude(m_caps, s);
        m_exclude_button->Enable(m_client && m_caps_received && why == PP::ExcludeRefusal::None);
        wxString reason;
        if (!m_client || !m_caps_received)
            reason = _L("Not connected to the printer.");
        else switch (why) {
        case PP::ExcludeRefusal::None: reason = _L("Stop printing one object of this print and go on with the others."); break;
        case PP::ExcludeRefusal::NotSupported: reason = _L("This printer does not list the objects of a print. Excluding needs [exclude_object] in its Klipper configuration."); break;
        case PP::ExcludeRefusal::NoActivePrint: reason = _L("No print is running."); break;
        case PP::ExcludeRefusal::NoObjects: reason = _L("This print's file labels no objects. Slice with \"Exclude objects\" on to be able to exclude one."); break;
        case PP::ExcludeRefusal::LastObject: reason = _L("Only one object is left. To end the print, use Stop print."); break;
        default: break;
        }
        m_exclude_button->SetToolTip(reason);
        const int shown = (!m_client || !m_caps_received) ? not_connected : int(why);
        if (shown != m_exclude_logged) {
            m_exclude_logged = shown;
            BOOST_LOG_TRIVIAL(info) << "printer panel: exclude object: " << (shown == int(PP::ExcludeRefusal::None) ? "available" : into_u8(reason)) << " (" << m_snapshot.objects.size()
                                    << " objects, " << m_snapshot.excluded_objects.size() << " excluded)";
        }
    }

    // Telemetry: the active toolhead's nozzle.
    const PP::Toolhead *active = nullptr;
    for (const auto &t : s.toolheads)
        if (t.active)
            active = &t;
    if (active == nullptr && !s.toolheads.empty())
        active = &s.toolheads.front();
    if (active) {
        m_nozzle_value->SetLabel(temp_text(active->heater));
        const int index = int(active - s.toolheads.data());
        m_nozzle_label->SetLabel(s.toolheads.size() > 1 ? wxString::Format(_L("Nozzle · T%d"), index + 1) : _L("Nozzle"));
    }
    if (s.bed)
        m_bed_value->SetLabel(temp_text(*s.bed));
    if (s.chamber)
        m_chamber_value->SetLabel(wxString::Format(wxString::FromUTF8("%.0f°"), *s.chamber));
    // What the printer does not report is not shown: a printer without a heated bed or chamber has no such figure.
    show_stat(0, active != nullptr);
    show_stat(1, s.bed.has_value());
    show_stat(4, s.chamber.has_value());
    m_speed_value->SetLabel(wxString::Format("%d%%", s.speed_percent));
    m_flow_value->SetLabel(wxString::Format("%d%%", s.flow_percent));

    // Controls, unless the user just moved them.
    const long now = now_ms();
    for (auto &row : m_fan_rows) {
        int value = 0;
        if (row.part_fan)
            value = s.part_fan_percent.value_or(0);
        else
            for (const auto &[fan, pct] : s.fans)
                if (fan.object == row.control.object)
                    value = pct;
        if (now >= row.hold_until_ms) {
            row.slider->SetValue(value);
            row.value->SetLabel(wxString::Format("%d%%", value));
        }
    }
    for (auto &row : m_light_rows)
        for (const auto &[light, on] : s.lights)
            if (light.object == row.control.object)
                row.toggle->SetValue(on);

    // Materials
    for (size_t i = 0; i < m_material_tiles.size() && i < s.toolheads.size(); ++i) {
        const PP::Toolhead &t    = s.toolheads[i];
        MaterialTile       &tile = m_material_tiles[i];
        tile.detail->SetLabel(t.material.empty() ? (m_caps.toolhead_materials ? _L("Empty") : temp_text(t.heater)) :
                                                   wxString::FromUTF8(t.material));
    }
    paint_tiles();
    if (m_material_note)
        m_material_note->SetLabel(active && s.toolheads.size() > 1 ?
                                      wxString::Format(_L("Tool %d active"), int(active - s.toolheads.data()) + 1) :
                                      wxString());
    refresh_actions();
    Layout();
}

// ---------------------------------------------------------------------------
// Motion, Temperature, Filament

namespace {

wxString action_name(U1Controls::Action action)
{
    switch (action) {
    case U1Controls::Action::HomeAll: return _L("Home all");
    case U1Controls::Action::MotorsOff: return _L("Motors off");
    case U1Controls::Action::SetNozzleTemperature: return _L("Set nozzle");
    case U1Controls::Action::SetBedTemperature: return _L("Set bed");
    case U1Controls::Action::HeatersOff: return _L("Heaters off");
    case U1Controls::Action::LoadFilament: return _L("Load");
    case U1Controls::Action::UnloadFilament: break;
    }
    return _L("Unload");
}

wxString unavailable_text(U1Controls::Action action, U1Controls::Unavailable why)
{
    switch (why) {
    case U1Controls::Unavailable::None: break;
    case U1Controls::Unavailable::NotConnected: return _L("Not connected to the printer.");
    case U1Controls::Unavailable::NotReady: return _L("The printer reports that it is not ready.");
    case U1Controls::Unavailable::PrintActive: return _L("Not while a print is running or paused.");
    case U1Controls::Unavailable::PrintRunning: return _L("Not while a print is running. Pause it first.");
    case U1Controls::Unavailable::NoHeatedBed: return _L("This printer reports no heated bed.");
    case U1Controls::Unavailable::NoMacro:
        return action == U1Controls::Action::LoadFilament ? _L("This printer has no LOAD_FILAMENT macro. Load filament at the printer.") :
                                                            _L("This printer has no UNLOAD_FILAMENT macro. Unload filament at the printer.");
    }
    return {};
}

} // namespace

void NativePrinterPanel::build_actions(wxWindow *card, wxBoxSizer *body)
{
    using NIALook::kGap;
    using NIALook::kSmall;
    // One block for each group: its name, the reason it is unavailable (only while there is one), and its controls in
    // rows that fit the narrow column.
    // Motion and Filament side by side, Temperature under them across the card: the Monitor fits a 1920x1080 window
    // without scrolling (Owner, 2026-12-15).
    auto *pair = new wxBoxSizer(wxHORIZONTAL);
    body->Add(pair, 0, wxEXPAND);
    const auto add_group = [&](U1Controls::Group group, const wxString &title, wxSizer *parent, int proportion, int flags) {
        auto *block = new wxBoxSizer(wxVERTICAL);
        block->Add(NIALook::text(card, title, Role::Body), 0);
        m_group_reason[int(group)] = NIALook::text(card, wxEmptyString, Role::Note);
        block->Add(m_group_reason[int(group)], 0, wxEXPAND | wxTOP, FromDIP(kSmall));
        parent->Add(block, proportion, wxEXPAND | flags, FromDIP(NIALook::kPad));
        return block;
    };
    // A row that keeps its controls on one line where the column is wide enough and wraps them where it is not.
    const auto add_row = [&](wxBoxSizer *block) {
        auto *row = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        block->Add(row, 0, wxEXPAND | wxTOP, FromDIP(kGap));
        return row;
    };
    const auto add_button = [&](wxSizer *row, U1Controls::Action action) {
        auto *button = NIALook::button(card, action_name(action));
        row->Add(button, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(kGap));
        // Not on the stack of the click: a control may ask first, and the question is modal.
        button->Bind(wxEVT_BUTTON, [this, action](wxCommandEvent &) {
            wxGetApp().CallAfter([lifetime = m_lifetime, action] {
                if (NativePrinterPanel *self = lifetime->load())
                    self->run_action(action);
            });
        });
        m_action_buttons.push_back({action, button});
    };
    const auto add_target = [&](wxSizer *row, int max) {
        auto *spin = new ::SpinInput(card, "0", wxString::FromUTF8("°C"), wxDefaultPosition, wxSize(FromDIP(96), -1), 0, 0, max, 0);
        row->Add(spin, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(kGap));
        return spin;
    };

    auto *motion     = add_group(U1Controls::Group::Motion, _L("Motion"), pair, 1, wxRIGHT);
    auto *motion_row = add_row(motion);
    add_button(motion_row, U1Controls::Action::HomeAll);
    add_button(motion_row, U1Controls::Action::MotorsOff);

    // Nozzle, bed and Heaters off on one row where they fit.
    auto *filament     = add_group(U1Controls::Group::Filament, _L("Filament"), pair, 1, 0);
    auto *filament_row = add_row(filament);
    add_button(filament_row, U1Controls::Action::LoadFilament);
    add_button(filament_row, U1Controls::Action::UnloadFilament);

    auto *temperature = add_group(U1Controls::Group::Temperature, _L("Temperature"), body, 0, wxTOP);
    auto *temp_row    = add_row(temperature);
    m_nozzle_choice = new ::ComboBox(card, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(64), -1), 0, nullptr, wxCB_READONLY);
    temp_row->Add(m_nozzle_choice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, FromDIP(kGap));
    m_nozzle_choice->Hide();
    // The bounds only keep typing slips out; the printer enforces its own limits and its refusal is shown.
    m_nozzle_target = add_target(temp_row, 350);
    add_button(temp_row, U1Controls::Action::SetNozzleTemperature);
    temp_row->AddSpacer(FromDIP(kGap));
    m_bed_target = add_target(temp_row, 120);
    add_button(temp_row, U1Controls::Action::SetBedTemperature);
    temp_row->AddSpacer(FromDIP(kGap));
    add_button(temp_row, U1Controls::Action::HeatersOff);
}

U1Controls::PrinterFacts NativePrinterPanel::printer_facts() const
{
    U1Controls::PrinterFacts facts;
    facts.connected    = m_client != nullptr && m_link == MoonrakerLiveClient::Link::Connected;
    facts.ready        = m_snapshot.ready;
    facts.printing     = m_snapshot.job_state == PP::JobState::Printing;
    facts.paused       = m_snapshot.job_state == PP::JobState::Paused;
    facts.heated_bed   = m_caps.heated_bed;
    facts.load_macro   = m_caps.load_macro;
    facts.unload_macro = m_caps.unload_macro;
    return facts;
}

void NativePrinterPanel::refresh_actions()
{
    if (m_actions_card == nullptr)
        return;
    const U1Controls::PrinterFacts facts = printer_facts();
    std::vector<std::pair<wxString, wxString>> off[3]; // by group: control, reason
    int                                        count[3] = {0, 0, 0};
    for (const ActionButton &entry : m_action_buttons) {
        const U1Controls::Judgement judgement = U1Controls::judge(entry.action, facts);
        const int                   group     = int(U1Controls::group_of(entry.action));
        ++count[group];
        wxString reason = unavailable_text(entry.action, judgement.why);
        // While a confirmed control is with the printer, nothing else that needs a question is offered.
        if (reason.empty() && m_action_in_flight && judgement.risk != U1Controls::Risk::Light)
            reason = _L("Waiting for the printer's answer to the last control.");
        entry.button->Enable(reason.empty());
        if (!reason.empty())
            off[group].emplace_back(entry.button->GetLabel(), reason);
    }
    const auto usable = [&](U1Controls::Action action) {
        for (const ActionButton &entry : m_action_buttons)
            if (entry.action == action)
                return entry.button->IsEnabled();
        return false;
    };
    m_nozzle_target->Enable(usable(U1Controls::Action::SetNozzleTemperature));
    m_nozzle_choice->Enable(usable(U1Controls::Action::SetNozzleTemperature));
    m_bed_target->Enable(usable(U1Controls::Action::SetBedTemperature));

    for (int group = 0; group < 3; ++group) {
        wxString text;
        bool     same = !off[group].empty() && int(off[group].size()) == count[group];
        for (const auto &entry : off[group])
            same = same && entry.second == off[group].front().second;
        if (same)
            text = off[group].front().second;
        else
            for (const auto &entry : off[group])
                // TRN %1% is a control's name, %2% the reason it is disabled.
                text += (text.empty() ? wxString() : wxString("\n")) + GUI::format_wxstr(_L("%1%: %2%"), entry.first, entry.second);
        wxStaticText *line = m_group_reason[group];
        if (line->GetLabel() != text) {
            if (text.empty())
                line->SetLabel(text);
            else
                // Motion and Filament share the card's width, Temperature has the whole of it. Fixed widths: the
                // card may not be laid out yet when the first reason comes.
                set_wrapped(line, text, FromDIP(group == int(U1Controls::Group::Temperature) ? 560 : 260));
        }
        line->Show(!text.empty());
    }
}

void NativePrinterPanel::run_action(U1Controls::Action action)
{
    if (!m_client)
        return;
    using U1Controls::Action;
    using U1Controls::Risk;
    const int tool = std::max(0, m_nozzle_choice->GetSelection());
    if (action == Action::SetNozzleTemperature && tool >= int(m_caps.extruders.size()))
        return;
    // What is typed counts even when the field has not given up the focus yet; it is clamped to the field's range,
    // and the question shows the number that will be sent.
    for (::SpinInput *field : {m_nozzle_target, m_bed_target})
        field->SetValue(field->GetTextCtrl()->GetValue());
    const int target = action == Action::SetNozzleTemperature ? m_nozzle_target->GetValue() :
                       action == Action::SetBedTemperature    ? m_bed_target->GetValue() : 0;
    const U1Controls::Judgement judgement = U1Controls::judge(action, printer_facts(), target);
    if (!judgement || (m_action_in_flight && judgement.risk != Risk::Light)) {
        refresh_actions();
        return;
    }
    const std::string shown_file = m_snapshot.filename;
    // What the question is about: this connection to this printer, and for a nozzle this heater.
    const std::uint64_t asked_generation = m_client_generation;
    const std::string   heater           = action == Action::SetNozzleTemperature ? m_caps.extruders[size_t(tool)] :
                                           action == Action::SetBedTemperature    ? std::string("heater_bed") : std::string();
    if (judgement.risk != Risk::Light) {
        wxString question;
        switch (action) {
        case Action::HomeAll:
            question = _L("Home all axes?\n\nThe toolhead and the bed move. Check that nothing is in their way and that the bed is clear.");
            break;
        case Action::MotorsOff:
            question = _L("Switch the motors off?\n\nThe axes can then be moved by hand, and the printer has to home again before it prints.");
            break;
        case Action::SetNozzleTemperature:
            // TRN %1% is a toolhead number, %2% a temperature.
            question = GUI::format_wxstr(_L("Set the nozzle of toolhead %1% to %2% °C?"), tool + 1, target);
            break;
        case Action::SetBedTemperature:
            // TRN %1% is a temperature.
            question = GUI::format_wxstr(_L("Set the bed to %1% °C?"), target);
            break;
        case Action::HeatersOff: break;
        case Action::LoadFilament:
            question = _L("Load filament?\n\nThe printer runs its LOAD_FILAMENT macro, which heats the nozzle and feeds filament.");
            break;
        case Action::UnloadFilament:
            question = _L("Unload filament?\n\nThe printer runs its UNLOAD_FILAMENT macro, which heats the nozzle and pulls the filament back.");
            break;
        }
        if (judgement.risk == Risk::ConfirmDuringPrint)
            // TRN %1% is the file being printed.
            question += "\n\n" + GUI::format_wxstr(_L("The print %1% is in progress and this changes it."), from_u8(shown_file));
        MessageDialog dlg(this, question, action_name(action), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
        if (dlg.ShowModal() != wxID_YES || !m_client)
            return;
        // The printer may have changed while the question was open: what was confirmed must still be what is sent.
        // A new connection, even to the same address, is not the printer state that was asked about.
        const U1Controls::Judgement now = U1Controls::judge(action, printer_facts(), target);
        const bool same_nozzle = action != Action::SetNozzleTemperature ||
                                 (m_nozzle_choice->GetSelection() == tool && tool < int(m_caps.extruders.size()) &&
                                  m_caps.extruders[size_t(tool)] == heater);
        if (m_client_generation != asked_generation || !now || now.risk != judgement.risk || m_snapshot.filename != shown_file ||
            m_action_in_flight || !same_nozzle) {
            refresh_actions();
            show_error(this, _L("The printer's state changed while the question was open, so nothing was sent."), false);
            return;
        }
    }
    const std::string script = action == Action::HomeAll              ? PP::Commands::home_all() :
                               action == Action::MotorsOff            ? PP::Commands::motors_off() :
                               action == Action::SetNozzleTemperature ? PP::Commands::set_heater(heater, target) :
                               action == Action::SetBedTemperature    ? PP::Commands::set_heater(heater, target) :
                               action == Action::HeatersOff           ? PP::Commands::heaters_off() :
                               action == Action::LoadFilament         ? PP::Commands::load_filament() :
                                                                        PP::Commands::unload_filament();
    // A control that changes a print is noted in that job's record before it leaves.
    if (judgement.risk == Risk::ConfirmDuringPrint)
        if (const auto job = U1Jobs::find(m_client->base_url(), shown_file))
            U1Jobs::update(job->id, [](U1Jobs::Job &record) { return std::optional<U1Jobs::State>(record.state); }, {}, "CONTROL_SENT " + script);
    const bool held = judgement.risk != Risk::Light;
    if (held)
        m_action_in_flight = true;
    refresh_actions();
    Layout();
    // Sent once. The answer may arrive after this panel is gone or shows another printer.
    m_client->send_once(script, [lifetime = m_lifetime, generation = m_client_generation.load(), action, held](MoonrakerLiveClient::Sent sent,
                                                                                                            const std::string &detail) {
        wxGetApp().CallAfter([lifetime, generation, action, held, sent, detail] {
            NativePrinterPanel *self = lifetime->load();
            if (self == nullptr || self->m_client_generation != generation)
                return;
            if (held)
                self->m_action_in_flight = false;
            self->action_finished(action, sent, detail);
        });
    });
}

void NativePrinterPanel::action_finished(U1Controls::Action action, MoonrakerLiveClient::Sent sent, const std::string &detail)
{
    refresh_actions();
    Layout();
    switch (sent) {
    case MoonrakerLiveClient::Sent::Accepted: break;
    case MoonrakerLiveClient::Sent::Rejected:
        BOOST_LOG_TRIVIAL(error) << "Printer panel: control refused: " << detail;
        // TRN %1% is a control's name, %2% the printer's own message.
        show_error(this, GUI::format_wxstr(_L("The printer refused \"%1%\": %2%"), action_name(action), from_u8(detail)), false);
        break;
    case MoonrakerLiveClient::Sent::Unknown:
        BOOST_LOG_TRIVIAL(error) << "Printer panel: control unanswered: " << detail;
        // TRN %1% is a control's name.
        show_error(this,
                   GUI::format_wxstr(_L("\"%1%\" was sent once and the printer gave no usable answer. It was not sent again. "
                                        "The printer may still be carrying it out; check what it reports before doing anything else."),
                                     action_name(action)),
                   false);
        break;
    }
}

void NativePrinterPanel::acknowledge_fault()
{
    wxString fault;
    for (const auto &w : m_snapshot.warnings)
        fault += wxString::FromUTF8(fault.empty() ? "" : "  ·  ") + wxString::FromUTF8(w);
    if (fault.empty())
        return;
    // Only this is done: the fault is marked as seen and, for a job sent from here, noted in its record.
    // No request goes to the printer, so acknowledging can neither clear the fault there nor resume a print.
    m_acknowledged_fault = fault;
    if (m_client && !m_snapshot.filename.empty())
        if (const auto job = U1Jobs::find(m_client->base_url(), m_snapshot.filename))
            U1Jobs::update(job->id, [](U1Jobs::Job &record) { return std::optional<U1Jobs::State>(record.state); }, {}, "FAULT_ACKNOWLEDGED");
    on_snapshot(PP::Snapshot(m_snapshot));
}

void NativePrinterPanel::rebuild_controls()
{
    unhook_fan_sliders();
    m_controls_grid->Clear(true);
    m_fan_rows.clear();
    m_light_rows.clear();
    auto *card = m_controls_card;

    auto add_fan = [&](const PP::Control &control, bool part_fan, const wxString &title) {
        FanRow row;
        row.control  = control;
        row.part_fan = part_fan;
        row.slider   = new wxSlider(card, wxID_ANY, 0, 0, 100);
        row.value    = NIALook::text(card, "0%", Role::Body);
        m_controls_grid->Add(NIALook::text(card, title, Role::Body), 0, wxALIGN_CENTER_VERTICAL);
        m_controls_grid->Add(row.slider, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        m_controls_grid->Add(row.value, 0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT);
        const size_t index = m_fan_rows.size();
        auto send = [this, index](wxCommandEvent &) {
            if (!m_client || index >= m_fan_rows.size())
                return;
            FanRow &r  = m_fan_rows[index];
            const int v = r.slider->GetValue();
            r.value->SetLabel(wxString::Format("%d%%", v));
            r.hold_until_ms = now_ms() + 3000;
            m_client->send_gcode(r.part_fan ? PP::Commands::set_part_fan(v) : PP::Commands::set_fan(r.control, v),
                                 [this](const std::string &e) { post([e](NativePrinterPanel *self) { self->report_error("fan", e); }); });
        };
        // The page scrolls: a wheel turn over a fan slider scrolls it and never moves the slider, which would send the
        // printer a new fan speed for each step (measured: one turn sent M106 eight times, 100% down to 0%).
        row.slider->Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent &e) {
            if (e.GetWheelAxis() == wxMOUSE_WHEEL_VERTICAL)
                scroll_by_rotation(e.GetWheelDelta() > 0 ? e.GetWheelRotation() * 120 / e.GetWheelDelta() : 0);
        });
#ifdef __WXGTK__
        row.wheel_hook = g_signal_connect(row.slider->m_scale, "scroll-event", G_CALLBACK(slider_scroll_to_page), this);
#endif
        row.slider->Bind(wxEVT_SCROLL_THUMBRELEASE, [send](wxScrollEvent &e) { wxCommandEvent c; send(c); e.Skip(); });
        row.slider->Bind(wxEVT_SCROLL_CHANGED, [send](wxScrollEvent &e) { wxCommandEvent c; send(c); e.Skip(); });
        m_fan_rows.push_back(row);
    };
    if (m_caps.part_fan)
        add_fan({"fan", "fan", _u8L("Part cooling")}, true, _L("Part cooling"));
    for (const auto &fan : m_caps.fans)
        add_fan(fan, false, wxString::FromUTF8(fan.label));

    for (const auto &light : m_caps.lights) {
        LightRow row;
        row.control = light;
        row.toggle  = new wxToggleButton(card, wxID_ANY, _L("On"));
        m_controls_grid->Add(NIALook::text(card, wxString::FromUTF8(light.label), Role::Body), 0, wxALIGN_CENTER_VERTICAL);
        m_controls_grid->Add(row.toggle, 0);
        m_controls_grid->AddSpacer(0);
        const size_t index = m_light_rows.size();
        row.toggle->Bind(wxEVT_TOGGLEBUTTON, [this, index](wxCommandEvent &) {
            if (!m_client || index >= m_light_rows.size())
                return;
            const LightRow &r = m_light_rows[index];
            m_client->send_gcode(PP::Commands::set_light(r.control, r.toggle->GetValue()),
                                 [this](const std::string &e) { post([e](NativePrinterPanel *self) { self->report_error("light", e); }); });
        });
        m_light_rows.push_back(row);
    }
    m_controls_card->Show(!m_fan_rows.empty() || !m_light_rows.empty());
}

void NativePrinterPanel::rebuild_materials()
{
    m_material_row->Clear(true);
    m_material_tiles.clear();
    // One toolhead without material info adds nothing the telemetry lacks.
    const bool show = m_caps.extruders.size() > 1 || m_caps.toolhead_materials;
    m_material_card->Show(show);
    if (!show)
        return;
    for (size_t i = 0; i < m_caps.extruders.size(); ++i) {
        MaterialTile tile;
        tile.panel  = new wxPanel(m_material_card);
        auto *col   = new wxBoxSizer(wxVERTICAL);
        tile.swatch = new wxPanel(tile.panel, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(18, 18)));
        tile.name   = NIALook::text(tile.panel, wxString::Format("T%d", int(i + 1)), Role::Heading);
        tile.detail = NIALook::text(tile.panel, "-", Role::Note);
        col->Add(tile.swatch, 0, wxALIGN_CENTER | wxTOP, FromDIP(NIALook::kGap));
        col->Add(tile.name, 0, wxALIGN_CENTER | wxTOP, FromDIP(NIALook::kSmall));
        col->Add(tile.detail, 0, wxALIGN_CENTER | wxBOTTOM, FromDIP(NIALook::kGap));
        tile.panel->SetSizer(col);
        if (m_caps.toolhead_materials) {
            // Click a toolhead to view (tag-read) or edit (manual) its filament.
            tile.panel->SetCursor(wxCursor(wxCURSOR_HAND));
            tile.panel->SetToolTip(_L("View or edit this toolhead's filament"));
            for (wxWindow *w : {static_cast<wxWindow *>(tile.panel), tile.swatch, static_cast<wxWindow *>(tile.name),
                                static_cast<wxWindow *>(tile.detail)})
                w->Bind(wxEVT_LEFT_UP, [this, i](wxMouseEvent &) { CallAfter([this, i] { show_toolhead_dialog(i); }); });
        }
        m_material_row->Add(tile.panel, 1, wxEXPAND | (i + 1 < m_caps.extruders.size() ? wxRIGHT : 0), FromDIP(NIALook::kGap));
        m_material_tiles.push_back(tile);
    }
    paint_tiles();
}

void NativePrinterPanel::apply_colors()
{
    const bool dark = wxGetApp().dark_mode();
    wxGetApp().UpdateDarkUIWin(this);
    // The page, its cards and every NIALook text and button; then what the kit does not know.
    NIALook::retheme(this);
    style_stop_button();
    paint_tiles();
    const wxColour card = NIATheme::surface_raised(dark);
    for (FanRow &row : m_fan_rows)
        row.slider->SetBackgroundColour(card);
    for (LightRow &row : m_light_rows)
        row.toggle->SetBackgroundColour(card);
    Layout();
    Refresh();
}

void NativePrinterPanel::on_sys_color_changed()
{
    apply_colors();
    on_snapshot(m_snapshot);
}

// ---------------------------------------------------------------------------
// Actions

void NativePrinterPanel::show_adjust_dialog()
{
    if (!m_client)
        return;
    using NIALook::kGap;
    using NIALook::kPad;
    wxDialog dlg(this, wxID_ANY, _L("Adjust print"));
    dlg.SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    auto *card  = NIALook::card(&dlg);
    auto *sizer = new wxFlexGridSizer(3, FromDIP(kGap), FromDIP(kPad));
    sizer->AddGrowableCol(1);
    auto add = [&](const wxString &title, int value, int lo, int hi) {
        auto *slider = new wxSlider(card, wxID_ANY, value, lo, hi, wxDefaultPosition, FromDIP(wxSize(260, -1)));
        auto *out    = NIALook::text(card, wxString::Format("%d%%", value), Role::Figure);
        slider->Bind(wxEVT_SLIDER, [slider, out](wxCommandEvent &) { out->SetLabel(wxString::Format("%d%%", slider->GetValue())); });
        sizer->Add(NIALook::text(card, title, Role::Body), 0, wxALIGN_CENTER_VERTICAL);
        sizer->Add(slider, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        sizer->Add(out, 0, wxALIGN_CENTER_VERTICAL);
        return slider;
    };
    wxSlider *speed = add(_L("Print speed"), m_snapshot.speed_percent, 10, 300);
    wxSlider *flow  = add(_L("Flow"), m_snapshot.flow_percent, 50, 150);
    NIALook::body(card)->Add(sizer, 1, wxEXPAND);
    auto *cancel = NIALook::button(&dlg, _L("Cancel"));
    cancel->SetId(wxID_CANCEL);
    cancel->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent &) { dlg.EndModal(wxID_CANCEL); });
    auto *apply = NIALook::button(&dlg, _L("Apply"), true);
    apply->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent &) { dlg.EndModal(wxID_OK); });
    auto *buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer();
    buttons->Add(cancel, 0, wxRIGHT, FromDIP(kGap));
    buttons->Add(apply, 0);
    auto *outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(card, 1, wxEXPAND | wxALL, FromDIP(kPad));
    outer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(kPad));
    dlg.SetSizerAndFit(outer);
    wxGetApp().UpdateDlgDarkUI(&dlg);
    NIALook::retheme(&dlg);
    const wxColour behind = NIATheme::surface_raised(wxGetApp().dark_mode());
    speed->SetBackgroundColour(behind);
    flow->SetBackgroundColour(behind);
    if (dlg.ShowModal() != wxID_OK || !m_client)
        return;
    auto on_error = [this](const std::string &e) { post([e](NativePrinterPanel *self) { self->report_error("adjust", e); }); };
    if (speed->GetValue() != m_snapshot.speed_percent)
        m_client->send_gcode(PP::Commands::set_speed(speed->GetValue()), on_error);
    if (flow->GetValue() != m_snapshot.flow_percent)
        m_client->send_gcode(PP::Commands::set_flow(flow->GetValue()), on_error);
}

void NativePrinterPanel::confirm_resume()
{
    if (!m_client || m_resume_in_flight || !m_pause_button_resumes)
        return;
    const std::string shown_file = m_snapshot.filename;
    wxString question = GUI::format_wxstr(_L("Resume printing %s?\n\nThe toolhead moves back to the print and continues. "
                                             "Check that nothing is in its way."), from_u8(shown_file));
    // Resuming is its own decision. A fault the printer still reports is named in the question, acknowledged or not.
    wxString fault;
    for (const auto &w : m_snapshot.warnings)
        fault += wxString::FromUTF8(fault.empty() ? "" : "  ·  ") + wxString::FromUTF8(w);
    if (!fault.empty())
        // TRN %1% is the fault as the printer words it.
        question += "\n\n" + GUI::format_wxstr(_L("The printer reports: %1%"), fault);
    const std::uint64_t asked_generation = m_client_generation;
    MessageDialog dlg(this, question, _L("Resume print"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    // A new connection made while the question was open is not what was asked about.
    if (dlg.ShowModal() != wxID_YES || !m_client || m_resume_in_flight || m_client_generation != asked_generation)
        return;
    m_resume_in_flight = true;
    m_pause_button->Enable(false);
    const std::string printer = m_client->base_url();
    m_client->resume_guarded(
        shown_file,
        // Written before the Resume leaves, as a Start is. A failed note does not stop the Resume: unlike a
        // Start, a paused print is already the printer's, and the printer's state settles what happened.
        [printer, shown_file] {
            if (const auto job = U1Jobs::find(printer, shown_file))
                U1Jobs::update(job->id, [](U1Jobs::Job &record) { return std::optional<U1Jobs::State>(record.state); }, {}, "RESUME_SENT");
        },
        // Runs on an HTTP thread, possibly after this panel is gone: it carries the panel's liveness token and
        // the connection it was started on, not the panel.
        [lifetime = m_lifetime, generation = m_client_generation.load(), printer, shown_file](const MoonrakerLiveClient::ResumeResult &result) {
            wxGetApp().CallAfter([lifetime, generation, result, printer, shown_file] {
                NativePrinterPanel *self = lifetime->load();
                if (self != nullptr && self->m_client_generation == generation)
                    self->resume_finished(result, printer, shown_file);
            });
        });
}

void NativePrinterPanel::hold_resume()
{
    m_resume_hold_until = std::chrono::steady_clock::now() + std::chrono::seconds(RESUME_HOLD_S);
    // A paused printer sends no status until something changes, so the button is shown again by the clock.
    m_resume_hold_timer.StartOnce(RESUME_HOLD_S * 1000 + 200);
}

void NativePrinterPanel::resume_finished(const MoonrakerLiveClient::ResumeResult &result, const std::string &printer, const std::string &shown_file)
{
    using Kind = MoonrakerLiveClient::ResumeResult::Kind;
    m_resume_in_flight = false;
    const auto note = [&](const std::string &event) {
        if (const auto job = U1Jobs::find(printer, shown_file))
            U1Jobs::update(job->id, [](U1Jobs::Job &record) { return std::optional<U1Jobs::State>(record.state); }, {}, event);
    };
    wxString message;
    switch (result.kind) {
    case Kind::Accepted:
        // The printer took it. Its status follows on its own; until it does, no second Resume is offered.
        hold_resume();
        note("RESUME_ACCEPTED");
        break;
    case Kind::Refused:
        switch (result.check.refusal) {
        case U1Controls::ResumeRefusal::NotPaused:
            // TRN %1% is the printer's own word for its state: printing, standby, complete, ...
            message = GUI::format_wxstr(_L("The printer reports \"%1%\", not paused, so Resume was not sent."), result.check.printer_state);
            break;
        case U1Controls::ResumeRefusal::OtherFile:
            message = GUI::format_wxstr(_L("The printer is paused on another print (%1%), so Resume was not sent."), from_u8(result.check.filename));
            break;
        default: message = _L("The printer could not be reached to check that it is paused, so Resume was not sent."); break;
        }
        break;
    case Kind::Rejected:
        note("RESUME_REJECTED");
        message = GUI::format_wxstr(_L("The printer refused the Resume: %1%"), from_u8(result.detail));
        break;
    case Kind::Unknown:
        note("RESUME_UNCONFIRMED");
        hold_resume();
        message = result.after.printer_state.empty() ?
                      _L("The Resume was sent once and no answer came back, and the printer cannot be reached now. It was not sent again. "
                         "Check the printer before doing anything else.") :
                      GUI::format_wxstr(_L("The Resume was sent once and no answer came back. The printer now reports \"%1%\". "
                                           "It was not sent again."), result.after.printer_state);
        break;
    }
    on_snapshot(PP::Snapshot(m_snapshot));
    if (!message.empty())
        show_error(this, message, false);
}

void NativePrinterPanel::confirm_exclude()
{
    if (!m_client)
        return;
    const std::vector<std::string> names = PP::excludable_objects(m_caps, m_snapshot);
    if (names.empty())
        return;
    wxArrayString choices;
    for (const std::string &n : names)
        // TRN An object of the print in a list; %1% is its name, the second form marks the one being printed now.
        choices.Add(n == m_snapshot.current_object ? format_wxstr(_L("%1% (being printed now)"), from_u8(n)) : from_u8(n));
    // TRN %1% is the file being printed.
    wxSingleChoiceDialog pick(this, format_wxstr(_L("Which object of %1% should the printer stop printing?"), from_u8(m_snapshot.filename)),
                              _L("Exclude object"), choices);
    if (pick.ShowModal() != wxID_OK || !m_client)
        return;
    const std::string name = names[size_t(pick.GetSelection())];
    // TRN %1% is an object's name, %2% the file being printed.
    MessageDialog dlg(this,
                      format_wxstr(_L("Exclude %1% from the print of %2%? The printer stops printing it for the rest of this print and goes on with the "
                                      "others. This can't be undone."),
                                   from_u8(name), from_u8(m_snapshot.filename)),
                      _L("Exclude object"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    if (dlg.ShowModal() != wxID_YES || !m_client)
        return;
    // Asked again against the status now: the print may have ended or the object gone meanwhile.
    if (PP::can_exclude(m_caps, m_snapshot, name) != PP::ExcludeRefusal::None) {
        BOOST_LOG_TRIVIAL(info) << "printer panel: exclude " << name << " not sent; the print no longer allows it";
        return;
    }
    const std::string command = PP::Commands::exclude_object(name);
    if (command.empty()) {
        BOOST_LOG_TRIVIAL(warning) << "printer panel: exclude not sent; the object's name has characters a command can't carry";
        show_error(this, _L("This object's name has characters that can't be sent in a command, so nothing was sent to the printer."), false);
        return;
    }
    BOOST_LOG_TRIVIAL(info) << "printer panel: exclude object " << name << " confirmed";
    m_client->send_once(command, [lifetime = m_lifetime, name](MoonrakerLiveClient::Sent sent, const std::string &detail) {
        wxGetApp().CallAfter([lifetime, name, sent, detail] {
            BOOST_LOG_TRIVIAL(info) << "printer panel: exclude object " << name << ": "
                                    << (sent == MoonrakerLiveClient::Sent::Accepted ? "accepted" : sent == MoonrakerLiveClient::Sent::Rejected ? "refused" : "not known")
                                    << (detail.empty() ? "" : " (" + detail + ")");
            if (lifetime->load() == nullptr || sent == MoonrakerLiveClient::Sent::Accepted)
                return;
            // TRN %1% is an object's name, %2% what the printer answered.
            show_error(nullptr, sent == MoonrakerLiveClient::Sent::Rejected ?
                                    format_wxstr(_L("The printer refused to exclude %1%: %2%"), from_u8(name), from_u8(detail)) :
                                    format_wxstr(_L("No answer came back for excluding %1%. Look at the printer before trying again."), from_u8(name)));
        });
    });
}

void NativePrinterPanel::confirm_stop()
{
    if (!m_client)
        return;
    MessageDialog dlg(this, GUI::format_wxstr(_L("Stop printing %s? This can't be undone."), m_snapshot.filename), _L("Stop print"),
                      wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    if (dlg.ShowModal() != wxID_YES || !m_client)
        return;
    m_client->cancel([this](const std::string &e) { post([e](NativePrinterPanel *self) { self->report_error("stop", e); }); });
}

namespace {

// View/edit one toolhead's filament. Tag-read spools are read-only unless the
// user chooses Override (FORCE=1), matching the firmware's own rules.
class ToolheadFilamentDialog : public wxDialog
{
public:
    enum class Action { None, Save, Reread, CreatePreset };

    ToolheadFilamentDialog(wxWindow *parent, size_t index, const PP::Toolhead &t, bool busy, const wxString &matching_preset)
        : wxDialog(parent, wxID_ANY, wxString::Format(_L("Toolhead %d"), int(index + 1)), wxDefaultPosition, wxDefaultSize,
                   wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    {
        using NIALook::kGap;
        using NIALook::kPad;
        using NIALook::kSmall;
        using NIALook::Role;
        SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
        auto *frame = new wxBoxSizer(wxVERTICAL);
        auto *scroll = NIALook::scroll_body(this);
        m_scroll     = scroll;
        auto *top   = new wxBoxSizer(wxVERTICAL);
        const wxString state = !t.loaded   ? _L("No filament is loaded in this toolhead.") :
                               t.from_tag  ? _L("Read from the spool's RFID tag.") :
                                             _L("Set manually on the printer.");
        top->Add(NIALook::text(scroll, state, Role::Body), 0, wxBOTTOM, FromDIP(kGap));

        // The spool: brand, material, variant and color.
        auto *spool  = NIALook::card(scroll);
        auto *sbody  = NIALook::body(spool);
        auto *grid   = new wxFlexGridSizer(2, FromDIP(kGap), FromDIP(kPad));
        grid->AddGrowableCol(1);
        auto add_combo = [&](const wxString &label, const std::string &value, std::vector<std::string> suggestions) {
            if (!value.empty() && std::find(suggestions.begin(), suggestions.end(), value) == suggestions.end())
                suggestions.insert(suggestions.begin(), value);
            wxArrayString items;
            for (const auto &s : suggestions)
                items.Add(wxString::FromUTF8(s));
            auto *combo = new wxComboBox(spool, wxID_ANY, wxString::FromUTF8(value), wxDefaultPosition, FromDIP(wxSize(220, -1)), items);
            grid->Add(NIALook::text(spool, label, Role::Body), 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(combo, 1, wxEXPAND);
            return combo;
        };
        m_vendor = add_combo(_L("Brand"), t.vendor, {"Generic", "Snapmaker", "Polymaker", "Bambu Lab", "eSUN", "SUNLU", "Elegoo", "Overture"});
        m_type   = add_combo(_L("Material"), t.material, U1PrintTask::known_filament_types());
        m_sub    = add_combo(_L("Variant"), t.sub_type, U1PrintTask::known_filament_sub_types());
        m_color  = new wxColourPickerCtrl(spool, wxID_ANY, t.color.empty() ? *wxWHITE : wxColour(wxString::FromUTF8(t.color)));
        grid->Add(NIALook::text(spool, _L("Color"), Role::Body), 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(m_color, 0);
        sbody->Add(grid, 0, wxEXPAND);
        top->Add(spool, 0, wxEXPAND);

        // Extra tag data (weight, temperatures, drying...) when the reader provided it; only what it holds.
        if (t.from_tag && t.tag.is_object()) {
            wxBoxSizer *tag_body = nullptr;
            auto       *tag_card = NIALook::card(scroll, _L("From the tag"), tag_body);
            auto       *tag      = new wxFlexGridSizer(2, FromDIP(kSmall), FromDIP(kPad));
            auto        fact     = [&](const wxString &label, const wxString &value) {
                tag->Add(NIALook::text(tag_card, label, Role::Note));
                tag->Add(NIALook::text(tag_card, value, Role::Body));
            };
            auto num = [&](const char *key) { return t.tag.value(key, 0); };
            if (num("HOTEND_MAX_TEMP") > 0)
                fact(_L("Nozzle temperature"), wxString::Format("%d–%d °C", num("HOTEND_MIN_TEMP"), num("HOTEND_MAX_TEMP")));
            if (num("BED_TEMP") > 0)
                fact(_L("Bed temperature"), wxString::Format("%d °C", num("BED_TEMP")));
            if (num("WEIGHT") > 0)
                fact(_L("Spool weight"), wxString::Format("%d g", num("WEIGHT")));
            if (num("DRYING_TEMP") > 0)
                fact(_L("Drying"), wxString::Format(_L("%d °C for %d h"), num("DRYING_TEMP"), num("DRYING_TIME")));
            const std::string made = t.tag.value("MF_DATE", std::string());
            if (!made.empty() && made != "19700101")
                fact(_L("Manufactured"), wxString::FromUTF8(made));
            const std::string card = t.tag.value("CARD_TYPE", std::string());
            if (!card.empty())
                fact(_L("Tag"), wxString::FromUTF8(card));
            if (!tag->IsEmpty()) {
                tag_body->Add(tag, 0, wxEXPAND);
                top->Add(tag_card, 0, wxEXPAND | wxTOP, FromDIP(kPad));
            } else {
                delete tag;
                tag_card->Destroy();
            }
        }

        // Which slicer preset Sync Filament will use for this spool.
        if (t.loaded) {
            auto *preset_row = new wxBoxSizer(wxHORIZONTAL);
            preset_row->Add(NIALook::text(scroll,
                                          matching_preset.IsEmpty() ? _L("No slicer preset matches this spool; syncing uses Generic.") :
                                                                      _L("Slicer preset: ") + matching_preset,
                                          Role::Body, 360),
                            1, wxALIGN_CENTER_VERTICAL);
            if (matching_preset.IsEmpty()) {
                auto *create = NIALook::button(scroll, _L("Create preset"));
                create->SetToolTip(_L("Create a user preset for this brand, based on Generic, so future syncs use it"));
                create->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
                    if (m_type->GetValue().Strip(wxString::both).IsEmpty())
                        return;
                    m_action = Action::CreatePreset;
                    EndModal(wxID_OK);
                });
                preset_row->Add(create, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(kGap));
            }
            top->Add(preset_row, 0, wxEXPAND | wxTOP, FromDIP(kPad));
        }

        auto *note = NIALook::text(scroll, busy ? _L("Changes are available when the printer isn't printing.") : wxString(), Role::Note, 420);
        m_note     = note;
        m_note->Show(busy);
        top->Add(m_note, 0, wxTOP, FromDIP(kGap));
        scroll->SetSizer(top);

        auto *buttons = new wxBoxSizer(wxHORIZONTAL);
        if (t.from_tag) {
            auto *reread = NIALook::button(this, _L("Re-read tag"));
            m_override   = NIALook::button(this, _L("Override"));
            reread->Enable(!busy);
            m_override->Enable(!busy);
            buttons->Add(reread, 0, wxRIGHT, FromDIP(kGap));
            buttons->Add(m_override, 0, wxRIGHT, FromDIP(kGap));
            reread->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_action = Action::Reread; EndModal(wxID_OK); });
            m_override->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
                m_force = true;
                set_editable(true);
                m_override->Disable();
                m_note->SetLabel(_L("Saving replaces the tag's data on the printer until the tag is read again."));
                m_note->Show();
                NIALook::fit_window(this, m_scroll);
            });
        }
        buttons->AddStretchSpacer();
        auto *close = NIALook::button(this, _L("Close"));
        close->SetId(wxID_CANCEL);
        close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        buttons->Add(close, 0, wxRIGHT, FromDIP(kGap));
        m_save = NIALook::button(this, _L("Save"), true);
        buttons->Add(m_save);
        m_save->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
            if (m_type->GetValue().Strip(wxString::both).IsEmpty()) {
                MessageDialog(this, _L("Choose a material."), GetTitle(), wxOK | wxICON_WARNING).ShowModal();
                return;
            }
            m_action = Action::Save;
            EndModal(wxID_OK);
        });
        frame->Add(scroll, 1, wxEXPAND | wxALL, FromDIP(kPad));
        frame->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(kPad));
        SetSizer(frame);

        set_editable(t.editable && !busy);
        m_save->Show(t.loaded && !busy);
        wxGetApp().UpdateDlgDarkUI(this);
        NIALook::retheme(this);
        NIALook::fit_window(this, scroll);
        CenterOnParent();
    }

    Action      action() const { return m_action; }
    bool        force() const { return m_force; }
    std::string vendor() const { return into_u8(m_vendor->GetValue()); }
    std::string type() const { return into_u8(m_type->GetValue()); }
    std::string sub_type() const { return into_u8(m_sub->GetValue()); }
    std::string color() const { return into_u8(m_color->GetColour().GetAsString(wxC2S_HTML_SYNTAX)); }

private:
    void set_editable(bool on)
    {
        for (wxWindow *w : {static_cast<wxWindow *>(m_vendor), static_cast<wxWindow *>(m_type), static_cast<wxWindow *>(m_sub),
                            static_cast<wxWindow *>(m_color)})
            w->Enable(on);
        m_save->Enable(on);
    }

    wxScrolledWindow   *m_scroll   = nullptr;
    wxComboBox         *m_vendor   = nullptr;
    wxComboBox         *m_type     = nullptr;
    wxComboBox         *m_sub      = nullptr;
    wxColourPickerCtrl *m_color    = nullptr;
    wxStaticText       *m_note     = nullptr;
    ::Button           *m_override = nullptr;
    ::Button           *m_save     = nullptr;
    Action              m_action   = Action::None;
    bool                m_force    = false;
};

} // namespace

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string spool_name(const std::string &vendor, const std::string &type, const std::string &sub_type)
{
    std::string name = (vendor.empty() ? std::string("Generic") : vendor) + " " + type;
    if (!sub_type.empty())
        name += " " + sub_type;
    return name;
}

std::string base_name(const std::string &preset_name)
{
    std::string base = preset_name.substr(0, preset_name.find('@'));
    while (!base.empty() && base.back() == ' ')
        base.pop_back();
    return base;
}

// A compatible system or user filament preset named exactly *name*.
const Preset *preset_named(const std::string &name)
{
    const std::string wanted = lower(name);
    for (const Preset &p : wxGetApp().preset_bundle->filaments)
        if (p.is_compatible && p.is_visible && (p.is_system || p.is_user()) && lower(base_name(p.name)) == wanted)
            return &p;
    return nullptr;
}

// Creates "<name> @<printer>" from the compatible "Generic <type>" system
// preset with the spool's brand, the same way Create Filament does.
bool create_spool_preset(const std::string &name, const std::string &vendor, const std::string &type, std::string &error)
{
    PresetBundle *bundle      = wxGetApp().preset_bundle;
    const Preset *base_preset = nullptr;
    const std::string generic = "generic " + lower(type);
    for (const Preset &p : bundle->filaments)
        if (p.is_system && p.is_compatible && lower(base_name(p.name)) == generic) {
            base_preset = &p;
            break;
        }
    if (base_preset == nullptr) {
        error = "No Generic " + type + " preset is available for this printer to base it on.";
        return false;
    }
    const Preset *printer = bundle->printers.get_preset_base(bundle->printers.get_edited_preset());
    const std::string printer_name = printer ? printer->name : bundle->printers.get_edited_preset().name;

    DynamicConfig overrides;
    overrides.set_key_value("filament_vendor", new ConfigOptionStrings({vendor.empty() ? std::string("Generic") : vendor}));
    overrides.set_key_value("compatible_printers", new ConfigOptionStrings({printer_name}));
    overrides.set_key_value("filament_type", new ConfigOptionStrings({type}));
    std::vector<std::string> failures;
    if (!bundle->filaments.clone_presets_for_filament(base_preset, failures, name, new_user_filament_id(name), overrides, printer_name)) {
        error = failures.empty() ? std::string("The preset could not be saved.") : "Already exists: " + failures.front();
        return false;
    }
    bundle->update_compatible(PresetSelectCompatibleType::Always);
    wxGetApp().mainframe->update_side_preset_ui();
    wxGetApp().plater()->sidebar().update_all_preset_comboboxes();
    return true;
}

} // namespace

void NativePrinterPanel::show_toolhead_dialog(size_t index)
{
    if (!m_client || index >= m_snapshot.toolheads.size())
        return;
    const bool busy = m_snapshot.job_state == PP::JobState::Printing || m_snapshot.job_state == PP::JobState::Paused;
    const PP::Toolhead &t = m_snapshot.toolheads[index];
    const Preset *match   = t.loaded ? preset_named(spool_name(t.vendor, t.material, t.sub_type)) : nullptr;
    ToolheadFilamentDialog dlg(this, index, t, busy, match ? wxString::FromUTF8(match->label(false)) : wxString());
    if (dlg.ShowModal() != wxID_OK || !m_client)
        return;
    if (dlg.action() == ToolheadFilamentDialog::Action::CreatePreset) {
        std::string error;
        const std::string name = spool_name(dlg.vendor(), dlg.type(), dlg.sub_type());
        if (create_spool_preset(name, dlg.vendor(), dlg.type(), error))
            MessageDialog(this, GUI::format_wxstr(_L("Created the preset \"%s\". Sync Filament will use it for this spool."), name),
                          _L("Create preset"), wxOK | wxICON_INFORMATION).ShowModal();
        else
            MessageDialog(this, wxString::FromUTF8(error), _L("Create preset"), wxOK | wxICON_WARNING).ShowModal();
        return;
    }
    auto on_error = [this](const std::string &e) { post([e](NativePrinterPanel *self) { self->report_error("filament", e); }); };
    std::string script;
    if (dlg.action() == ToolheadFilamentDialog::Action::Reread)
        script = U1PrintTask::reread_tag_command(int(index));
    else if (dlg.action() == ToolheadFilamentDialog::Action::Save)
        script = U1PrintTask::set_filament_command(int(index), dlg.vendor(), dlg.type(), dlg.sub_type(), dlg.color(), dlg.force());
    if (!script.empty())
        m_client->send_gcode(script, on_error);
}

void NativePrinterPanel::report_error(const std::string &what, const std::string &error)
{
    BOOST_LOG_TRIVIAL(error) << "Printer panel: " << what << " failed: " << error;
    set_wrapped(m_health_label, GUI::format_wxstr(_L("The printer rejected the last command: %s"), error), FromDIP(360));
    m_health_label->Show();
    tone(m_health_label, Role::Danger);
    Layout();
}

} // namespace Slic3r::GUI
