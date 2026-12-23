#pragma once

#include "wx/wxprec.h"
#include "wx/aui/auibar.h"

#include "SelectMachine.hpp"

#include <wx/control.h>
#include <wx/string.h>
#include <wx/gdicmn.h>
#include <wx/event.h>
#include <vector>
#include "slic3r/GUI/DeviceCore/DevDefs.h"

class wxFrame;
class wxMenuEvent;
class wxMenuItem;
class wxMouseCaptureLostEvent;
class wxMouseEvent;
class wxWindow;

class CenteredTitle : public wxControl
{
public:
    CenteredTitle(wxWindow* parent);
    void SetTitle(const wxString& title);
    void Rescale();

    wxSize DoGetBestSize() const override;

protected:
#ifdef __WXMSW__
    WXLRESULT MSWWindowProc(WXUINT nMsg, WXWPARAM wParam, WXLPARAM lParam) override;
#endif

private:
    wxString m_title;
};

// The row of text menus under the title bar: File, Edit, View, Color, Plan, Prints, Models, Tools, Help. Each opens its own menu.
class BBLMenuBar : public wxAuiToolBar
{
public:
    explicit BBLMenuBar(wxWindow* parent);
    void AddMenu(const wxString& title, wxMenu* menu);
    void Finish();
    void Rescale();

private:
    void OnMenuTool(wxAuiToolBarEvent& evt);
    void OnMenuClose(wxMenuEvent& evt);
    wxAuiToolBarItem* FindToolByCurrentPosition();

    struct Entry
    {
        int     id{0};
        wxMenu* menu{nullptr};
        wxString title;
    };
    std::vector<Entry> m_entries;
    int                m_skip_id{0};
    wxPoint            m_last_mouse_position{wxDefaultPosition};
};

// Save, undo, redo and calibration: at the left of the tab buttons.
class BBLQuickBar : public wxAuiToolBar
{
public:
    BBLQuickBar(wxWindow* parent, wxFrame* frame, wxMenu* calib_menu);
    void EnableUndoRedoItems(bool undo, bool redo, bool calib);
    void ShowCalibrationButton(bool show);
    void Rescale();

private:
    void OnSave(wxAuiToolBarEvent&);
    void OnUndo(wxAuiToolBarEvent&);
    void OnRedo(wxAuiToolBarEvent&);
    void OnCalib(wxAuiToolBarEvent&);

    wxFrame* m_frame;
    wxMenu*  m_calib_menu;
    bool     m_skip_popup_calib_menu{false};
    wxPoint  m_last_mouse_position{wxDefaultPosition};
};

class BBLTopbar : public wxAuiToolBar
{
public:
    BBLTopbar(wxWindow* pwin, wxFrame* parent);
    BBLTopbar(wxFrame* parent);
    void Init(wxFrame *parent);
    ~BBLTopbar();
    void UpdateToolbarWidth(int width);
    void Rescale();
    void OnIconize(wxAuiToolBarEvent& event);
    void OnFullScreen(wxAuiToolBarEvent& event);
    void OnCloseFrame(wxAuiToolBarEvent& event);
    void OnMouseLeftDClock(wxMouseEvent& mouse);
    void OnMouseLeftDown(wxMouseEvent& event);
    void OnMouseLeftUp(wxMouseEvent& event);
    void OnMouseMotion(wxMouseEvent& event);
    void OnMouseCaptureLost(wxMouseCaptureLostEvent& event);
    void OnMenuClose(wxMenuEvent& event);
    void OnModelStoreClicked(wxAuiToolBarEvent& event);

    wxAuiToolBarItem* FindToolByCurrentPosition();
	
    void SetFileMenu(wxMenu* file_menu);
    // The text menus, in order; call FinishMenus() once all are added.
    void AddMenu(const wxString& title, wxMenu* menu);
    void FinishMenus();
    BBLMenuBar* GetMenuBar() const { return m_menu_bar; }
    // The save, undo, redo and calibration tools, made as a child of *parent* (the tab buttons' row).
    wxWindow* CreateQuickBar(wxWindow* parent);
    void AddDropDownSubMenu(wxMenu* sub_menu, const wxString& title);
    void AddDropDownMenuItem(wxMenuItem* menu_item);
    wxMenu *GetTopMenu();
    wxMenu *GetCalibMenu();
    void SetTitle(wxString title);
    void SetMaximizedSize();
    void SetWindowSize();

    void EnableUndoRedoItems();
    void DisableUndoRedoItems();
    void EnableUndoRedo(bool undo, bool redo);

    void SaveNormalRect();

    void ShowCalibrationButton(bool show = true);

protected:
#ifdef __WXMSW__
    WXLRESULT MSWWindowProc(WXUINT nMsg, WXWPARAM wParam, WXLPARAM lParam) override;
#endif

private:
    wxFrame* m_frame;
    wxRect m_normalRect;
    wxPoint m_delta;
    wxPoint m_last_mouse_position{wxDefaultPosition};
    wxMenu m_top_menu;
    wxMenu* m_file_menu;
    wxMenu m_calib_menu;
    
    BBLMenuBar*       m_menu_bar { nullptr };
    BBLQuickBar*      m_quick_bar { nullptr };
    bool              m_calib_shown { true };
    bool              m_undo_enabled { true }, m_redo_enabled { true }, m_calib_enabled { true };
    CenteredTitle*    m_title_ctrl { nullptr };
    wxString          m_titleText;

    
    wxAuiToolBarItem* maximize_btn;


    wxBitmap maximize_bitmap;
    wxBitmap window_bitmap;

    int m_toolbar_h;
};
