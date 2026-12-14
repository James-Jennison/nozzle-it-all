#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <wx/image.h>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

class CheckBox;
class Label;
class TextInput;
class ComboBox;
class wxScrolledWindow;
class wxTextCtrl;
class wxBoxSizer;
class wxWrapSizer;

namespace Slic3r { namespace GUI {

/// One still from the printer's camera (Moonraker's first enabled camera), as the bytes it sent; empty when none. Two
/// read requests; for a worker thread. *alive* turned false cancels it.
std::string printer_camera_still(const std::string &host, const std::shared_ptr<std::atomic<bool>> &alive);
/// First-layer photo (NIA Phase 9 item 8): a still from the job's printer kept with the job as
/// "first-layer-<time>.jpg". For a worker thread; true when it was kept. Nothing is sent anywhere.
bool keep_first_layer_photo(const U1Jobs::Job &job, const std::shared_ptr<std::atomic<bool>> &alive);

// The print notebook (NIA Phase 9 item 7): what was learned from each print, kept with the print. A job's notes, tags
// and photos are written in its record (U1JobJournal), so the companion app shows the notes and tags and knows the
// photos exist; the photos stay on this computer, under U1Jobs::photos_dir().

/// One job's notes, tags and photos. Saved as one change of the record; Cancel and the close box keep it as it was.
class PrintNotesDialog : public DPIDialog
{
public:
    PrintNotesDialog(wxWindow *parent, const U1Jobs::Job &job);
    ~PrintNotesDialog() override;
    /// True once the notebook was saved.
    bool saved() const { return m_saved; }

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    struct Photo
    {
        std::string name;  ///< the file name once kept; empty for one added in this window and not saved yet
        wxImage     image; ///< as shown and, for a new one, as it is written
    };
    U1Jobs::Job                       m_job;
    std::vector<std::pair<std::string, ::CheckBox *>> m_tag_checks; ///< the common tags
    ::TextInput                      *m_other_tags{nullptr};
    wxTextCtrl                       *m_notes{nullptr};
    wxWrapSizer                      *m_photo_row{nullptr};
    wxWindow                         *m_photo_parent{nullptr};
    ::Label                          *m_photo_status{nullptr};
    ::Label                          *m_observation{nullptr};
    wxScrolledWindow                 *m_body{nullptr};
    std::vector<Photo>                m_photos;
    std::shared_ptr<std::atomic<bool>> m_alive;
    bool                              m_saved{false};
    bool                              m_fetching{false};

    void show_photos();
    void add_image(wxImage image);
    void add_from_file();
    void add_from_camera();
    bool save();
    void review_first_layer(const std::string &photo);
};

/// Every job's notebook across printers: search, filters, and from each print its notes, the project version it was
/// sent from, and Print again.
class PrintNotebookDialog : public DPIDialog
{
public:
    explicit PrintNotebookDialog(wxWindow *parent);

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    std::vector<U1Jobs::Job> m_jobs;
    /// Read once per reload(), not at every keystroke: each job's first photo, and the version it was sent from.
    std::map<std::string, wxImage>                         m_thumbs;
    std::map<std::string, std::pair<std::string, std::string>> m_versions; ///< job id -> (copy's path, version's date)
    ::TextInput             *m_search{nullptr};
    ::ComboBox              *m_printer{nullptr}, *m_filament{nullptr}, *m_tag{nullptr};
    std::vector<std::string> m_printers, m_filaments, m_tags; ///< the filters' choices after "All"
    ::Label                 *m_count{nullptr};
    wxScrolledWindow        *m_body{nullptr};
    wxBoxSizer              *m_rows{nullptr};

    void reload();
    void fill_filters();
    void show_rows();
};

}} // namespace Slic3r::GUI
