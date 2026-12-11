#include "PrinterCare.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include "slic3r/GUI/I18N.hpp"

namespace Slic3r { namespace PrinterCare {

using nlohmann::json;
namespace fs = boost::filesystem;

namespace {

constexpr long long kDay      = 86400;
constexpr size_t    kFileMax  = size_t(4) << 20; // a record larger than this is not one this app wrote
constexpr size_t    kYoursMax = 500;             // nor one with more of the user's schedules
constexpr size_t    kDoneMax  = 50000;           // or more done entries (one a day for over a century)
constexpr int       kMonth    = 30;
constexpr int       kQuarter  = 91;

bool is_u1(const std::string &model) { return model == "Snapmaker U1"; }

// "Elegoo Centauri Carbon" and any of its variants named "Elegoo Centauri Carbon (...)", as "(COSMOS)" and
// "(COSMOS AFC)": the same printer with another feeder; not the Centauri Carbon 2, a different printer.
bool is_centauri_carbon(const std::string &model)
{
    const std::string base = "Elegoo Centauri Carbon";
    if (!boost::starts_with(model, base))
        return false;
    const std::string rest = model.substr(base.size());
    return rest.empty() || boost::starts_with(rest, " (");
}

Item maker(std::string id, std::string name, std::string action, std::string note, int every_days, std::string interval_text,
           std::string title, std::string url)
{
    Item item;
    item.id            = std::move(id);
    item.name          = std::move(name);
    item.action        = std::move(action);
    item.note          = std::move(note);
    item.source        = Source::Maker;
    item.every_days    = every_days;
    item.interval_text = std::move(interval_text);
    item.source_title  = std::move(title);
    item.source_url    = std::move(url);
    item.source_read   = "2026-12-10";
    return item;
}

} // namespace

std::vector<Item> maker_items(const std::string &printer_model)
{
    // The makers' own published schedules, read on the date in each item; intervals are the makers' (calendar, not
    // print hours). A range ("every 4 to 6 months") is due at its start.
    if (is_u1(printer_model)) {
        const std::string title = "Snapmaker Wiki: U1 core components maintenance guide";
        const std::string url   = "https://wiki.snapmaker.com/en/snapmaker_u1/troubleshooting/Core_Components_Maintenance_Guide";
        return {
            maker("u1-linear-shafts", _u8L("Linear shafts and bearings"), _u8L("Clean and lubricate (light white lithium grease, NLGI 2 to 3)"),
                  _u8L("No penetrating lubricants such as WD-40. Keep grease off the timing belts."), kMonth, _u8L("Monthly"), title, url),
            maker("u1-carbon-rods", _u8L("X carbon rods"), _u8L("Clean with a lint-free cloth and isopropanol or ethanol"),
                  _u8L("Never grease the X carbon rods: it wears them much faster."), kMonth, _u8L("Monthly"), title, url),
            maker("u1-timing-belts", _u8L("Timing belts"), _u8L("Check the tension and wipe the teeth clean"), std::string(), kMonth,
                  _u8L("Monthly"), title, url),
            maker("u1-lead-screws", _u8L("Lead screws and nuts"), _u8L("Clean and lubricate (light white lithium grease)"),
                  _u8L("Keep grease off the timing belts."), kQuarter, _u8L("Quarterly"), title, url),
            maker("u1-steel-pins", _u8L("Steel pins and balls"), _u8L("Clean and lubricate (light white lithium grease)"), std::string(),
                  kQuarter, _u8L("Quarterly"), title, url),
            maker("u1-pogo-pins", _u8L("Pogo pins"), _u8L("Wipe with a lint-free cloth and a little alcohol"),
                  _u8L("Do not scrape the pins with anything hard."), 4 * kMonth, _u8L("Every 4 to 6 months"), title, url),
        };
    }
    if (is_centauri_carbon(printer_model)) {
        return {maker("cc-shafts-screws", _u8L("Shafts and Z lead screws"),
                      _u8L("Clean and grease the X, Y and Z shafts and the Z lead screws; clean the Z linear bearing holes"), std::string(),
                      3 * kMonth + 1, _u8L("Every 3 months"), "ELEGOO Wiki: Centauri Carbon, Routine Maintenance",
                      "https://wiki.elegoo.com/en/Centauri-carbon/routine-maintenance")};
    }
    return {};
}

std::vector<std::string> maker_calibration_notes(const std::string &printer_model)
{
    if (is_u1(printer_model))
        return {_u8L("Snapmaker: run the XYZ offset calibration after a hotend or toolhead is replaced or swapped, after a hotend is "
                     "bumped or a filament lump is cleared from it, and when colours print out of line.")};
    return {};
}

Status status(const Item &item, const Done *last, long long now, long long print_total_s)
{
    Status s;
    if (last != nullptr && last->print_s >= 0 && print_total_s >= last->print_s)
        s.hours_since = double(print_total_s - last->print_s) / 3600.;
    s.hours_went_back = last != nullptr && last->print_s >= 0 && print_total_s >= 0 && print_total_s < last->print_s;
    if (item.every_days <= 0 && item.every_hours <= 0) {
        s.state = State::NoSchedule;
        return s;
    }
    if (last == nullptr) {
        s.state = State::NotRecorded;
        return s;
    }
    State cal = State::Ok, hrs = State::Ok;
    if (item.every_days > 0) {
        const long long interval = (long long) item.every_days * kDay;
        s.seconds_left           = last->when + interval - now;
        const long long soon     = std::max(interval / 10, 3 * kDay);
        cal = s.seconds_left <= 0 ? State::Overdue : s.seconds_left <= soon ? State::DueSoon : State::Ok;
    }
    if (item.every_hours > 0 && s.hours_since >= 0.) {
        const double left = double(item.every_hours) - s.hours_since;
        hrs = left <= 0. ? State::Overdue : left <= double(item.every_hours) / 10. ? State::DueSoon : State::Ok;
    }
    s.state    = std::max(cal, hrs);
    s.by_hours = hrs > cal;
    return s;
}

State worst(const std::vector<Item> &items, const Record &record, long long now, long long print_total_s)
{
    State w = State::Ok;
    for (const Item &item : items) {
        const State st = status(item, record.last_done(item.id), now, print_total_s).state;
        if (st == State::DueSoon || st == State::Overdue)
            w = std::max(w, st);
    }
    return w;
}

const Done *Record::last_done(const std::string &item_id) const
{
    const Done *best = nullptr;
    for (const Done &d : done)
        if (d.item_id == item_id && (best == nullptr || d.when >= best->when))
            best = &d;
    return best;
}

std::string Record::add_yours(Item item)
{
    int n = 1;
    for (const Item &y : yours)
        if (boost::starts_with(y.id, "yours-"))
            n = std::max(n, std::atoi(y.id.c_str() + 6) + 1);
    if (n > 999999999) // load() reads ids up to nine digits
        return std::string();
    item.id     = "yours-" + std::to_string(n);
    item.source = Source::Yours;
    yours.push_back(std::move(item));
    return yours.back().id;
}

bool Record::remove_yours(const std::string &id)
{
    const auto it = std::find_if(yours.begin(), yours.end(), [&](const Item &i) { return i.id == id; });
    if (it == yours.end())
        return false;
    yours.erase(it);
    done.erase(std::remove_if(done.begin(), done.end(), [&](const Done &d) { return d.item_id == id; }), done.end());
    return true;
}

Record Record::load(const std::string &path, bool *damaged)
{
    Record r;
    if (damaged != nullptr)
        *damaged = false;
    auto bad = [&]() {
        if (damaged != nullptr)
            *damaged = true;
        return Record();
    };
    boost::system::error_code ec;
    const fs::file_status st = fs::status(fs::path(path), ec);
    if (st.type() == fs::file_not_found)
        return r;
    if (ec || !fs::is_regular_file(st))
        return bad();
    const boost::uintmax_t size = fs::file_size(fs::path(path), ec);
    if (ec || size > kFileMax) // the size is checked before anything is read
        return bad();
    std::string text;
    {
        boost::nowide::ifstream in(path, std::ios::binary);
        if (!in.is_open())
            return bad();
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        if (in.bad() || text.size() > kFileMax)
            return bad();
    }
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object())
        return bad();
    // Everything is checked to be as this app writes it; anything else makes the whole record damaged, so nothing
    // in it is used half-read.
    auto is_str = [](const json &o, const char *k) { return o.contains(k) && o[k].is_string(); };
    auto is_int = [](const json &o, const char *k) { return o.contains(k) && o[k].is_number_integer(); };
    auto opt_str = [&](const json &o, const char *k) { return !o.contains(k) || o[k].is_string(); };
    if ((j.contains("yours") && !j["yours"].is_array()) || (j.contains("done") && !j["done"].is_array()))
        return bad();
    const json yours = j.contains("yours") ? j["yours"] : json::array();
    const json done  = j.contains("done") ? j["done"] : json::array();
    if (yours.size() > kYoursMax || done.size() > kDoneMax)
        return bad();
    std::set<std::string> ids;
    for (const json &o : yours) {
        if (!o.is_object() || !is_str(o, "id") || !is_str(o, "name") || !opt_str(o, "action") || !opt_str(o, "note"))
            return bad();
        Item item;
        item.id     = o["id"].get<std::string>();
        item.name   = o["name"].get<std::string>();
        item.action = o.value("action", std::string());
        item.note   = o.value("note", std::string());
        item.source = Source::Yours;
        const long long days  = is_int(o, "every_days") ? o["every_days"].get<long long>() : (o.contains("every_days") ? -1 : 0);
        const long long hours = is_int(o, "every_hours") ? o["every_hours"].get<long long>() : (o.contains("every_hours") ? -1 : 0);
        // A whole number of days or print hours, 0 to kEveryMax, and at least one of them, as the app writes.
        const std::string number = boost::starts_with(item.id, "yours-") ? item.id.substr(6) : std::string();
        // As add_yours writes them: 1 to 999999999, no leading zero.
        if (number.empty() || number.size() > 9 || number[0] == '0' ||
            !std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; }) ||
            item.name.empty() || !ids.insert(item.id).second || days < 0 || days > kEveryMax ||
            hours < 0 || hours > kEveryMax || days + hours == 0)
            return bad();
        item.every_days  = int(days);
        item.every_hours = int(hours);
        r.yours.push_back(std::move(item));
    }
    for (const json &o : done) {
        if (!o.is_object() || !is_str(o, "item") || !is_int(o, "when") || !opt_str(o, "note") ||
            (o.contains("print_s") && !is_int(o, "print_s")))
            return bad();
        Done d;
        d.item_id = o["item"].get<std::string>();
        d.when    = o["when"].get<long long>();
        d.print_s = o.value("print_s", -1LL);
        d.note    = o.value("note", std::string());
        if (d.item_id.empty() || d.when <= 0 || d.when >= 4102444800LL || d.print_s < -1)
            return bad();
        r.done.push_back(std::move(d));
    }
    if (j.contains("total_s") || j.contains("total_at")) {
        if (!is_int(j, "total_s") || !is_int(j, "total_at") || j["total_s"].get<long long>() < -1 || j["total_at"].get<long long>() < 0)
            return bad();
        r.total_s  = j["total_s"].get<long long>();
        r.total_at = j["total_at"].get<long long>();
    }
    std::stable_sort(r.done.begin(), r.done.end(), [](const Done &a, const Done &b) { return a.when < b.when; });
    return r;
}

bool Record::save(const std::string &path) const
{
    if (yours.size() > kYoursMax || done.size() > kDoneMax) // never write what load() would call damaged
        return false;
    json j;
    j["version"] = 1;
    j["yours"]   = json::array();
    for (const Item &i : yours)
        j["yours"].push_back({{"id", i.id}, {"name", i.name}, {"action", i.action}, {"note", i.note}, {"every_days", i.every_days},
                              {"every_hours", i.every_hours}});
    j["done"] = json::array();
    for (const Done &d : done)
        j["done"].push_back({{"item", d.item_id}, {"when", d.when}, {"print_s", d.print_s}, {"note", d.note}});
    j["total_s"]  = total_s;
    j["total_at"] = total_at;
    boost::system::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    // A name of its own for each write, so two writers never share one half-written file.
    const fs::path tmp = fs::path(path + "." + fs::unique_path("%%%%%%%%").string() + ".tmp");
    {
        boost::nowide::ofstream out(tmp.string(), std::ios::binary | std::ios::trunc);
        out << j.dump(1);
        if (!out.good()) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, fs::path(path), ec);
    if (ec) {
        boost::system::error_code rec;
        fs::remove(tmp, rec);
        return false;
    }
    return true;
}

std::string Record::set_aside(const std::string &path, long long now)
{
    boost::system::error_code ec;
    // Never over an earlier one: the first free of "<path>.damaged-<now>", "-2", "-3", ...
    for (int n = 1; n <= 100; ++n) {
        const std::string aside = path + ".damaged-" + std::to_string(now) + (n == 1 ? std::string() : "-" + std::to_string(n));
        if (fs::exists(fs::path(aside), ec))
            continue;
        fs::rename(fs::path(path), fs::path(aside), ec);
        if (!ec && fs::exists(fs::path(aside), ec) && !fs::exists(fs::path(path), ec))
            return aside;
        if (!fs::exists(fs::path(path), ec)) // gone, but not to this name: nothing more to move
            return std::string();
        // Not moved (the name taken meanwhile, or the move refused): the next name.
    }
    return std::string();
}

long long fresh_total(const Record &record, long long now)
{
    return record.total_s >= 0 && record.total_at > 0 && now >= record.total_at && now - record.total_at <= kTotalFreshS ? record.total_s : -1;
}

std::string record_path(const std::string &data_dir, const std::string &printer_key)
{
    // One file per printer key and never two keys in one file: a character other than a letter, digit, '-' or '.' is
    // written as '_' and its two hex digits ("192.168.1.243:80" -> "192.168.1.243_3a80").
    std::string name;
    for (const char c : printer_key.empty() ? std::string("unknown") : printer_key) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.') {
            name += c;
        } else {
            static const char hex[] = "0123456789abcdef";
            name += '_';
            name += hex[(static_cast<unsigned char>(c) >> 4) & 0xf];
            name += hex[static_cast<unsigned char>(c) & 0xf];
        }
    }
    return (fs::path(data_dir) / "nia" / "care" / (name + ".json")).string();
}

}} // namespace Slic3r::PrinterCare
