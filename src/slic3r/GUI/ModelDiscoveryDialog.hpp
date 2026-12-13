#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/ModelSources.hpp"

class Button;
class ComboBox;
class Label;
class TextInput;
class wxListCtrl;
class wxScrolledWindow;
class wxStaticBitmap;
class wxWindow;

namespace Slic3r { namespace GUI {

// Models from the sources the app may search (ModelSources: MyMiniFactory, Wikimedia Commons, NASA, the Smithsonian): a
// search, each result with its picture, creator and licence, its page, and its files. A file is downloaded as the source
// allows (MyMiniFactory only for a person signed in) and then goes through the normal import, with its creator, page and
// licence kept in the project. Nothing is sliced or sent.
class ModelDiscoveryDialog : public DPIDialog
{
public:
    explicit ModelDiscoveryDialog(wxWindow *parent);
    ~ModelDiscoveryDialog() override;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    std::shared_ptr<std::atomic<bool>>                     m_alive;
    std::vector<std::shared_ptr<ModelSources::Source>>     m_sources;
    std::shared_ptr<ModelSources::Source>                  m_source;
    std::vector<ModelSources::Item>                        m_items;
    std::vector<ModelSources::File>                        m_files;
    std::string                                            m_query;
    int                                                    m_page{1};
    std::string                                            m_files_of;
    bool                                                   m_downloading{false};
    wxScrolledWindow                                      *m_body{nullptr};
    ::ComboBox                                            *m_source_choice{nullptr};
    ::Label                                               *m_rules{nullptr};
    ::TextInput                       *m_search{nullptr};
    ::Button                          *m_go{nullptr};
    ::Button                          *m_more{nullptr};
    ::Label                           *m_status{nullptr};
    wxListCtrl                        *m_list{nullptr};
    wxStaticBitmap                    *m_picture{nullptr};
    ::Label                           *m_details{nullptr};
    ::Button                          *m_page_button{nullptr};
    wxListCtrl                        *m_file_list{nullptr};
    ::Button                          *m_sign_in{nullptr};
    ::Button                          *m_import{nullptr};

    void run_search(int page);
    void show_selected();
    void load_files_of(const ModelSources::Item &item);
    void choose_source(int index);
    void status(const wxString &text);
    bool sign_in();
    void import_selected();
    // The checks before a download and the download itself, once the file has its address.
    void start_download(const ModelSources::Item &it, const ModelSources::File &file);
    int  selected_item() const;
};

}} // namespace Slic3r::GUI
