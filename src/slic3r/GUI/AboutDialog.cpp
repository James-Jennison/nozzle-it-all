#include "AboutDialog.hpp"
#include "I18N.hpp"

#include "libslic3r/Utils.hpp"
#include "libslic3r/Color.hpp"
#include "BuildCommit.hpp"
#include "GUI.hpp"
#include "GUI_App.hpp"
#include "MainFrame.hpp"
#include "NIATheme.hpp"
#include "format.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/HyperLink.hpp"
#include "Widgets/StaticLine.hpp"
#include "libslic3r_version.h"

#include "slic3r/GUI/GUI_Utils.hpp"
#include "libslic3r/libslic3r.h"
#include "slic3r/GUI/wxExtensions.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include <vector>
#include <wx/clipbrd.h>
#include <wx/panel.h>
#include <wx/wx.h>
#include <wx/gdicmn.h>
#include <wx/event.h>
#include <wx/dcclient.h>
#include <wx/dialog.h>
#include <wx/toplevel.h>
#include <wx/sizer.h>
#include <wx/html/htmlwin.h>
#include <wx/string.h>
#include <wx/utils.h>
#include <wx/colour.h>
#include <wx/dataobj.h>
#include <wx/statline.h>

namespace Slic3r {
namespace GUI {

AboutDialogLogo::AboutDialogLogo(wxWindow* parent)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize)
{
    this->SetBackgroundColour(*wxWHITE);
    this->logo = ScalableBitmap(this, Slic3r::var(NOZZLE_BRANDING ? "nozzle-it-all-desktop_256px.png" : "OrcaSlicer_192px.png"), wxBITMAP_TYPE_PNG);
    this->SetMinSize(this->logo.GetBmpSize());

    this->Bind(wxEVT_PAINT, &AboutDialogLogo::onRepaint, this);
}

void AboutDialogLogo::onRepaint(wxEvent &event)
{
    wxPaintDC dc(this);
    dc.SetBackgroundMode(wxTRANSPARENT);

    wxSize size = this->GetSize();
    int logo_w = this->logo.GetBmpWidth();
    int logo_h = this->logo.GetBmpHeight();
    dc.DrawBitmap(this->logo.bmp(), (size.GetWidth() - logo_w)/2, (size.GetHeight() - logo_h)/2, true);

    event.Skip();
}


// -----------------------------------------
// CopyrightsDialog
// -----------------------------------------
CopyrightsDialog::CopyrightsDialog()
    : DPIDialog(static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, from_u8((boost::format("%1% - %2%")
        % (wxGetApp().is_editor() ? SLIC3R_APP_FULL_NAME : GCODEVIEWER_APP_NAME)
        % _utf8(L("License Info"))).str()),
        wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
{
    this->SetFont(wxGetApp().normal_font());
	this->SetBackgroundColour(*wxWHITE);

    wxStaticLine *staticline1 = new wxStaticLine( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_HORIZONTAL );

	auto sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add( staticline1, 0, wxEXPAND | wxALL, 5 );

    fill_entries();

    m_html = new wxHtmlWindow(this, wxID_ANY, wxDefaultPosition,
                              wxSize(40 * em_unit(), 20 * em_unit()), wxHW_SCROLLBAR_AUTO);
    m_html->SetMinSize(wxSize(FromDIP(870),FromDIP(520)));
    m_html->SetBackgroundColour(*wxWHITE);
    wxFont font = get_default_font(this);
    const int fs = font.GetPointSize();
    const int fs2 = static_cast<int>(1.2f*fs);
    int size[] = { fs, fs, fs, fs, fs2, fs2, fs2 };

    m_html->SetFonts(font.GetFaceName(), font.GetFaceName(), size);
    m_html->SetBorders(2);
    m_html->SetPage(get_html_text());

    sizer->Add(m_html, 1, wxEXPAND | wxALL, 15);
    m_html->Bind(wxEVT_HTML_LINK_CLICKED, &CopyrightsDialog::onLinkClicked, this);

    SetSizer(sizer);
    sizer->SetSizeHints(this);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

void CopyrightsDialog::fill_entries()
{
    m_entries = {
        { "Admesh",                                         "",      "https://admesh.readthedocs.io/" },
        { "Anti-Grain Geometry",                            "",      "http://antigrain.com" },
        { "ArcWelderLib",                                   "",      "https://plugins.octoprint.org/plugins/arc_welder" },
        { "Boost",                                          "",      "http://www.boost.org" },
        { "Cereal",                                         "",      "http://uscilab.github.io/cereal" },
        { "CGAL",                                           "",      "https://www.cgal.org" },
        { "Clipper",                                        "",      "http://www.angusj.co" },
        { "libcurl",                                        "",      "https://curl.se/libcurl" },
        { "Draco",                                          "",      "https://google.github.io/draco/" },
        { "Eigen3",                                         "",      "http://eigen.tuxfamily.org" },
        { "Expat",                                          "",      "http://www.libexpat.org" },
        { "fast_float",                                     "",      "https://github.com/fastfloat/fast_float" },
        { "GLAD (Multi-Language GL Loader-Generator)",       "",      "https://github.com/Dav1dde/glad" },
        { "GLFW",                                           "",      "https://www.glfw.org" },
        { "GNU gettext",                                    "",      "https://www.gnu.org/software/gettext" },
        { "ImGUI",                                          "",      "https://github.com/ocornut/imgui" },
        { "ImGuizmo",                                       "",      "https://github.com/CedricGuillemet/ImGuizmo" },
        { "Libigl",                                         "",      "https://libigl.github.io" },
        { "libnest2d",                                      "",      "https://github.com/tamasmeszaros/libnest2d" },
        { "lib_fts",                                        "",      "https://www.forrestthewoods.com" },
        { "Mesa 3D",                                        "",      "https://mesa3d.org" },
        { "Miniz",                                          "",      "https://github.com/richgel999/miniz" },
        { "Nanosvg",                                        "",      "https://github.com/memononen/nanosvg" },
        { "nlohmann/json",                                  "",      "https://json.nlohmann.me" },
        { "Qhull",                                          "",      "http://qhull.org" },
        { "Open Cascade",                                   "",      "https://www.opencascade.com" },
        { "OpenGL",                                         "",      "https://www.opengl.org" },
        { "PoEdit",                                         "",      "https://poedit.net" },
        { "PrusaSlicer",                                    "",      "https://www.prusa3d.com" },
        { "Real-Time DXT1/DXT5 C compression library",      "",      "https://github.com/Cyan4973/RygsDXTc" },
        { "SemVer",                                         "",      "https://semver.org" },
        { "Shinyprofiler",                                  "",      "https://code.google.com/p/shinyprofiler" },
        { "SuperSlicer",                                    "",      "https://github.com/supermerill/SuperSlicer" },
        { "TBB",                                            "",      "https://www.intel.cn/content/www/cn/zh/developer/tools/oneapi/onetbb.html" },
        { "wxWidgets",                                      "",      "https://www.wxwidgets.org" },
        { "zlib",                                           "",      "http://zlib.net" },

    };
}

wxString CopyrightsDialog::get_html_text()
{
    wxColour bgr_clr = wxGetApp().get_window_default_clr();//wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);

    const auto text_clr = wxGetApp().get_label_clr_default();// wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
    const auto text_clr_str = encode_color(ColorRGB(text_clr.Red(), text_clr.Green(), text_clr.Blue()));
    const auto bgr_clr_str = encode_color(ColorRGB(bgr_clr.Red(), bgr_clr.Green(), bgr_clr.Blue()));

    const wxString copyright_str = _L("Copyright") + "&copy; ";

    wxString text = wxString::Format(
        "<html>"
            "<body bgcolor= %s link= %s>"
            "<font color=%s>"
                "<font size=\"5\">%s</font><br/>"
                "<font size=\"5\">%s</font>"
                "<a href=\"%s\">%s.</a><br/>"
                "<font size=\"5\">%s.</font><br/>"
                "<br /><br />"
                "<font size=\"5\">%s</font><br/>"
                "<font size=\"5\">%s:</font><br/>"
                "<br />"
                "<font size=\"3\">",
         bgr_clr_str, text_clr_str, text_clr_str,
        _L("License"),
        _L("Orca Slicer is licensed under "),
        "https://www.gnu.org/licenses/agpl-3.0.html",_L("GNU Affero General Public License, version 3"),
        _L("Orca Slicer is based on PrusaSlicer and BambuStudio"),
        _L("Libraries"),
        _L("This software uses open source components whose copyright and other proprietary rights belong to their respective owners"));

    for (auto& entry : m_entries) {
        text += format_wxstr(
                    "%s<br/>"
                    , entry.lib_name);

         text += wxString::Format(
                    "<a href=\"%s\">%s</a><br/><br/>"
                    , entry.link, entry.link);
    }

    text += wxString(
                "</font>"
            "</font>"
            "</body>"
        "</html>");

    return text;
}

void CopyrightsDialog::on_dpi_changed(const wxRect &suggested_rect)
{
    const wxFont& font = GetFont();
    const int fs = font.GetPointSize();
    const int fs2 = static_cast<int>(1.2f*fs);
    int font_size[] = { fs, fs, fs, fs, fs2, fs2, fs2 };

    m_html->SetFonts(font.GetFaceName(), font.GetFaceName(), font_size);

    const int& em = em_unit();

    msw_buttons_rescale(this, em, { wxID_CLOSE });

    const wxSize& size = wxSize(40 * em, 20 * em);

    m_html->SetMinSize(size);
    m_html->Refresh();

    SetMinSize(size);
    Fit();

    Refresh();
}

void CopyrightsDialog::onLinkClicked(wxHtmlLinkEvent &event)
{
    wxGetApp().open_browser_with_warning_dialog(event.GetLinkInfo().GetHref());
    event.Skip(false);
}

void CopyrightsDialog::onCloseDialog(wxEvent &)
{
     this->EndModal(wxID_CLOSE);
}

AboutDialog::AboutDialog()
    : DPIDialog(static_cast<wxWindow *>(wxGetApp().mainframe),wxID_ANY,from_u8((boost::format(_utf8(L("About %s"))) % (wxGetApp().is_editor() ? SLIC3R_APP_FULL_NAME : GCODEVIEWER_APP_NAME)).str()),wxDefaultPosition,
        wxDefaultSize, /*wxCAPTION*/wxDEFAULT_DIALOG_STYLE)
{
    SetFont(wxGetApp().normal_font());

#if NOZZLE_BRANDING
    build_nozzle_layout();
    return;
#endif

	SetBackgroundColour(*wxWHITE);

    wxPanel* m_panel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(560), FromDIP(125)), wxTAB_TRAVERSAL);

    wxBoxSizer *panel_versizer = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *vesizer  = new wxBoxSizer(wxVERTICAL);

    m_panel->SetSizer(panel_versizer);

    wxBoxSizer *ver_sizer = new wxBoxSizer(wxVERTICAL);

	auto main_sizer = new wxBoxSizer(wxVERTICAL);
    main_sizer->Add(m_panel, 1, wxEXPAND | wxALL, 0);
    main_sizer->Add(ver_sizer, 0, wxEXPAND | wxALL, 0);

    // The branded build uses its own application mark. The upstream build keeps the
    // wide Orca artwork that this dialog was originally laid out around.
#if NOZZLE_BRANDING
    m_logo_bitmap = ScalableBitmap(this, SLIC3R_APP_ICON_BASE, 125);
#else
    const bool is_dark = wxGetApp().app_config->get("dark_color_mode") == "1";
    m_logo_bitmap = ScalableBitmap(this, is_dark ? "OrcaSlicer_about_dark" : "OrcaSlicer_about", 125);
#endif
    m_logo = new wxStaticBitmap(this, wxID_ANY, m_logo_bitmap.bmp(), wxDefaultPosition,wxDefaultSize, 0);
    m_logo->SetSizer(vesizer);

    panel_versizer->Add(m_logo, 1, wxALL | wxEXPAND, 0);

    // version
    {

        auto _build_string_font = Label::Body_12;
        // _build_string_font.SetStyle(wxFONTSTYLE_ITALIC);

        vesizer->Add(0, 0, 1, wxEXPAND, FromDIP(5));
#if NOZZLE_BRANDING
        // TRN %s is the Nozzle It All Desktop product version.
        const wxString version_string = wxString::Format(_L("Version %s"), wxString::FromUTF8(NIA_DESKTOP_VERSION));
        // TRN The first %s is the OrcaSlicer engine version; the second is the source commit.
        const wxString build_string = wxString::Format(_L("Engine: OrcaSlicer %s | Build %s"),
                                                       wxString::FromUTF8(SoftFever_VERSION), build_commit_label);
#else
        const wxString version_string = wxString::FromUTF8(SoftFever_VERSION);
        // TRN %s is the commit the application was built from.
        const wxString build_string = wxString::Format(_L("Build %s"), build_commit_label);
#endif
        wxStaticText* version = new wxStaticText(this, wxID_ANY, version_string, wxDefaultPosition, wxDefaultSize);
        wxStaticText* credits_string = new wxStaticText(this, wxID_ANY, build_string, wxDefaultPosition, wxDefaultSize);
        credits_string->SetFont(_build_string_font);
        wxFont version_font = GetFont();
        version_font = version_font.Scaled(1.85f); // SetPointSize(20) not works on macOS because it uses a 72 PPI reference
        version->SetFont(version_font);
        version->SetForegroundColour(wxColour("#949494"));
        credits_string->SetForegroundColour(wxColour("#949494"));
        version->SetBackgroundColour(wxColour("#FFFFFF"));
        credits_string->SetBackgroundColour(wxColour("#FFFFFF"));

        vesizer->Add(version, 0, wxRIGHT | wxALIGN_RIGHT, FromDIP(20));
        vesizer->AddSpacer(FromDIP(5));
        vesizer->Add(credits_string, 0, wxRIGHT | wxALIGN_RIGHT, FromDIP(20));
        vesizer->Add(0, 0, 1, wxEXPAND, FromDIP(5));
    }

    wxBoxSizer *text_sizer_horiz = new wxBoxSizer(wxHORIZONTAL);
    wxBoxSizer *text_sizer = new wxBoxSizer(wxVERTICAL);
    text_sizer_horiz->Add( 0, 0, 0, wxLEFT, FromDIP(20));

    std::vector<wxString> text_list;
    text_list.push_back(_L("Open-source slicing stands on a tradition of collaboration and attribution. Slic3r, created by Alessandro Ranellucci and the RepRap community, laid the foundation. PrusaSlicer by Prusa Research built on that work, Bambu Studio forked from PrusaSlicer, and SuperSlicer extended it with community-driven enhancements. Each project carried the work of its predecessors forward, crediting those who came before."));
#if NOZZLE_BRANDING
    text_list.push_back(_L("Nozzle It All Desktop is a fork of OrcaSlicer that adds native Snapmaker U1 and Moonraker printer tools. All upstream credits below remain."));
#endif
    text_list.push_back(_L("OrcaSlicer began in that same spirit, drawing from PrusaSlicer, BambuStudio, SuperSlicer, and CuraSlicer. But it has since grown far beyond its origins — introducing advanced calibration tools, precise wall and seam control and hundreds of other features."));
    text_list.push_back(_L("Today, OrcaSlicer is the most widely used and actively developed open-source slicer in the 3D printing community. Many of its innovations have been adopted by other slicers, making it a driving force for the entire industry."));

    text_sizer->Add( 0, 0, 0, wxTOP, FromDIP(33));
    bool is_zh = wxGetApp().app_config->get("language") == "zh_CN";
    for (int i = 0; i < text_list.size(); i++)
    {
        auto staticText = new wxStaticText( this, wxID_ANY, wxEmptyString,wxDefaultPosition,wxSize(FromDIP(520), -1), wxALIGN_LEFT );
        staticText->SetForegroundColour(wxColour(107, 107, 107));
        staticText->SetBackgroundColour(*wxWHITE);
        staticText->SetMinSize(wxSize(FromDIP(520), -1));
        staticText->SetFont(Label::Body_12);
        if (is_zh) {
            wxString find_txt = "";
            wxString count_txt = "";
            for (auto  o = 0; o < text_list[i].length(); o++) {
                auto size = staticText->GetTextExtent(count_txt);
                if (size.x < FromDIP(506)) {
                    find_txt += text_list[i][o];
                    count_txt += text_list[i][o];
                } else {
                    find_txt += "\n";
                    find_txt += text_list[i][o];
                    count_txt = text_list[i][o];
                }
            }
            staticText->SetLabel(find_txt);
        } else {
            staticText->SetLabel(text_list[i]);
            staticText->Wrap(FromDIP(520));
        }

        text_sizer->Add( staticText, 0, wxUP | wxDOWN, FromDIP(3));
    }

    text_sizer_horiz->Add(text_sizer, 1, wxALL,0);
    ver_sizer->Add(text_sizer_horiz, 0, wxALL,0);
    ver_sizer->Add( 0, 0, 0, wxTOP, FromDIP(43));

    wxBoxSizer *copyright_ver_sizer = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *copyright_hor_sizer = new wxBoxSizer(wxHORIZONTAL);

    copyright_hor_sizer->Add(copyright_ver_sizer, 0, wxLEFT, FromDIP(20));

#if NOZZLE_BRANDING
    wxStaticText *html_text = new wxStaticText(this, wxID_ANY, _L("Copyright (C) 2026 Nozzle It All contributors. AGPL-3.0-or-later."), wxDefaultPosition, wxDefaultSize);
#else
    wxStaticText *html_text = new wxStaticText(this, wxID_ANY, _L("Copyright(C) 2026 OrcaSlicer Pte Ltd All Rights Reserved"), wxDefaultPosition, wxDefaultSize);
#endif
    html_text->SetForegroundColour(wxColour(107, 107, 107));

    copyright_ver_sizer->Add(html_text, 0, wxALL , 0);

    m_html = new wxHtmlWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHW_SCROLLBAR_NEVER /*NEVER*/);
      {
          wxFont font = get_default_font(this);
          const int fs = font.GetPointSize()-1;
          int size[] = {fs,fs,fs,fs,fs,fs,fs};
          m_html->SetFonts(font.GetFaceName(), font.GetFaceName(), size);
          m_html->SetMinSize(wxSize(FromDIP(-1), FromDIP(16)));
          m_html->SetBorders(2);
          wxColour   bgr_clr = GetBackgroundColour();
          const auto bgr_clr_str = encode_color(ColorRGB(bgr_clr.Red(), bgr_clr.Green(), bgr_clr.Blue()));
          const auto text = from_u8(
              (boost::format(
              "<html>"
              "<body bgcolor= \"" + bgr_clr_str + "\" >"
#if NOZZLE_BRANDING
              "<p style=\"text-align:left\"><a style=\"color:#009789\" href=\"https://nozzleitall.com\">https://nozzleitall.com</a></p>"
#else
              "<p style=\"text-align:left\"><a style=\"color:#009789\" href=\"https://www.orcaslicer.com\">https://www.orcaslicer.com</ a></p>"
#endif
              "</body>"
              "</html>")
            ).str());
          m_html->SetPage(text);
          copyright_ver_sizer->Add(m_html, 0, wxEXPAND, 0);
          m_html->Bind(wxEVT_HTML_LINK_CLICKED, &AboutDialog::onLinkClicked, this);
      }
    //Add "Portions copyright" button
    Button* button_portions = new Button(this,_L("License Info"));
    button_portions->SetStyle(ButtonStyle::Regular, ButtonType::Window);

    wxBoxSizer *copyright_button_ver = new wxBoxSizer(wxVERTICAL);
    copyright_button_ver->Add( 0, 0, 0, wxTOP, FromDIP(10));
    copyright_button_ver->Add(button_portions, 0, wxALL,0);

    copyright_hor_sizer->AddStretchSpacer();
    copyright_hor_sizer->Add(copyright_button_ver, 0, wxRIGHT, FromDIP(20));

    ver_sizer->Add(copyright_hor_sizer, 0, wxEXPAND ,0);
    ver_sizer->Add( 0, 0, 0, wxTOP, FromDIP(30));
    button_portions->Bind(wxEVT_BUTTON, &AboutDialog::onCopyrightBtn, this);

    wxGetApp().UpdateDlgDarkUI(this);
	SetSizerAndFit(main_sizer);
    CenterOnParent();
}

#if NOZZLE_BRANDING
void AboutDialog::build_nozzle_layout()
{
    const bool     dark       = wxGetApp().dark_mode();
    const wxColour background = NIATheme::background(dark);
    const wxColour surface    = NIATheme::surface(dark);
    const wxColour text       = NIATheme::text(dark);
    const wxColour muted      = NIATheme::text_muted(dark);
    const int      content_w  = FromDIP(560);

    SetBackgroundColour(background);
    SetForegroundColour(text);

    auto *main_sizer = new wxBoxSizer(wxVERTICAL);
    auto *card       = new wxPanel(this);
    m_nia_card       = card;
    card->SetBackgroundColour(surface);
    auto *card_sizer = new wxBoxSizer(wxVERTICAL);
    m_nia_labels.clear();

    // Plain static text wrapped to the card's width: each paragraph is laid out once, at its full height.
    auto add_label = [this, card, text, muted](wxSizer *sizer, const wxString &label, const wxFont &font, bool secondary,
                                               int flags, int border, int width) {
        auto *control = new wxStaticText(card, wxID_ANY, label);
        control->SetFont(font);
        control->SetForegroundColour(secondary ? muted : text);
        control->SetBackgroundColour(card->GetBackgroundColour());
        control->Wrap(width);
        sizer->Add(control, 0, flags, border);
        m_nia_labels.emplace_back(control, secondary);
        return control;
    };
    const int logo_px = 112, identity_w = content_w - FromDIP(logo_px + 24);

    auto *brand = new wxBoxSizer(wxHORIZONTAL);
    m_logo_bitmap = ScalableBitmap(card, SLIC3R_APP_ICON_BASE, logo_px);
    m_logo        = new wxStaticBitmap(card, wxID_ANY, m_logo_bitmap.bmp());
    m_logo->SetBackgroundColour(surface);
    brand->Add(m_logo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(24));

    auto *identity = new wxBoxSizer(wxVERTICAL);
    add_label(identity, _L("Nozzle It All Desktop"), Label::Head_24, false, 0, 0, identity_w);
    // TRN %s is the Nozzle It All for Desktop product version.
    add_label(identity, wxString::Format(_L("Version %s"), wxString::FromUTF8(NIA_DESKTOP_VERSION)), Label::Body_14,
              false, wxTOP, FromDIP(8), identity_w);
    // TRN The first %s is the OrcaSlicer engine version; the second is the source commit.
    add_label(identity,
              wxString::Format(_L("Engine: OrcaSlicer %s | Build %s"), wxString::FromUTF8(SoftFever_VERSION),
                               build_commit_label),
              Label::Body_12, true, wxTOP, FromDIP(4), identity_w);
    brand->Add(identity, 1, wxALIGN_CENTER_VERTICAL);
    card_sizer->Add(brand, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(28));
    card_sizer->AddSpacer(FromDIP(20));

    auto *rule = new StaticLine(card);
    m_nia_rule = rule;
    rule->SetLineColour(NIATheme::line(dark));
    card_sizer->Add(rule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(28));
    card_sizer->AddSpacer(FromDIP(20));

    // One column for the text, so every paragraph starts at the same left edge.
    auto *body = new wxBoxSizer(wxVERTICAL);
    add_label(body, _L("A focused workshop for slicing, filament mapping, and connected printer control."),
              Label::Head_14, false, 0, 0, content_w);
    add_label(body,
              // What this build does. Brought up to date when a phase of the plan is accepted.
              _L("Nozzle It All Desktop is built on the OrcaSlicer engine and adds printer tools of its own: a send that checks the printer and starts each print once and records a job as not started when another print took the printer first, one Printer tab that also holds the printer's web interface, a filament sync that lets you choose a toolhead for each filament before anything changes, a history of the jobs sent to a Snapmaker U1 with printing a job again, printer controls that ask before they move or heat and a Resume that checks the printer first, a Printers view of every saved printer with its state and live camera, adding a printer from a search of your own network, sending one print to several printers with a check for each, a queue of prints that you release one at a time, a notice when a print ends or pauses, Elegoo Centauri Carbon printers running COSMOS with a checked start and a filament sync from the CANVAS, a search of the 3dfilamentprofiles.com catalogue with your own key, a memory of the preset you chose for a tagged spool, a list of your spools with an estimate of what is left on each, importing a preset bundle from a link, a plate strip in Prepare that counts each plate's finished and accepted prints and sends ticked plates as separate checked jobs, a note before an import of what that kind of file leaves out, a fit preview for the cut tool's connectors, a repair and a boolean that are shown with their figures before they are kept, a list of what an object, a part or a height range sets itself beside the values it replaces, height ranges and varied layer heights marked on the preview\'s layer slider with a note before sending of whether the printer lists what a pause runs, the colors of a 3MF file from another program shown before any filament or paint is made of them, a note before a send to the Snapmaker U1 of which toolheads each mixed color is printed from, settings that are on no page found by the search, a record of each calibration test with what you read from it, a summary of the preview's issues and a Play button on its move slider, post-processing scripts that run only once you allow them, excluding one object of a running print, a comparison of the plate sliced for several printers, a list of what another slicer's project loses before a converted copy is made, tasks by their everyday names in the Speed Dial, a project history of saved and sent versions with what became of each print, a fingerprint of what each print was sliced from, likely printing problems and print goals before slicing, finished prints against their estimates, and AI auto-paint, which colours a model by its parts with an AI service you set up yourself and shows you the exact pictures and text before anything is sent."),
              Label::Body_13, true, wxTOP, FromDIP(14), content_w);
#ifdef __linux__
    {
        // Said only when it is so: the launcher names the engine in use when it is the one the AppImage carries
        // (scripts/nia-webkit); with the host's engine, by choice or for want of a library, nothing is said.
        wxString engine;
        if (wxGetEnv("NIA_BROWSER_ENGINE", &engine) && engine == "bundled")
            add_label(body,
                      _L("This build carries its own browser engine (WebKitGTK with WebRTC), so a printer's web interface can play a camera that needs WebRTC."),
                      Label::Body_13, true, wxTOP, FromDIP(10), content_w);
    }
#endif
    // What is being built and is not in this build yet. An item moves to the sentence above when it lands.
    add_label(body,
              _L("In development: more AI assistance, model discovery, and a phone companion."),
              Label::Body_13, true, wxTOP, FromDIP(10), content_w);

    add_label(body, _L("Open-source lineage"), Label::Head_12, false,
              wxTOP, FromDIP(14), content_w);
    add_label(body,
              _L("Built on OrcaSlicer, Bambu Studio, PrusaSlicer, Slic3r, SuperSlicer, CuraSlicer, and the work of their contributors. Nozzle It All is independently built and is not endorsed by those projects or their vendors."),
              Label::Body_12, true, wxTOP, FromDIP(14), content_w);
    add_label(body, _L("Copyright (C) 2026 Nozzle It All contributors. AGPL-3.0-or-later."), Label::Body_12,
              true, wxTOP, FromDIP(14), content_w);

    card_sizer->Add(body, 0, wxLEFT | wxRIGHT, FromDIP(28));

    auto *footer = new wxBoxSizer(wxHORIZONTAL);
    auto *site   = new HyperLink(card, _L("nozzleitall.com"), "https://nozzleitall.com");
    m_nia_site   = site;
    site->SetForegroundColour(NIATheme::accent(dark));
    site->SetBackgroundColour(surface);
    footer->Add(site, 0, wxALIGN_CENTER_VERTICAL);
    footer->AddStretchSpacer();

    auto *license = new Button(card, _L("License Info"));
    m_nia_license = license;
    license->SetStyle(ButtonStyle::Regular, ButtonType::Window);
    license->Bind(wxEVT_BUTTON, &AboutDialog::onCopyrightBtn, this);
    footer->Add(license, 0, wxALIGN_CENTER_VERTICAL);
    card_sizer->Add(footer, 0, wxEXPAND | wxALL, FromDIP(28));

    card->SetSizer(card_sizer);
    main_sizer->Add(card, 1, wxEXPAND | wxALL, FromDIP(12));

    SetSizerAndFit(main_sizer);
    apply_nozzle_theme();
    CenterOnParent();
}

void AboutDialog::apply_nozzle_theme()
{
    if (m_nia_card == nullptr)
        return;
    const bool dark = wxGetApp().dark_mode();
    const wxColour background = NIATheme::background(dark);
    const wxColour surface = NIATheme::surface(dark);
    const wxColour text = NIATheme::text(dark);
    const wxColour muted = NIATheme::text_muted(dark);
    wxGetApp().UpdateDlgDarkUI(this);
    SetBackgroundColour(background);
    SetForegroundColour(text);
    m_nia_card->SetBackgroundColour(surface);
    for (wxWindow *child : m_nia_card->GetChildren())
        if (child != m_nia_license)
            child->SetBackgroundColour(surface);
    for (const auto& [label, secondary] : m_nia_labels)
        label->SetForegroundColour(secondary ? muted : text);
    if (m_nia_rule != nullptr)
        m_nia_rule->SetLineColour(NIATheme::line(dark));
    if (m_nia_site != nullptr) {
        m_nia_site->SetBackgroundColour(surface);
        m_nia_site->SetForegroundColour(NIATheme::accent(dark));
    }
    if (m_nia_license != nullptr) {
        m_nia_license->SetBackgroundColour(NIATheme::surface_raised(dark));
        m_nia_license->SetForegroundColour(text);
    }
    Layout();
    Fit();
    Refresh();
}

void AboutDialog::on_sys_color_changed()
{
    apply_nozzle_theme();
}
#endif

void AboutDialog::on_dpi_changed(const wxRect &suggested_rect)
{
    m_logo_bitmap.msw_rescale();
    m_logo->SetBitmap(m_logo_bitmap.bmp());

#if NOZZLE_BRANDING
    apply_nozzle_theme();
    if (GetSizer() != nullptr)
        GetSizer()->SetSizeHints(this);
    Layout();
    Fit();
    Refresh();
    return;
#endif

    const wxFont& font = GetFont();
    const int fs = font.GetPointSize() - 1;
    int font_size[] = { fs, fs, fs, fs, fs, fs, fs };
    m_html->SetFonts(font.GetFaceName(), font.GetFaceName(), font_size);

    const int& em = em_unit();

    msw_buttons_rescale(this, em, { wxID_CLOSE, m_copy_rights_btn_id });

    m_html->SetMinSize(wxSize(-1, 16 * em));
    m_html->Refresh();

    const wxSize& size = wxSize(65 * em, 30 * em);

    SetMinSize(size);
    Fit();
    Refresh();
}

void AboutDialog::onLinkClicked(wxHtmlLinkEvent &event)
{
    wxGetApp().open_browser_with_warning_dialog(event.GetLinkInfo().GetHref());
    event.Skip(false);
}

void AboutDialog::onCloseDialog(wxEvent &)
{
    this->EndModal(wxID_CLOSE);
}

void AboutDialog::onCopyrightBtn(wxEvent &)
{
    CopyrightsDialog dlg;
    dlg.ShowModal();
}

void AboutDialog::onCopyToClipboard(wxEvent&)
{
    wxTheClipboard->Open();
    wxTheClipboard->SetData(new wxTextDataObject(_L("Version") + " " + GUI_App::format_display_version()));
    wxTheClipboard->Close();
}

} // namespace GUI
} // namespace Slic3r
