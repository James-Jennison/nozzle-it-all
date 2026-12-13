#pragma once

#include <string>
#include <wx/scrolwin.h>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/Utils/ProjectVersions.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

class Button;
class Label;
class TextInput;
class wxListCtrl;
class wxStaticBitmap;
class wxTextCtrl;
class wxWindow;

namespace Slic3r { namespace GUI {

// One place for the project's history: the versions kept when it was saved or sent to a printer, and those saved by
// name, each with what became of its prints; this session's Undo steps. A version is previewed before it is opened,
// and opens as a copy, so the project's own file is never replaced.
class ProjectHistoryDialog : public DPIDialog
{
public:
    /// The versions of the open project, or with *project_path* those of the project file there (the Home page's
    /// library): then nothing of the open project is shown, and no version can be saved from the dialog.
    explicit ProjectHistoryDialog(wxWindow *parent, const std::string &project_path = {});

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    std::string                              m_folder;
    std::string                              m_path;         ///< the project file shown; empty for the open project
    wxString                                 m_project_name; ///< the name a version opened as a copy is given
    std::vector<ProjectVersions::Version>    m_versions; // newest first
    std::vector<U1Jobs::Job>                 m_jobs;
    ::TextInput                             *m_name{nullptr};
    ::Button                                *m_save{nullptr};
    ::Button                                *m_open{nullptr};
    wxListCtrl                              *m_list{nullptr};
    wxStaticBitmap                          *m_picture{nullptr};
    ::Label                                 *m_details{nullptr};
    wxTextCtrl                              *m_undo{nullptr};
    wxScrolledWindow                        *m_body{nullptr};

    void     on_sys_color_changed() override { NIALook::retheme(this); }
    void     reload();
    void     show_selected();
    int      selected() const;
    wxString outcome(const ProjectVersions::Version &v) const;
    wxString compared(size_t index) const;
};

// Keeps a copy of the open project as a version of it; returns the version (an empty id when none could be kept).
ProjectVersions::Version keep_project_version(const std::string &kind, const std::string &label);

// Keeps beside a version what the current plate is being sent with: its input fingerprint and canonical text, the
// engine build, the presets and the tool mapping, in "<version>.inputs.json".
void keep_print_inputs(const ProjectVersions::Version &version, const std::vector<int> &toolhead_map);

}} // namespace Slic3r::GUI
