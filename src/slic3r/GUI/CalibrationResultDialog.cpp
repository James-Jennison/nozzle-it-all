#include "CalibrationResultDialog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

#include <boost/filesystem/operations.hpp>
#include <boost/log/trivial.hpp>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/CalibrationWizard.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {
wxString kind_label(CalibrationJournal::Kind kind)
{
    using K = CalibrationJournal::Kind;
    switch (kind) {
    case K::FlowRatio: return _L("Flow ratio");
    case K::PressureAdvance: return _L("Pressure advance");
    case K::Temperature: return _L("Temperature");
    case K::MaxVolumetricSpeed: return _L("Max flowrate");
    case K::Retraction: return _L("Retraction");
    case K::Cornering: return _L("Cornering");
    case K::InputShapingFreq: return _L("Input Shaping Frequency");
    case K::InputShapingDamp: return _L("Input Shaping Damping/zeta factor");
    case K::VFA: return _L("VFA");
    }
    return {};
}

wxString setting_label(const std::string &key)
{
    const auto it = print_config_def.options.find(key);
    if (it == print_config_def.options.end())
        return wxString::FromUTF8(key);
    const std::string &name = !it->second.full_label.empty() ? it->second.full_label : it->second.label;
    return name.empty() ? wxString::FromUTF8(key) : _(name);
}

std::string now_text()
{
    const std::time_t now = std::time(nullptr);
    char              text[32];
    std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", std::localtime(&now));
    return text;
}
} // namespace

CalibrationResultDialog::CalibrationResultDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Record a calibration result"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX)
{
    using namespace NIALook;
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    SetFont(Label::Body_14);
    bool damaged = false;
    m_journal    = CalibrationJournal::Journal::load(CalibrationJournal::journal_path(data_dir()), &damaged);
    m_journal_damaged = damaged;
    for (size_t i = m_journal.tests.size(); i > 0; --i)
        m_order.push_back(i - 1);

    auto *sizer   = new wxBoxSizer(wxVERTICAL);
    m_body        = scroll_body(this);
    auto *content = new wxBoxSizer(wxVERTICAL);
    const int width = FromDIP(440);

    // One sentence on top: what to do (or, when the record is unreadable, what that means).
    content->Add(text(m_body,
                      damaged ? _L("The calibration record could not be read. A result recorded now starts a new record.") :
                                _L("Choose the test you printed, then enter what you read from it."),
                      damaged ? Role::Warn : Role::Body, 480),
                 0, wxBOTTOM, FromDIP(kPad));

    // The test: which one, and what saving its result would change.
    wxBoxSizer *test_content = nullptr;
    StaticBox  *test_card    = card(m_body, _L("Test"), test_content);
    m_tests = new ::ComboBox(test_card, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(width, -1), 0, nullptr, wxCB_READONLY);
    for (const size_t i : m_order) {
        const CalibrationJournal::Test &t = m_journal.tests[i];
        wxString                        range;
        if (t.start != 0. || t.end != 0.)
            // TRN A calibration test's range, such as "190–230".
            range = format_wxstr(_L(" (%1%–%2%)"), wxString::FromCDouble(t.start), wxString::FromCDouble(t.end));
        // TRN A calibration test in a list: when it was made, its kind, the filament preset; %4% is its range or nothing.
        m_tests->Append(format_wxstr(_L("%1%  %2%, %3%%4%"), wxString::FromUTF8(t.at), kind_label(t.kind), wxString::FromUTF8(t.filament_preset), range));
    }
    test_content->Add(m_tests, 0, wxEXPAND);
    m_change = text(test_card, wxEmptyString, Role::Note);
    test_content->Add(m_change, 0, wxTOP, FromDIP(kGap));
    content->Add(test_card, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));

    // What was read from the printed test, and where it is saved.
    wxBoxSizer *result_content = nullptr;
    StaticBox  *result_card    = card(m_body, _L("Result"), result_content);
    const auto field = [&](const wxString &label_text, ::TextInput *&input, wxWindow **row_out) {
        auto *row   = new wxPanel(result_card);
        auto *rowsz = new wxBoxSizer(wxVERTICAL);
        auto *label = text(row, label_text, Role::Note);
        input       = new ::TextInput(row, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(width, -1));
        rowsz->Add(label, 0, wxBOTTOM, FromDIP(kSmall));
        rowsz->Add(input, 0, wxEXPAND);
        row->SetSizer(rowsz);
        result_content->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
        if (row_out != nullptr)
            *row_out = row;
    };
    field(_L("Value read from the printed test"), m_value, nullptr);
    field(_L("Save to the filament preset named"), m_name, &m_name_row);
    field(_L("Note (optional)"), m_note, nullptr);
    content->Add(result_card, 0, wxEXPAND);
    auto *pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(content, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);

    auto *btns = new DialogButtons(this, {"OK", "No", "Cancel"});
    btns->GetOK()->SetLabel(_L("Save to filament preset"));
    btns->GetNO()->SetLabel(_L("Record only"));
    btns->UpdateButtons();
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        if (finish(true))
            EndModal(wxID_OK);
    });
    btns->GetNO()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        if (finish(false))
            EndModal(wxID_NO);
    });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    m_tests->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
        show_selected();
        e.Skip();
    });
    if (!m_order.empty())
        m_tests->SetSelection(0);
    show_selected();

    SetSizerAndFit(sizer);
    fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    retheme(this);
}

const CalibrationJournal::Test *CalibrationResultDialog::selected() const
{
    const int pick = m_tests->GetSelection();
    return pick >= 0 && size_t(pick) < m_order.size() ? &m_journal.tests[m_order[size_t(pick)]] : nullptr;
}

void CalibrationResultDialog::show_selected()
{
    const CalibrationJournal::Test *test = selected();
    wxString                        text;
    bool                            saves = false;
    if (test == nullptr)
        text = _L("No calibration test has been made yet. Make one from the Calibration menu first.");
    else if (const std::string key = CalibrationJournal::filament_setting(test->kind); key.empty())
        text = _L("This test's result is kept on record only; no filament setting is changed.");
    else {
        // As last saved: a calibration test edits the selected preset's copy, and that is not what is saved.
        const Preset *preset = wxGetApp().preset_bundle->filaments.find_preset(test->filament_preset, false, true);
        if (preset == nullptr)
            text = format_wxstr(_L("The filament preset \"%1%\" no longer exists; the result can be recorded only."), wxString::FromUTF8(test->filament_preset));
        else if (!preset->config.has(key))
            // TRN %1% is a filament preset.
            text = format_wxstr(_L("The filament preset \"%1%\" holds no such setting; the result can be recorded only."), wxString::FromUTF8(test->filament_preset));
        else {
            const std::string before = preset->config.opt_serialize(key);
            // TRN %1% is a setting, %2% a filament preset, %3% its value now.
            text  = format_wxstr(_L("Saving changes \"%1%\" in the filament preset \"%2%\". It is %3% now."), setting_label(key),
                                wxString::FromUTF8(test->filament_preset), wxString::FromUTF8(before));
            saves = true;
            m_name->GetTextCtrl()->ChangeValue(wxString::FromUTF8(preset->is_system ? test->filament_preset + " (calibrated)" : test->filament_preset));
        }
    }
    m_change->SetLabel(text);
    m_change->Wrap(FromDIP(440));
    m_name_row->Show(saves);
    if (wxWindow *ok = wxWindow::FindWindowById(wxID_OK, this))
        ok->Enable(saves);
    if (wxWindow *no = wxWindow::FindWindowById(wxID_NO, this))
        no->Enable(test != nullptr);
    if (GetSizer() != nullptr && m_body != nullptr)
        NIALook::fit_window(this, m_body);
}

bool CalibrationResultDialog::finish(bool save)
{
    const CalibrationJournal::Test *test = selected();
    if (test == nullptr)
        return false;
    const std::string journal_file = CalibrationJournal::journal_path(data_dir());
    if (m_journal_damaged) {
        // Kept aside, never written over, as the calibration tests' own record is: a person may want what it held.
        // Done first, so nothing is saved to a preset when the result cannot be recorded.
        if (!CalibrationJournal::set_aside(journal_file)) {
            BOOST_LOG_TRIVIAL(warning) << "calibration result: the unreadable record could not be moved aside; nothing written";
            MessageDialog(this, _L("The calibration record could not be read, nor moved aside, so the result was not recorded."), _L("Record a calibration result"),
                          wxOK | wxICON_WARNING)
                .ShowModal();
            return false;
        }
        m_journal_damaged = false;
    }
    const std::string value = into_u8(m_value->GetTextCtrl()->GetValue().Strip(wxString::both));
    const std::string key   = CalibrationJournal::filament_setting(test->kind);
    double            number = 0.;
    try {
        size_t used = 0;
        number      = std::stod(value, &used);
        if (used != value.size() || !std::isfinite(number))
            throw std::invalid_argument("not a number");
    } catch (const std::exception &) {
        MessageDialog(this, _L("Enter the value as a number, such as 0.98 or 215."), _L("Record a calibration result"), wxOK | wxICON_WARNING).ShowModal();
        return false;
    }
    CalibrationJournal::Result result;
    result.test_id = test->id;
    result.at      = now_text();
    result.value   = value;
    result.note    = into_u8(m_note->GetTextCtrl()->GetValue());
    if (!key.empty())
        result.setting = key;

    PresetCollection &filaments = wxGetApp().preset_bundle->filaments;
    const Preset     *preset    = key.empty() ? nullptr : filaments.find_preset(test->filament_preset, false, true);
    if (preset != nullptr && preset->config.has(key))
        result.before = preset->config.opt_serialize(key);

    if (save && preset != nullptr && preset->config.has(key)) {
        const ConfigOption *old = preset->config.option(key);
        std::unique_ptr<ConfigOption> changed(old->clone());
        // Every variant of the setting gets the value read.
        const auto *vector = dynamic_cast<const ConfigOptionVectorBase *>(old);
        const size_t count = vector != nullptr ? std::max<size_t>(1, vector->size()) : 1;
        std::string  text;
        const std::string one = old->type() == coInts ? std::to_string(int(std::lround(number))) : value;
        for (size_t i = 0; i < count; ++i)
            text += (i == 0 ? "" : ",") + one;
        changed->deserialize(text);
        std::map<std::string, ConfigOption *> values{{key, changed.get()}};
        std::unique_ptr<ConfigOption> pa_on;
        if (test->kind == CalibrationJournal::Kind::PressureAdvance && preset->config.has("enable_pressure_advance")) {
            pa_on.reset(preset->config.option("enable_pressure_advance")->clone());
            const auto *flags = dynamic_cast<const ConfigOptionVectorBase *>(pa_on.get());
            std::string on;
            for (size_t i = 0; i < std::max<size_t>(1, flags != nullptr ? flags->size() : 1); ++i)
                on += (i == 0 ? "" : ",") + std::string("1");
            pa_on->deserialize(on);
            values["enable_pressure_advance"] = pa_on.get();
        }
        const std::string name = into_u8(m_name->GetTextCtrl()->GetValue().Strip(wxString::both));
        wxString          message;
        // The options are handed to the save step: it either puts them into a preset with set_key_value(), which takes
        // them over, or deletes them when it refuses (an empty or taken name).
        changed.release();
        pa_on.release();
        if (!CalibrationWizard::save_preset(test->filament_preset, name, values, message, /*from_saved=*/true)) {
            MessageDialog(this, message, _L("Record a calibration result"), wxOK | wxICON_WARNING).ShowModal();
            return false;
        }
        result.saved_to = name;
        if (MainFrame *frame = wxGetApp().mainframe)
            frame->update_side_preset_ui();
    }
    m_journal.results.push_back(result);
    const bool written = m_journal.save(journal_file);
    BOOST_LOG_TRIVIAL(info) << "calibration result: " << CalibrationJournal::kind_name(test->kind) << " " << value << (result.saved_to.empty() ? " recorded" : " saved to " + result.saved_to)
                            << (result.setting.empty() ? "" : " (" + result.setting + " was " + result.before + ")") << (written ? "" : "; the record could not be written");
    if (!written)
        MessageDialog(this, _L("The calibration record could not be written. The preset was changed as shown."), _L("Record a calibration result"), wxOK | wxICON_WARNING).ShowModal();
    return true;
}

void CalibrationResultDialog::on_sys_color_changed() { NIALook::retheme(this); }

void CalibrationResultDialog::on_dpi_changed(const wxRect &)
{
    m_tests->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
