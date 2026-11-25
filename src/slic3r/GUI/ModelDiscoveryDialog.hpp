#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/MyMiniFactory.hpp"

class Button;
class Label;
class TextInput;
class wxListCtrl;
class wxStaticBitmap;
class wxWindow;

namespace Slic3r { namespace GUI {

// Models from MyMiniFactory: a search, each result with its picture, designer and licence, its page, and its files.
// Browsing needs only the API key; a file is downloaded for a person signed in to their MyMiniFactory account and then
// goes through the normal import, with its designer and page kept in the project. Nothing is sliced or sent.
class ModelDiscoveryDialog : public DPIDialog
{
public:
    explicit ModelDiscoveryDialog(wxWindow *parent);
    ~ModelDiscoveryDialog() override;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    std::shared_ptr<std::atomic<bool>> m_alive;
    std::vector<MyMiniFactory::Item>   m_items;
    std::vector<MyMiniFactory::File>   m_files;
    std::string                        m_query;
    int                                m_page{1};
    long long                          m_files_of{0};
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
    void load_files_of(const MyMiniFactory::Item &item);
    bool sign_in();
    void import_selected();
    int  selected_item() const;
};

}} // namespace Slic3r::GUI
