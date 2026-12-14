#pragma once

#include <array>
#include <functional>
#include <string>
#include <vector>

#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/panel.h>

#include "libslic3r/SwatchCard.hpp"
#include "slic3r/GUI/GUI_Utils.hpp"

class Button;
class CheckBox;
class ComboBox;
class Label;
class TextInput;
class wxScrolledWindow;

namespace Slic3r { namespace GUI {

// Colour-kit swatch cards (NIA): one window makes a card of flat tiles from the project's filaments (each alone and
// mixed with the others, each tile on its own mixed filament) and adds it to the plate; the other reads a photo of the
// printed card and fits the kit's optics, saved as the user's own kit (FilamentKit.hpp) so NIA predicts its mixes.

class SwatchCardDialog : public DPIDialog
{
public:
    explicit SwatchCardDialog(wxWindow *parent);

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    struct Physical
    {
        size_t      config_index = 0; ///< 0-based in the project's filament list
        std::string name, hex;
    };
    std::vector<Physical>   m_physical;
    std::vector<::CheckBox *> m_checks;
    ::TextInput            *m_name{nullptr};
    ::Label                *m_summary{nullptr};
    ::Label                *m_outcome{nullptr};
    ::Button               *m_add{nullptr};
    wxScrolledWindow       *m_body{nullptr};
    bool                    m_sublayer{false};

    struct Plan
    {
        std::vector<SwatchTile> tiles;        ///< the tiles that fit, most useful first
        size_t                  new_mixes = 0; ///< mixed filaments they add to the project
        bool                    cut       = false; ///< tiles were left out for want of room
    };
    std::vector<size_t> chosen() const;
    Plan                plan(const std::vector<size_t> &pick) const;
    void                update_summary();
    void                add_card();
    void                show_outcome(const wxString &s, bool good);
};

/// The photo of a card, scaled to fit, with the tiles' sampling circles drawn over it; reports clicks in image pixels.
class SwatchPhotoPanel : public wxPanel
{
public:
    SwatchPhotoPanel(wxWindow *parent, const wxSize &size);
    void set_image(const wxImage &image);
    void set_marks(const std::vector<std::array<double, 2>> &centres, double radius, const std::vector<std::array<double, 2>> &clicks);
    bool has_image() const { return m_image.IsOk(); }
    std::function<void(double, double)> on_click;

private:
    wxImage                            m_image;
    wxBitmap                           m_scaled;
    double                             m_scale{1.};
    wxPoint                            m_origin;
    std::vector<std::array<double, 2>> m_centres, m_clicks;
    double                             m_radius{0.};

    void rescale();
    void on_paint(wxPaintEvent &evt);
};

class SwatchPhotoDialog : public DPIDialog
{
public:
    explicit SwatchPhotoDialog(wxWindow *parent);

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    std::vector<SwatchCard>            m_cards;
    ::ComboBox                        *m_card_choice{nullptr};
    SwatchPhotoPanel                  *m_photo{nullptr};
    ::Label                           *m_step{nullptr};
    ::Label                           *m_result{nullptr};
    ::TextInput                       *m_name{nullptr};
    ::Button                          *m_open{nullptr}, *m_restart{nullptr}, *m_fit_button{nullptr}, *m_save{nullptr};
    wxScrolledWindow                  *m_body{nullptr};
    wxImage                            m_image;
    std::vector<std::array<double, 2>> m_clicks; ///< tile 1, the row's last tile, then (optional) a white paper
    std::vector<std::string>           m_measured;
    SwatchFit                          m_fit;

    const SwatchCard *card() const;
    void open_photo();
    void clicked(double x, double y);
    void update_step();
    void fit();
    void save();
};

}} // namespace Slic3r::GUI
