#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/Meshy.hpp"

class Button;
class Label;
class ProgressBar;
class RadioGroup;
class SpinInput;
class wxBoxSizer;
class wxSimplebook;
class wxTextCtrl;
class wxWindow;

namespace Slic3r { namespace GUI {

// A model made from a description by Meshy, with the user's own Meshy key. Three steps: describe; review exactly what will
// be sent, to whom, and what it costs (nothing is sent before Generate); then wait, with a stop. The STL is downloaded at
// once, imported like any other file, scaled to the size asked for, and said to be generated, its dimensions not verified.
// A task Meshy has taken is remembered until its model is fetched, so a closed window or a crash never makes it be paid twice.
class MeshyDialog : public DPIDialog
{
public:
    explicit MeshyDialog(wxWindow *parent);
    ~MeshyDialog() override;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { apply_theme(); }

private:
    enum Page { Describe = 0, Review = 1, Wait = 2, History = 3, Imported = 4 };

    std::shared_ptr<std::atomic<bool>> m_alive;
    std::shared_ptr<std::atomic<bool>> m_stop;
    Meshy::Request                     m_request;
    std::vector<Meshy::Picture>        m_pictures; // chosen on the describe page
    Meshy::Task                        m_task;
    int                                m_size_mm{80};
    bool                               m_running{false};
    bool                               m_fitted{false};   // the size has been capped once the window was shown
    bool                               m_asking{false};   // the stop question is open
    std::string                        m_held_path;       // a model that finished while the question was open
    wxString                           m_held_failure;    // a failure that came while the question was open

    wxSimplebook *m_book{nullptr};
    // The cards that are shown or hidden as a whole, and the one the review page's pictures sit on.
    wxWindow     *m_pending_card{nullptr};
    wxWindow     *m_prompt_card{nullptr};
    wxWindow     *m_review_card{nullptr};
    // Describe
    ::Label      *m_pending{nullptr};
    ::Button     *m_fetch{nullptr};
    ::Button     *m_forget{nullptr};
    RadioGroup   *m_source{nullptr};
    wxWindow     *m_pictures_panel{nullptr};
    ::Button     *m_add_pictures{nullptr};
    ::Button     *m_clear_pictures{nullptr};
    ::Label      *m_pictures_list{nullptr};
    ::Label      *m_prompt_title{nullptr};
    wxBoxSizer   *m_thumbs{nullptr};
    wxTextCtrl   *m_prompt{nullptr};
    ::Label      *m_count{nullptr};
    RadioGroup   *m_detail{nullptr};
    RadioGroup   *m_colours{nullptr};
    SpinInput    *m_size{nullptr};
    ::Label      *m_key_note{nullptr};
    ::Button     *m_setup{nullptr};
    ::Label      *m_describe_error{nullptr};
    ::Button     *m_review{nullptr};
    // Review
    ::Label      *m_summary{nullptr};
    ::Label      *m_balance{nullptr};
    wxTextCtrl   *m_body{nullptr};
    ::Button     *m_back{nullptr};
    ::Button     *m_generate{nullptr};
    // Wait
    ::Label      *m_phase{nullptr};
    ProgressBar  *m_bar{nullptr};
    ::Label      *m_wait_note{nullptr};
    ::Button     *m_stop_button{nullptr};
    ::Button     *m_again{nullptr};
    ::Button     *m_close{nullptr};
    // History: the models fetched earlier, each loaded again from its file without a new request
    ::Button     *m_history_button{nullptr};
    ::Label      *m_history_note{nullptr};
    wxWindow     *m_history_rows{nullptr};
    int           m_text_width{0};
    // Imported: the last step, offering AI auto-paint on the new object (a shape-only model)
    ::Label      *m_imported_note{nullptr};
    ::Button     *m_autopaint{nullptr};
    size_t        m_imported_id{0}; // the new object's ObjectID: found again by it, never by its place in the list
    std::string   m_imported_hint;

    void show_describe();
    void show_history();
    void load_entry(const Meshy::HistoryEntry &entry);
    void delete_entry(const Meshy::HistoryEntry &entry);
    static std::string history_dir(); // the data folder's nia/meshy, where the models are downloaded
    // Imports a downloaded model: the normal import, scaled to size_mm (none when 0), named for what was asked, said to be
    // generated. forget_task: the remembered pending task is this one and is fetched now.
    // Returns the new object's index, or -1 when nothing was imported. Runs on the main thread, the dialog still open.
    static int  import_model(const std::string &path, const std::string &asked, const std::string &id, const std::string &model,
                             int credits, int size_mm, bool forget_task);
    // The last step after an import: a model with its colours is painted already and the window closes; a shape-only
    // model is offered to AI auto-paint, with `hint` (the description it was made from) in its description box.
    void        show_imported(int object_idx, bool coloured, const std::string &hint);
    void show_review();
    void generate();
    void follow(const std::string &id); // waits for a task Meshy has, then fetches its model
    void on_task(const Meshy::Task &task);
    void on_failed(const wxString &why);
    void on_stop();
    void finish(const std::string &path);
    void update_count();
    void update_key_note();
    void relayout();
    void apply_theme(); // the window's colours, and those of the Orca widgets the look does not reach
    void say(::Label *label, const wxString &text);
    void fit_lines(::Label *label); // minimum height of its wrapped lines // set and wrap at the dialog's text width
    void show_page(Page p);
    void fit_to_screen();
    void size_book();
    void keep_on_screen();

    // The task Meshy has taken and NIA has not fetched yet, kept in the app config.
    static std::string pending_id();
    static bool        pending(); // a task number, or a request whose number never arrived
    static void        remember_sent(const std::string &prompt, int size_mm, Meshy::Kind kind, bool colours);
    static std::string pictures_label(const std::vector<Meshy::Picture> &pictures);
    void               show_source();
    void               add_pictures();
    void               show_thumbnails();
    static void        remember_id(const std::string &id);
    static void        forget();
    static int         pending_size();
    void               look_for_task();
};

}} // namespace Slic3r::GUI
