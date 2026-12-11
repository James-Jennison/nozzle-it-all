#pragma once

#include <string>
#include <vector>

// The Care view's records: printer maintenance as the printer's maker publishes it and as the user schedules it, what
// was done and when, and what is due. Manufacturer guidance, the user's own schedules and figures worked out from the
// printer's own history are kept apart and labelled. Nothing here ever blocks printing: an overdue item is only said.
// No wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace PrinterCare {

enum class Source { Maker, Yours };

/// The longest schedule, in days or in print hours, that the app writes or reads back.
constexpr int kEveryMax = 3650;

struct Item
{
    std::string id;           ///< a maker item's fixed id, or "yours-<n>"
    std::string name;         ///< what is looked after, e.g. "Linear shafts and bearings"
    std::string action;       ///< what is done, e.g. "Clean and lubricate"
    std::string note;         ///< the maker's warning, if any
    Source      source = Source::Yours;
    int         every_days  = 0; ///< calendar interval; 0 for none
    int         every_hours = 0; ///< print hours, from the printer's own history; 0 for none (the user's only)
    std::string interval_text;   ///< the maker's words for the interval, e.g. "Every 4 to 6 months"
    std::string source_title;    ///< where the maker says it
    std::string source_url;
    std::string source_read;     ///< when it was read, "YYYY-MM-DD"
};

struct Done
{
    std::string item_id;
    long long   when    = 0;  ///< Unix seconds
    long long   print_s = -1; ///< the printer's total print time at that moment, seconds; -1 when not known
    std::string note;
};

/// One printer's record: the user's own items and everything marked done, oldest first.
struct Record
{
    std::vector<Item> yours;
    std::vector<Done> done;
    long long         total_s  = -1; ///< the printer's total print time, seconds, when last read on the Care side; -1 never
    long long         total_at = 0;  ///< when it was read, Unix seconds

    /// Reads *path*; a missing file gives an empty record. A file that cannot be opened or read, is larger than this
    /// app writes, is not a record or holds more entries than this app writes gives an empty record and sets *damaged*.
    static Record load(const std::string &path, bool *damaged = nullptr);
    /// Moves a damaged record at *path* aside, to the first free "<path>.damaged-<now>", "-2", ... "-100", never over
    /// an earlier one, so writing a new one never loses it. Returns the new name, or an empty string when it could not
    /// be moved (the record is then left where it is).
    static std::string set_aside(const std::string &path, long long now);
    /// Writes *path* whole, through a file beside it; false when it could not.
    bool save(const std::string &path) const;
    /// The latest time *item_id* was marked done; nullptr when never.
    const Done *last_done(const std::string &item_id) const;
    /// Adds a schedule of the user's own and returns its id; an empty string (nothing added) when no id is left.
    std::string add_yours(Item item);
    /// Removes a schedule of the user's own and everything marked done for it.
    bool remove_yours(const std::string &id);
};

/// The maker's items for a printer model ("Snapmaker U1", "Elegoo Centauri Carbon" and its COSMOS variants, as the
/// printer presets name them); empty for a model whose maker publishes no schedule known to this app.
std::vector<Item> maker_items(const std::string &printer_model);
/// When the maker says calibration should be run again, one sentence each; empty when not known.
std::vector<std::string> maker_calibration_notes(const std::string &printer_model);

/// In order of how much a state asks for attention: status() and worst() take the larger.
enum class State { NotRecorded, NoSchedule, Ok, DueSoon, Overdue };
static_assert(State::Ok < State::DueSoon && State::DueSoon < State::Overdue, "status() and worst() take the larger state");

struct Status
{
    State     state = State::NotRecorded;
    long long seconds_left = 0;   ///< calendar: until due (negative: overdue by); 0 without a calendar interval
    double    hours_since  = -1.; ///< print hours since it was done, from the printer's own history; -1 when not known
    bool      hours_went_back = false; ///< the printer's total now is less than when it was done (its history was cleared or it is another printer)
    bool      by_hours     = false; ///< the state comes from print hours (the user's schedule) rather than the calendar
};

/// Where *item* stands, from the last time it was marked done, the time now (Unix seconds) and the printer's total
/// print time now (seconds; -1 when not known). Due soon: in the last tenth of its interval, and at least the last
/// three days of a calendar interval.
Status status(const Item &item, const Done *last, long long now, long long print_total_s);

/// The worst state among *items*, the reminder the send window shows; Ok when nothing is due soon or overdue.
/// An item never marked done is never a reminder: when it was last done is not known.
State worst(const std::vector<Item> &items, const Record &record, long long now, long long print_total_s);

/// The record's file in *data_dir* for the printer at *printer_key* (U1Jobs::printer_key()).
std::string record_path(const std::string &data_dir, const std::string &printer_key);

/// How long a printer total read on the Care side counts for the send window's print-hour reminders: older, those
/// schedules are not counted there (the Care side reads the total afresh).
constexpr long long kTotalFreshS = 7 * 86400;

/// The printer total the send window may use from *record* at *now*: the one last read on the Care side when it is at
/// most kTotalFreshS old, else -1.
long long fresh_total(const Record &record, long long now);

}} // namespace Slic3r::PrinterCare
