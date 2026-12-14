#pragma once

#include <utility>
#include <vector>

#include <wx/colour.h>
#include <wx/image.h>
#include <wx/event.h>
#include <wx/scrolwin.h>
#include <wx/string.h>

class Button;
class CheckBox;
class Label;
class StaticBox;
class wxBoxSizer;
class wxTextCtrl;
class wxWindow;

namespace Slic3r { namespace GUI {

// The shared look of NIA's own windows (docs/nia-look.md): text by role, cards that group what belongs together,
// figures shown large, and a row of cards for side-by-side comparisons. Built on Orca's Label and StaticBox and the NIA
// colours (NIATheme.hpp), spaced on the design tokens' 4 px base. Every piece is tagged with its role, so retheme()
// recolours a window after a theme change.
namespace NIALook {

/// Spacing in DIP, from the design tokens (4 px base, 8 px rhythm).
constexpr int kSmall   = 4;
constexpr int kGap     = 8;
constexpr int kPad     = 16;  ///< inside a card, and around a window's content
constexpr int kSection = 24;  ///< between groups
constexpr int kRadius  = 12;  ///< card corners

enum class Role {
    Title,       ///< one per window at most: what it is for
    Heading,     ///< a card's or a section's name
    Body,        ///< ordinary text
    Note,        ///< secondary text: how something works, where it goes, what is not counted
    FigureLabel, ///< the name above a figure
    Figure,      ///< a key figure, large: a time, a weight, a cost
    Good,        ///< a better result: shorter, cheaper
    Warn,        ///< a worse result or a caution
    Danger       ///< a failure or a missing service
};

/// A text in its role's font and colour. With *wrap* > 0 (DIP) it wraps at that width and keeps it.
::Label *text(wxWindow *parent, const wxString &s, Role role, int wrap = -1);
/// Changes a text's role (its font and colour), e.g. a figure's line from Good to Warn.
void set_role(::Label *label, Role role);

/// A card: a raised, rounded surface with a hairline edge. Add its content to body(card).
StaticBox *card(wxWindow *parent);
/// The card's content sizer (vertical, padded).
wxBoxSizer *body(StaticBox *card);
/// A card with a heading, its content sizer returned in *content*.
StaticBox *card(wxWindow *parent, const wxString &heading, wxBoxSizer *&content);

/// A small pill on a card: "Fastest", "Cheapest". Hidden until shown.
StaticBox *chip(wxWindow *parent, const wxString &s);
/// The height a chip takes, measured from its text, for a row that keeps its place with its chips hidden.
int chip_height(wxWindow *parent);

/// A button (Orca's Button). A primary one is confirm-styled; a regular one has the window's tone and a visible edge, so
/// it shows on a card too (NIA's dark button colour is the card's).
::Button *button(wxWindow *parent, const wxString &label, bool primary = false);

/// A key figure: its name, the figure large, and an optional line under it.
struct Figure
{
    ::Label *name{nullptr};
    ::Label *value{nullptr};
    ::Label *line{nullptr};
};
Figure figure(wxWindow *parent, wxBoxSizer *into, const wxString &name);

/// Side-by-side cards that scroll sideways when they do not fit: one card per thing compared.
class CardRow : public wxScrolledWindow
{
public:
    explicit CardRow(wxWindow *parent);
    /// A new card at the end, *width* DIP wide, with its content sizer in *content*.
    StaticBox *add(int width, wxBoxSizer *&content);
    void       clear();
    /// After the cards' content changed: lays them out and asks for the height they need.
    void       refit();

private:
    wxBoxSizer *m_row{nullptr};
    int         m_wheel{0}; ///< wheel rotation not yet turned into whole lines

    /// An up-and-down wheel over the cards scrolls the nearest window around the row that can scroll up and down: the row only scrolls sideways, and wxGTK
    /// reports a wheel over it as handled even though it moves nothing, so without this the cards trap the wheel.
    void on_wheel(wxMouseEvent &evt);
};

/// A window's content area: it scrolls up and down when the window is held to the screen's height, so the bottom row of
/// buttons stays in view. Put everything but DialogButtons in it.
wxScrolledWindow *scroll_body(wxWindow *window);
/// Fits *window* to its content, held to 90 % of the screen; past that *body* scrolls. Call after content changes.
void fit_window(wxWindow *window, wxScrolledWindow *body);
/// A list of checkboxes, each with its text, in a scrolling area as tall as its rows up to *visible* rows. With
/// *swatches* (one per item; an invalid colour gives none), each row shows its colour as a small square before the text.
wxScrolledWindow *check_list(wxWindow *parent, const std::vector<std::pair<wxString, bool>> &items, std::vector<::CheckBox *> &checks,
                             size_t visible = 6, const std::vector<wxColour> &swatches = {});

/// A window's own colours: its background, and every tagged piece in it. Call last in a constructor (after
/// UpdateDlgDarkUI) and from on_sys_color_changed().
void retheme(wxWindow *root);
/// A multi-line text box (what is sent, an answer) in the raised colours, tagged for retheme().
void text_box(wxTextCtrl *box);

/// Turns *image* upright for an EXIF orientation 1 to 8 (Slic3r::jpeg_exif_orientation); wxWidgets reads no EXIF.
void make_upright(wxImage &image, int orientation);
/// Loads a photo file and turns it upright by its EXIF orientation, as a phone means it to be seen. False when the file
/// cannot be read as a picture.
bool load_photo_upright(wxImage &image, const wxString &path);

} // namespace NIALook
}} // namespace Slic3r::GUI
