#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <wx/string.h>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/PrintGoalDialog.hpp"
#include "slic3r/Utils/SetupCompare.hpp"

class Button;
class Label;
class SpinInput;
class StaticBox;
class TextInput;
class wxScrolledWindow;
class wxWindow;

namespace Slic3r { namespace GUI {

// Print-time trade-offs (NIA Phase 9 item 5), opened from the print goals window: the plate sliced on a copy as it is
// and with each goal's changes, a card each with time, material and cost, the cost counting filament, the printer's own
// time cost and electricity (a power figure kept per printer and a price per kilowatt-hour kept for the app). A goal
// chosen here goes back to the print goals window, which applies it; this window changes nothing in the project.
class PrintTradeoffDialog : public DPIDialog
{
public:
    struct Variant
    {
        std::string                          id;   ///< the goal's id in the print goals window; empty for "as it is"
        wxString                             name;
        std::vector<PrintGoalDialog::Change> changes;
    };
    PrintTradeoffDialog(wxWindow *parent, std::vector<Variant> variants);
    ~PrintTradeoffDialog() override;

    /// After ShowModal() returned wxID_OK: the id of the goal chosen.
    const std::string &chosen() const { return m_chosen; }

    /// Where the power figure and the price are kept in the app's configuration.
    static constexpr const char *power_section = "nia_printer_power";
    static constexpr const char *price_key     = "nia_electricity_price";

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { NIALook::retheme(this); }

private:
    // The pieces of a goal's card that change.
    struct Card
    {
        StaticBox      *chip_fast{nullptr}, *chip_cheap{nullptr}, *chip_light{nullptr};
        NIALook::Figure time, material, cost;
        ::Button       *use{nullptr};
    };

    std::vector<Variant>                m_variants;
    std::vector<SetupCompare::Estimate> m_estimates;
    std::vector<bool>                   m_done;
    std::vector<Card>                   m_cards;
    std::string                         m_printer;
    std::string                         m_chosen;
    wxScrolledWindow                   *m_body{nullptr};
    ::SpinInput                        *m_watts{nullptr};
    ::TextInput                        *m_price{nullptr};
    ::Button                           *m_compare{nullptr};
    ::Label                            *m_status{nullptr};
    NIALook::CardRow                   *m_row{nullptr};
    std::shared_ptr<std::atomic<bool>>  m_alive;
    bool                                m_running{false};

    void   start();
    void   keep_power();
    double price() const;
    void   show_costs();
};

}} // namespace Slic3r::GUI
