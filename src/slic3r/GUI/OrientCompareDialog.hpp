#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <wx/bitmap.h>

#include "libslic3r/Orient.hpp"
#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/Utils/SetupCompare.hpp"

class Button;
class ComboBox;
class Label;
class StaticBox;
class wxScrolledWindow;
class wxStaticBitmap;

namespace Slic3r {
class TriangleMesh;
namespace GUI {

/// A picture of *mesh* turned by *rotation*, seen from the front and a little above, shaded, on a line for the bed:
/// what an orientation looks like. *size* is the picture's side in pixels.
wxBitmap orientation_picture(const TriangleMesh &mesh, const Matrix3d &rotation, int size, bool dark);

// Orientation and support comparison (NIA Phase 9 item 6): the selected object's orientations as auto-orient weighs
// them (the one it lies in now, then the best others), each with the supports chosen, sliced on a copy of the project
// and shown side by side with a picture, time, material and height; "Use this" turns the object (and sets its
// supports) as one Undo step. Nothing changes before that.
class OrientCompareDialog : public DPIDialog
{
public:
    explicit OrientCompareDialog(wxWindow *parent);
    ~OrientCompareDialog() override;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    struct Card
    {
        orientation::OrientCandidate candidate;
        Matrix3d                     rotation = Matrix3d::Identity();
        double                       height   = 0.; ///< mm, the object's height turned this way
        SetupCompare::Estimate       estimate;
        bool                         done = false, ran = false;
        int                          exit_code = 0;

        wxStaticBitmap *picture{nullptr};
        StaticBox      *chip_fast{nullptr}, *chip_light{nullptr}; ///< the first card is marked by its "Keep as it lies" button
        NIALook::Figure time, material, height_figure;
        ::Label        *state{nullptr};
        ::Button       *use{nullptr};
    };

    int                                 m_object{-1};   ///< the object compared, or -1
    int                                 m_plate{0};     ///< its plate, from 1 as the slicer counts
    std::vector<Card>                   m_cards;
    wxScrolledWindow                   *m_body{nullptr};
    NIALook::CardRow                   *m_row{nullptr};
    ::ComboBox                         *m_supports{nullptr};
    ::Button                           *m_compare{nullptr};
    ::Label                            *m_status{nullptr};
    std::shared_ptr<std::atomic<bool>>  m_alive;
    bool                                m_running{false};

    /// The support settings for the choice shown (empty for "as set now"), as key and value.
    std::vector<std::pair<std::string, std::string>> support_changes() const;
    void start();
    void show(size_t card);
    void show_best();
    /// Forgets the estimates (another supports choice was made): the cards ask for Compare again.
    void clear_results();
    void apply(size_t card);
    void draw_pictures();
};

}} // namespace Slic3r::GUI
