#pragma once

#include <functional>
#include <string>
#include <vector>

#include <wx/panel.h>
#include <wx/string.h>

class Label;
class StaticBox;
class wxScrolledWindow;
class wxSizeEvent;

namespace Slic3r { namespace GUI {

// Above the settings of an object, a part or a height range: which settings the selection sets itself, each with
// the value it has there and the value it would otherwise take, and from where. Choosing a row shows the setting.
class SettingOverridesPanel : public wxPanel
{
public:
    struct Row
    {
        std::string opt_id;    // what is handed back when the row is chosen
        wxString    label;     // the setting's name
        wxString    here;      // its value in the selection
        wxString    otherwise; // "Process: 2" or "Object: 2"
    };

    explicit SettingOverridesPanel(wxWindow* parent);

    // The rows shown are copied; on_choose is called later, outside the mouse event, with a row's opt_id.
    void set_content(const wxString& heading, const std::vector<Row>& rows, std::function<void(const std::string&)> on_choose);

    // After a change of DPI or theme: sizes and colours are taken again.
    void rebuild();

private:
    void on_size(wxSizeEvent& event);
    void fill_rows();
    void apply_colours();
    int  heading_margin() const;

    StaticBox*                              m_card { nullptr };
    Label*                                  m_heading { nullptr };
    wxScrolledWindow*                       m_list { nullptr };
    wxString                                m_heading_text;
    std::vector<Row>                        m_rows;
    std::function<void(const std::string&)> m_on_choose;
    int                                     m_wrapped_width { 0 };
};

}} // namespace Slic3r::GUI
