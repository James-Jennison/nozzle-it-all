#include "U1ApiKeys.hpp"
#include "U1LanPrintHost.hpp"

#include "SpoolJobs.hpp"
#include "libslic3r/SpoolInventory.hpp"

#include "Http.hpp"
#include "NozzleSession.hpp"
#include "U1JobJournal.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/format.hpp"

#include <boost/algorithm/string/predicate.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/log/trivial.hpp>
#include <boost/algorithm/string.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include "libslic3r/AfcLanes.hpp"
#include "libslic3r/GCodeToolRemap.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <functional>
#include <random>
#include <thread>
#include <utility>
#include <vector>

namespace Slic3r {

namespace {

constexpr long QUERY_TIMEOUT_S = 5;
// After a lost Start reply the printer is watched for as long as the Start itself may take.
constexpr int  RECONCILE_SECONDS = 60;
// After an accepted Start, for the printer to report the file as running. Klipper sets the print state when the
// file is selected, before any heating, so this covers a slow answer, not the print's preparation.
constexpr int  START_CONFIRM_SECONDS = 30;
constexpr int  START_REPLY_SECONDS = 60;
// Connecting, the websocket handshake and writing the request each get this long.
constexpr int  CONNECT_SECONDS = 10;
// The read-back is fetched in ranges so the file is never held in memory whole.
constexpr size_t READBACK_CHUNK = 4 * 1024 * 1024;

// The commands the printer's firmware names (Klipper's help: its extended commands and macros), upper case; none
// when the printer does not answer or answers something else.
// The list is the firmware's own and does not change while a window is up: once a printer has given it, it is kept
// for ten minutes and not asked for again at each read. A printer that gives none is asked again, for no longer than
// HELP_TIMEOUT_S each time: the read is made where the status read is made, with the window waiting.
constexpr long HELP_TIMEOUT_S = 2;
std::optional<std::set<std::string>> query_known_commands(const std::string &base_url)
{
    struct Kept
    {
        std::chrono::steady_clock::time_point at;
        std::set<std::string>                 commands;
    };
    static std::mutex                  kept_mutex;
    static std::map<std::string, Kept> kept;
    {
        std::lock_guard<std::mutex> lock(kept_mutex);
        const auto                  it = kept.find(base_url);
        if (it != kept.end() && std::chrono::steady_clock::now() - it->second.at < std::chrono::minutes(10))
            return it->second.commands;
    }
    std::optional<std::set<std::string>> commands;
    U1ApiKeys::get(base_url + "/printer/gcode/help")
        .timeout_connect(HELP_TIMEOUT_S)
        .timeout_max(HELP_TIMEOUT_S)
        .on_complete([&](std::string body, unsigned) {
            const auto doc = nlohmann::json::parse(body, nullptr, false);
            if (doc.is_discarded() || !doc.is_object() || !doc.contains("result") || !doc["result"].is_object() || doc["result"].empty())
                return;
            commands.emplace();
            for (auto it = doc["result"].begin(); it != doc["result"].end(); ++it)
                commands->insert(boost::to_upper_copy(it.key()));
        })
        .on_error([](std::string, std::string, unsigned) {})
        .perform_sync();
    if (commands) {
        std::lock_guard<std::mutex> lock(kept_mutex);
        kept[base_url] = Kept{std::chrono::steady_clock::now(), *commands};
    }
    return commands;
}

// print_stats, print_task_config and the four extruders in one read; null when the printer does not answer.
nlohmann::json query_status(const std::string &base_url)
{
    nlohmann::json status;
    U1ApiKeys::get(base_url + "/printer/objects/query?print_stats&print_task_config&extruder&extruder1&extruder2&extruder3")
        .timeout_connect(QUERY_TIMEOUT_S)
        .timeout_max(QUERY_TIMEOUT_S)
        .on_complete([&](std::string body, unsigned) {
            const auto doc = nlohmann::json::parse(body, nullptr, false);
            if (!doc.is_discarded() && doc.is_object() && doc.contains("result") && doc["result"].is_object())
                status = doc["result"].value("status", nlohmann::json());
        })
        .on_error([](std::string, std::string, unsigned) {})
        .perform_sync();
    return status;
}

// The same for a printer with AFC: print_stats, extruder and AFC first, then the lanes AFC names.
nlohmann::json query_afc_status(const std::string &base_url, long timeout_s = QUERY_TIMEOUT_S, wxString *error = nullptr)
{
    const auto read = [&](const std::string &objects) {
        nlohmann::json status;
        U1ApiKeys::get(base_url + "/printer/objects/query?" + objects)
            .timeout_connect(timeout_s)
            .timeout_max(timeout_s)
            .on_complete([&](std::string body, unsigned) {
                const auto doc = nlohmann::json::parse(body, nullptr, false);
                if (!doc.is_discarded() && doc.is_object() && doc.contains("result") && doc["result"].is_object())
                    status = doc["result"].value("status", nlohmann::json());
            })
            .on_error([&](std::string body, std::string err, unsigned http_status) {
                if (error != nullptr)
                    *error = http_status != 0 ? wxString::Format("HTTP %u", http_status) : wxString::FromUTF8(err);
            })
            .perform_sync();
        return status;
    };
    // The configuration in full: afc_start_blocker() looks in it for commands the printer answers with an emergency stop.
    nlohmann::json status = read("print_stats&extruder&AFC&configfile=settings");
    std::string    lanes;
    for (const std::string &name : AfcLanes::lane_names(status))
        lanes += (lanes.empty() ? "" : "&") + Http::url_encode("AFC_lane " + name);
    if (lanes.empty())
        return status;
    const nlohmann::json lane_status = read(lanes);
    // Without the lanes the status still says "this printer has a filament changer": the checked window opens for
    // it, and afc_start_blocker() refuses a Start for want of the lanes.
    if (!lane_status.is_object())
        return status;
    for (auto it = lane_status.begin(); it != lane_status.end(); ++it)
        status[it.key()] = it.value();
    // Klipper's saved variables, where a printer's configuration may keep each lane's brand (AfcLanes::lane_brand).
    // A printer without them, or one that does not answer this, is a printer that reports no brand: the answer is
    // not part of what a Start depends on, and its failure is not this read's.
    wxString *const asked_error = error;
    error                       = nullptr;
    const nlohmann::json saved  = read("save_variables");
    error                       = asked_error;
    if (saved.is_object() && saved.contains("save_variables"))
        status["save_variables"] = saved["save_variables"];
    return status;
}

std::string stats_string(const nlohmann::json &status, const char *key)
{
    if (!status.is_object() || !status.contains("print_stats") || !status["print_stats"].is_object())
        return {};
    const auto &stats = status["print_stats"];
    return stats.contains(key) && stats[key].is_string() ? stats[key].get<std::string>() : std::string();
}

std::string url_path(const std::string &path)
{
    std::vector<std::string> parts;
    boost::split(parts, path, boost::is_any_of("/"));
    std::string encoded;
    for (const std::string &part : parts)
        encoded += (encoded.empty() ? "" : "/") + Http::url_encode(part);
    return encoded;
}

std::string with_scheme(std::string host)
{
    while (!host.empty() && host.back() == '/')
        host.pop_back();
    if (!boost::istarts_with(host, "http://") && !boost::istarts_with(host, "https://"))
        host = "http://" + host;
    return host;
}

bool has_port(const std::string &url)
{
    const auto scheme_end = url.find("://");
    const auto authority  = url.substr(scheme_end == std::string::npos ? 0 : scheme_end + 3);
    return authority.find(':') != std::string::npos;
}

} // namespace

U1LanPrintHost::U1LanPrintHost(std::string base_url, U1PrintTask::Options options, Target target)
    : m_base_url(with_scheme(std::move(base_url))), m_options(std::move(options)), m_target(target)
{}

nlohmann::json U1LanPrintHost::status() const { return m_target == Target::AfcLanes ? query_afc_status(m_base_url) : query_status(m_base_url); }

U1Jobs::Blocker U1LanPrintHost::blocker(const U1Jobs::GcodeFacts &facts, const nlohmann::json &status, bool start) const
{
    return m_target == Target::AfcLanes ? U1Jobs::afc_start_blocker(facts, status, m_options.filament_to_toolhead, start, m_printer_model) :
                                          U1Jobs::start_blocker(facts, status, m_options.filament_to_toolhead, start);
}

std::optional<U1PrintTask::PrinterState> U1LanPrintHost::query_afc_printer(const std::string &host, std::string &base_url, wxString &error)
{
    std::vector<std::string> candidates{with_scheme(host)};
    if (!has_port(candidates.front()))
        candidates.push_back(candidates.front() + ":7125");
    // Asked before any window shows, for every Klipper printer: a short wait, and no answer means "not this kind".
    for (const std::string &candidate : candidates) {
        wxString             failure;
        const nlohmann::json status = query_afc_status(candidate, 3, &failure);
        if (auto state = AfcLanes::parse_printer_state(status)) {
            base_url = candidate;
            error.clear();
            return state;
        }
        if (status.is_object()) { // it answered and has no AFC
            error.clear();
            return std::nullopt;
        }
        error = failure;
    }
    return std::nullopt;
}

std::vector<std::string> U1LanPrintHost::query_afc_brands(const std::string &base_url, std::vector<std::string> *tags,
                                                          std::vector<AfcLanes::Weight> *weights)
{
    const nlohmann::json status = query_afc_status(base_url, 3);
    if (tags != nullptr)
        *tags = AfcLanes::tool_tags(status);
    if (weights != nullptr)
        *weights = AfcLanes::tool_weights(status);
    return AfcLanes::tool_brands(status);
}

std::optional<U1PrintTask::PrinterState> U1LanPrintHost::query_printer(const std::string &host, std::string &base_url, wxString &error)
{
    std::vector<std::string> candidates{with_scheme(host)};
    if (!has_port(candidates.front()))
        candidates.push_back(candidates.front() + ":7125");

    for (const std::string &candidate : candidates) {
        std::optional<U1PrintTask::PrinterState> state;
        U1ApiKeys::get(candidate + "/printer/objects/query?print_task_config")
            .timeout_connect(QUERY_TIMEOUT_S)
            .timeout_max(QUERY_TIMEOUT_S)
            .on_complete([&](std::string body, unsigned) {
                try {
                    const auto json = nlohmann::json::parse(body);
                    state = U1PrintTask::parse_printer_state(json.at("result").at("status").at("print_task_config"));
                } catch (const std::exception &e) {
                    error = GUI::format_wxstr(_L("Unexpected reply from the printer: %s"), e.what());
                }
            })
            .on_error([&](std::string body, std::string err, unsigned status) {
                error = status != 0 ? wxString::Format("HTTP %u: %s", status, wxString::FromUTF8(body)) : wxString::FromUTF8(err);
            })
            .perform_sync();
        if (state) {
            base_url = candidate;
            return state;
        }
        BOOST_LOG_TRIVIAL(warning) << "U1 LAN: print_task_config query failed at " << candidate;
    }
    return std::nullopt;
}

std::optional<nlohmann::json> U1LanPrintHost::query_filament_report(const std::string &host, wxString &error)
{
    std::string base;
    if (!query_printer(host, base, error))
        return std::nullopt;

    std::optional<nlohmann::json> report;
    // filament_detect gives the tag each toolhead read; a printer without it answers the rest all the same.
    U1ApiKeys::get(base + "/printer/objects/query?print_task_config&extruder&extruder1&extruder2&extruder3&filament_detect")
        .timeout_connect(QUERY_TIMEOUT_S)
        .timeout_max(QUERY_TIMEOUT_S)
        .on_complete([&](std::string body, unsigned) {
            try {
                auto built = U1PrintTask::build_filament_report(nlohmann::json::parse(body).at("result").at("status"));
                if (!built.is_null())
                    report = std::move(built);
                else
                    error = _L("The printer did not report its loaded filaments.");
            } catch (const std::exception &e) {
                error = GUI::format_wxstr(_L("Unexpected reply from the printer: %s"), e.what());
            }
        })
        .on_error([&](std::string, std::string err, unsigned) { error = wxString::FromUTF8(err); })
        .perform_sync();
    return report;
}

bool U1LanPrintHost::test(wxString &curl_msg) const
{
    std::string base;
    if (m_target == Target::AfcLanes)
        return query_afc_printer(m_base_url, base, curl_msg).has_value();
    return query_printer(m_base_url, base, curl_msg).has_value();
}

wxString U1LanPrintHost::get_test_ok_msg() const
{
    return m_target == Target::AfcLanes ? _L("Connected to the printer over the local network.") : _L("Connected to the Snapmaker U1 over the local network.");
}

wxString U1LanPrintHost::get_test_failed_msg(wxString &msg) const
{
    return GUI::format_wxstr("%s: %s", m_target == Target::AfcLanes ? _L("Could not reach the printer on the local network") :
                                                                       _L("Could not reach the Snapmaker U1 on the local network"), msg);
}

bool U1LanPrintHost::other_print_running(U1Jobs::Job &job, const U1Jobs::OtherPrintWatch &watch, ErrorFn &error_fn)
{
    if (watch.verdict() != U1Jobs::State::OtherPrint)
        return false;
    const std::string other = U1Jobs::file_leaf(watch.file);
    U1Jobs::save(job, U1Jobs::State::OtherPrint,
                 "The Start was sent, and the printer is running another file (" + other + "), not this job's. This job did not start. The Start was not sent again.");
    error_fn(GUI::format_wxstr(_L("This job did not start: the printer is running another print (%1%). The Start was not sent again.\n\n"
                                  "The file is on the printer. Send it again when the printer is free."),
                               GUI::from_u8(other)));
    return true;
}

std::string U1LanPrintHost::reconcile(U1Jobs::Job &job, const std::string &base_url, std::string *seen_file)
{
    const nlohmann::json status = query_status(base_url);
    const std::string    state  = stats_string(status, "state");
    if (seen_file)
        *seen_file = stats_string(status, "filename");
    // The file name is unique to this job, and a Start is only ever sent to an idle printer, so the
    // printer running this name can only be this job's own Start having taken effect.
    if ((state == "printing" || state == "paused") && U1Jobs::is_job_file(job, stats_string(status, "filename"))) {
        const auto updated = U1Jobs::update(
            job.id,
            [](U1Jobs::Job &record) -> std::optional<U1Jobs::State> {
                if (!record.unresolved())
                    return std::nullopt;
                record.recovered_from_lost_ack = true;
                return U1Jobs::State::Printing;
            },
            "The Start reply was lost. The printer reports it is printing this job's own file, so the job was bound to it without sending the Start again.",
            "BOUND_FROM_PRINTER_STATE");
        if (updated)
            job = *updated;
    }
    return state;
}

std::vector<U1LanPrintHost::ReadinessRead::EventLine> U1LanPrintHost::describe_events(const U1Jobs::GcodeFacts &facts, const std::optional<std::set<std::string>> &known_commands)
{
    std::vector<ReadinessRead::EventLine> lines;
    auto join = [](const std::vector<std::string> &words) {
        std::string joined;
        for (const std::string &word : words)
            joined += (joined.empty() ? "" : ", ") + word;
        return wxString::FromUTF8(joined);
    };
    for (const U1Jobs::GcodeFacts::LayerEvent &event : facts.layer_events) {
        const LayerEventVerdict verdict = judge_layer_event(event.gcode, known_commands);
        // The slicer writes an event after the marker of the layer it starts. TRN %1% is a layer number, %2% a height in millimetres.
        const wxString where = event.pause ? GUI::format_wxstr(_L("Pause at the start of layer %1% (%2% mm)"), event.layer, wxString::Format("%.2f", event.z)) :
                                             GUI::format_wxstr(_L("Custom G-code at the start of layer %1% (%2% mm)"), event.layer, wxString::Format("%.2f", event.z));
        ReadinessRead::EventLine line;
        line.support = verdict.support;
        // Each line says what was found and no more: that the printer lists a command does not say what its macro
        // does, and a command it does not list is, by the firmware's own rule, answered with an error and not run.
        if (verdict.nothing_written)
            line.text = event.pause ? GUI::format_wxstr(_L("%1%: no command is in the file for it. The printer preset this was sliced with has no pause G-code, so the print will not pause there."), where) :
                                      GUI::format_wxstr(_L("%1%: no command is in the file for it, so nothing will happen there."), where);
        else if (!verdict.printer_asked)
            // TRN %1% is "Pause at the start of layer 12 (2.40 mm)", %2% the G-code commands it runs.
            line.text = GUI::format_wxstr(_L("%1%: runs %2%. The printer did not give its list of commands, so whether it knows them is not known."), where, join(verdict.commands));
        else if (verdict.support == LayerEventSupport::Supported)
            line.text = GUI::format_wxstr(_L("%1%: runs %2%. The printer lists this among its commands; what it then does is not checked here."), where, join(verdict.commands));
        else if (verdict.support == LayerEventSupport::Unsupported)
            // TRN %3% is the commands the printer does not list.
            line.text = GUI::format_wxstr(_L("%1%: runs %2%. The printer does not list %3% among its commands. A printer answers a command it does not know with an error and does not run it."), where, join(verdict.commands), join(verdict.not_listed_extended));
        else
            line.text = GUI::format_wxstr(_L("%1%: runs %2%. %3% is not in the printer's list, which does not name every plain G and M code; whether the printer knows it is not known."), where, join(verdict.commands), join(verdict.not_listed));
        if (event.cut_short)
            line.text += " " + _L("Only its first 64 lines were read.");
        lines.push_back(std::move(line));
    }
    if (!facts.layer_events_complete) {
        ReadinessRead::EventLine line;
        line.text = _L("The file holds more pauses and custom G-code than are listed here.");
        lines.push_back(std::move(line));
    }
    return lines;
}

U1LanPrintHost::ReadinessRead U1LanPrintHost::readiness_check(const std::string &base_url, U1Jobs::GcodeFacts facts, Target target, std::string printer_model)
{
    ReadinessRead read;
    nlohmann::json status = target == Target::AfcLanes ? query_afc_status(base_url) : query_status(base_url);
    read.answered = status.is_object() && status.contains("print_stats") && status["print_stats"].is_object() && status["print_stats"].contains("state");
    // The printer's list of commands is asked for only when the file holds something to hold against it.
    if (!facts.layer_events.empty())
        read.events = describe_events(facts, query_known_commands(base_url));
    read.check = [status = std::move(status), facts = std::move(facts), target, printer_model = std::move(printer_model)](const std::vector<int> &filament_to_toolhead, bool start) {
        return target == Target::AfcLanes ? describe(U1Jobs::afc_start_blocker(facts, status, filament_to_toolhead, start, printer_model), target) :
                                            describe(U1Jobs::start_blocker(facts, status, filament_to_toolhead, start), target);
    };
    return read;
}

wxString U1LanPrintHost::describe(const U1Jobs::Blocker &blocker, Target target)
{
    using Kind = U1Jobs::Blocker::Kind;
    if (target == Target::AfcLanes)
        switch (blocker.kind) {
        case Kind::WrongModel: return GUI::format_wxstr(_L("This file was sliced for %1%, which is not the selected printer."), blocker.detail);
        case Kind::PrinterUnreachable: return _L("The printer did not report its state and that of its filament changer, so a print cannot be started now.");
        case Kind::ChangerNotReady:
            if (blocker.detail == "bypass")
                return _L("The printer's filament changer is in bypass, so a print from its slots cannot be started now.");
            return blocker.detail == "error" ? _L("The printer's filament changer reports an error, so a print cannot be started now.") :
                                               GUI::format_wxstr(_L("The printer's filament changer is busy (%1%), so a print cannot be started now."), blocker.detail);
        case Kind::LaneUnknown:
            return GUI::format_wxstr(_L("No slot of the printer answers to tool %1% (needed for filament %2%)."), blocker.toolhead, blocker.filament + 1);
        case Kind::LaneEmpty:
            return GUI::format_wxstr(_L("Slot %1% has no filament ready (needed for filament %2%)."), blocker.toolhead + 1, blocker.filament + 1);
        case Kind::NozzleUnknown: return _L("The printer did not report the nozzle it has fitted.");
        case Kind::FileNotChecked:
            return blocker.detail == "nozzle_diameter" ? _L("This file does not say plainly which nozzles it was sliced for, so it is not started.") :
                                                         _L("This file runs more different commands than could be checked against what this printer refuses, so it is not sent.");
        case Kind::RefusedCommand: {
            const size_t   split   = blocker.detail.find('\n');
            const wxString command = wxString::FromUTF8(blocker.detail.substr(0, split));
            const wxString message = split == std::string::npos ? wxString() : wxString::FromUTF8(blocker.detail.substr(split + 1));
            // TRN %1% is a G-code command (M729), %2% the printer's own message about it.
            return message.empty() ? GUI::format_wxstr(_L("This file runs %1%, which this printer answers with an emergency stop. It was sliced with a printer preset whose start or end G-code is not for this printer's firmware; choose the preset for this printer and slice again."), command) :
                                     GUI::format_wxstr(_L("This file runs %1%, which this printer answers with an emergency stop (\"%2%\"). It was sliced with a printer preset whose start or end G-code is not for this printer's firmware; choose the preset for this printer and slice again."), command, message);
        }
        case Kind::NozzleMismatch:
            return GUI::format_wxstr(_L("This file was sliced for a %1% mm nozzle, but the printer has a %2% mm nozzle."), blocker.sliced, blocker.fitted);
        default: break;
        }
    switch (blocker.kind) {
    case Kind::None: return {};
    case Kind::ChangerNotReady:
    case Kind::LaneUnknown:
    case Kind::LaneEmpty: return _L("The printer's filament changer is not ready, so a print cannot be started now.");
    case Kind::WrongModel: return GUI::format_wxstr(_L("This file was sliced for %1%, but the selected printer is a Snapmaker U1."), blocker.detail);
    case Kind::PrinterUnreachable: return _L("The printer did not report its state, so a print cannot be started now.");
    case Kind::PrinterNotIdle: return GUI::format_wxstr(_L("The printer is %1%, so a print cannot be started now."), blocker.detail);
    case Kind::ToolheadUnknown:
        return GUI::format_wxstr(_L("The printer did not report whether toolhead %1% has filament loaded (needed for filament %2%)."), blocker.toolhead + 1,
                                 blocker.filament + 1);
    case Kind::ToolheadEmpty:
        return GUI::format_wxstr(_L("Toolhead %1% has no filament loaded (needed for filament %2%)."), blocker.toolhead + 1, blocker.filament + 1);
    case Kind::NozzleUnknown: return GUI::format_wxstr(_L("The printer did not report the nozzle fitted to toolhead %1%."), blocker.toolhead + 1);
    case Kind::NozzleMismatch:
        return GUI::format_wxstr(_L("Filament %1% was sliced for a %2% mm nozzle, but toolhead %3% has a %4% mm nozzle."), blocker.filament + 1,
                                 blocker.sliced, blocker.toolhead + 1, blocker.fitted);
    case Kind::FileNotChecked:
        if (blocker.detail == "nozzle_diameter")
            return _L("This file does not say plainly which nozzles it was sliced for, so it is not started.");
        break; // the other reason is looked for on a printer with a filament changer only, and worded above
    case Kind::RefusedCommand: break; // looked for on a printer with a filament changer only, and worded above
    }
    return {};
}

bool U1LanPrintHost::read_back_sha256(const std::string &path, std::uintmax_t expected_bytes, std::string &sha256) const
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (ctx == nullptr || EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        return false;
    }
    const std::string url    = m_base_url + "/server/files/gcodes/" + url_path(path);
    std::uintmax_t    offset = 0;
    bool              ok     = true;
    // A server that ignores Range answers 200 with the whole file: accepted only as the first answer
    // and only when it is exactly the expected length.
    while (ok && offset < expected_bytes) {
        const std::uintmax_t last = std::min<std::uintmax_t>(expected_bytes, offset + READBACK_CHUNK) - 1;
        std::uintmax_t       got  = 0;
        ok                        = false;
        U1ApiKeys::get(url)
            .set_range(std::to_string(offset) + "-" + std::to_string(last))
            .timeout_connect(QUERY_TIMEOUT_S)
            .timeout_max(120)
            .size_limit(size_t(expected_bytes) + 1024)
            .on_complete([&](std::string body, unsigned status) {
                if ((status == 206 && body.size() == size_t(last - offset + 1)) || (status == 200 && offset == 0 && body.size() == expected_bytes)) {
                    ok  = EVP_DigestUpdate(ctx, body.data(), body.size()) == 1;
                    got = body.size();
                }
            })
            .on_error([&](std::string, std::string err, unsigned status) {
                BOOST_LOG_TRIVIAL(error) << "U1 LAN: read-back failed at byte " << offset << ": " << err << ", HTTP " << status;
            })
            .perform_sync();
        offset += got;
        if (got == 0)
            ok = false;
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int  length = 0;
    ok = ok && offset == expected_bytes && EVP_DigestFinal_ex(ctx, digest, &length) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok)
        return false;
    static const char *hex = "0123456789abcdef";
    sha256.clear();
    for (unsigned int i = 0; i < length; ++i) {
        sha256.push_back(hex[digest[i] >> 4]);
        sha256.push_back(hex[digest[i] & 0x0f]);
    }
    return true;
}

bool U1LanPrintHost::upload(PrintHostUpload upload_data, ProgressFn progress_fn, ErrorFn error_fn, InfoFn /*info_fn*/) const
{
    const bool        start        = upload_data.post_action == PrintHostPostUploadAction::StartPrint;
    const std::string printer      = U1Jobs::printer_key(m_base_url);
    const wxString    nothing_sent = " " + _L("Nothing was sent to the printer.");

    // Copies for other printers are taken before anything can end this send: each is a job of its own.
    if (m_before_upload)
        m_before_upload(upload_data.source_path);

    // A file for the queue goes nowhere: it is kept on this computer, and checked when a person releases it.
    if (m_queue_entry) {
        U1Jobs::Queued entry = *m_queue_entry;
        entry.origin         = m_origin;
        if (entry.origin.file_name.empty())
            entry.origin.file_name = upload_data.upload_path.filename().string();
        const std::string digest = NozzleSession::sha256_file_hex(upload_data.source_path.string());
        const auto        queued = digest.empty() ? std::nullopt : U1Jobs::queue_add(std::move(entry), upload_data.source_path, digest);
        if (!queued) {
            error_fn(_L("The file could not be kept in the queue.") + nothing_sent);
            return false;
        }
        BOOST_LOG_TRIVIAL(warning) << "U1 LAN: queued " << queued->id << " sha256 " << queued->sha256 << " for " << queued->printer << "; nothing was sent";
        return true;
    }
    // From here on something is to be sent, so the options it is sent with must hold together.
    std::string error;
    if (!U1PrintTask::validate(m_options, error)) {
        error_fn(wxString::FromUTF8(error));
        return false;
    }
    // A file released from the queue must still be the file that was queued. Its digest goes into the job's
    // record, beside the digest of the file that is sent when the tool numbers are rewritten below.
    std::string source_digest;
    if (!m_source_sha256.empty()) {
        source_digest = NozzleSession::sha256_file_hex(upload_data.source_path.string());
        if (source_digest != m_source_sha256) {
            error_fn(_L("The queued file is not the file that was added to the queue any more.") + nothing_sent);
            return false;
        }
    }
    // See set_released_queue_entry().
    const auto released = [this] {
        if (!m_released_queue_entry.empty() && !U1Jobs::queue_remove(m_released_queue_entry))
            BOOST_LOG_TRIVIAL(warning) << "U1 LAN: queue entry " << m_released_queue_entry << " could not be taken out of the queue";
    };

    // One send per printer at a time, in this and in any other running copy of the app.
    U1Jobs::PrinterLock lock(printer);
    if (!lock.acquired()) {
        error_fn(_L("Another job is already being sent to this printer.") + nothing_sent);
        return false;
    }
    // A record that cannot be read might be an unsettled Start. It is never guessed at.
    std::vector<std::string> unreadable;
    U1Jobs::load_all(&unreadable);
    if (!unreadable.empty()) {
        error_fn(GUI::format_wxstr(_L("A job record could not be read, so it is not known whether an earlier print is unsettled:\n%1%\n\n"
                                      "Check the printer, then move that file out of the folder to send again."), unreadable.front()) + nothing_sent);
        return false;
    }
    // A queue entry is released once. This send holds the printer's lock, and an earlier release of the same
    // entry took it out of the queue under that lock when its file was verified or its Start was sent; so an
    // entry that is gone was released, and this is a second window or a second copy of the app.
    if (!m_released_queue_entry.empty() && !U1Jobs::queued(m_released_queue_entry)) {
        error_fn(_L("This file is not in the queue any more: it was released or removed in the meantime.") + nothing_sent);
        return false;
    }
    if (auto open_job = U1Jobs::unresolved(printer)) {
        reconcile(*open_job, m_base_url);
        if (open_job->unresolved()) {
            U1Jobs::update(open_job->id, [](U1Jobs::Job &record) -> std::optional<U1Jobs::State> {
                return record.unresolved() && record.state != U1Jobs::State::Held ? std::optional<U1Jobs::State>(U1Jobs::State::Held) : std::nullopt;
            }, "The Start was sent and was never confirmed.");
            error_fn(_L("An earlier Start on this printer was never confirmed. Check the printer, then press Print again and say whether it started.") +
                     nothing_sent);
            return false;
        }
    }

    // A printer fed from lanes has no map of its own: the file's tool numbers are rewritten to the lanes
    // chosen, and the rewritten file is the one this job is bound to, uploads and reads back. A file sent
    // again already is such a file, and is sent as it is.
    struct Remapped
    {
        boost::filesystem::path path;
        ~Remapped()
        {
            boost::system::error_code ignored;
            if (!path.empty())
                boost::filesystem::remove(path, ignored);
        }
    } remapped;
    if (m_target == Target::AfcLanes && m_expected_sha256.empty() && !GCodeToolRemap::is_identity(m_options.filament_to_toolhead)) {
        if (source_digest.empty())
            source_digest = NozzleSession::sha256_file_hex(upload_data.source_path.string());
        boost::filesystem::path target = upload_data.source_path;
        target += ".slots.gcode";
        const GCodeToolRemap::Result result = GCodeToolRemap::remap_file(upload_data.source_path.string(), target.string(), m_options.filament_to_toolhead);
        if (!result.ok) {
            error_fn((result.temperature_failure ?
                          GUI::format_wxstr(_L("The file's list of filament temperatures is not in the one form this app can put in the order of the slots chosen, "
                                               "or the file has more than one (line %1%: %2%), so the printer could heat a slot for another filament. "
                                               "Print each filament from the slot of its own number, or slice the file again."),
                                            result.failed_line, GUI::from_u8(result.failed_text)) :
                      result.failed_line != 0 ?
                          GUI::format_wxstr(_L("The file selects a filament in a way that cannot be changed to another slot (line %1%: %2%). "
                                               "Print each filament from the slot of its own number, or change the printer's filament change G-code."),
                                            result.failed_line, GUI::from_u8(result.failed_text)) :
                          _L("The file could not be prepared for the slots chosen.")) + nothing_sent);
            return false;
        }
        // A file that names no tool at all (sliced with a profile whose start and filament change G-code are
        // not AFC's) would go out unchanged and print from the slots of the filaments' own numbers.
        if (result.tool_lines == 0) {
            boost::system::error_code ignored;
            boost::filesystem::remove(target, ignored);
            error_fn(_L("The file does not say which slot each filament prints from, so it cannot be changed to other slots. "
                        "Slice it with the printer's COSMOS AFC profile, or print each filament from the slot of its own number.") + nothing_sent);
            return false;
        }
        BOOST_LOG_TRIVIAL(warning) << "U1 LAN: tool numbers rewritten for the slots chosen: " << result.tool_lines << " tool lines, " << result.changed_lines << " changed, " << result.temperature_lines << " temperature lists";
        remapped.path           = target;
        upload_data.source_path = target;
    }

    // The job is bound to the exact bytes handed over here.
    U1Jobs::Job job;
    job.id           = U1Jobs::new_id();
    job.printer      = printer;
    job.sha256       = NozzleSession::sha256_file_hex(upload_data.source_path.string());
    job.source_sha256 = source_digest; // the file as handed over, when it was queued or is not the file sent
    job.start        = start;
    job.toolhead_map = m_options.filament_to_toolhead;
    {
        // The spools the person has recorded in the toolheads or slots this job prints from, as the list stands
        // now. A list that cannot be read notes nothing; it never stands in the way of the send.
        bool              damaged   = false;
        Spools::Inventory inventory = Spools::Inventory::load(Spools::inventory_path(), &damaged);
        if (!damaged && !inventory.spools().empty())
            job.spools = SpoolJobs::spools_for(inventory, printer, job.toolhead_map);
    }
    job.created_ms   = U1Jobs::now_ms();
    job.origin       = m_origin;
    if (job.origin.file_name.empty())
        job.origin.file_name = upload_data.upload_path.filename().string();
    boost::system::error_code size_error;
    job.bytes = boost::filesystem::file_size(upload_data.source_path, size_error);
    if (job.sha256.empty() || size_error || job.bytes == 0) {
        error_fn(_L("The prepared file could not be read.") + nothing_sent);
        return false;
    }
    // A file sent again must be the earlier job's bytes; the check made when its dialog opened is not relied on.
    if (!m_expected_sha256.empty() && job.sha256 != m_expected_sha256) {
        error_fn(_L("The file to print again is not the file of the earlier job any more.") + nothing_sent);
        return false;
    }
    const U1Jobs::GcodeFacts facts = U1Jobs::read_gcode_facts(upload_data.source_path);
    if (const auto refusal = blocker(facts, status(), start)) {
        error_fn(describe(refusal, m_target) + nothing_sent);
        return false;
    }

    const std::string folder   = upload_data.upload_path.parent_path().generic_string();
    const std::string filename = U1Jobs::remote_name(upload_data.upload_path.filename().string(), job.id);
    const std::string path     = folder.empty() ? filename : folder + "/" + filename;
    job.remote_path            = path;
    if (!U1Jobs::save(job, U1Jobs::State::Uploading)) {
        error_fn(_L("The job record could not be written, so the job was not sent."));
        return false;
    }
    BOOST_LOG_TRIVIAL(warning) << "U1 LAN: job " << job.id << " sha256 " << job.sha256 << " uploading " << upload_data.source_path << " as " << path
                               << " to " << m_base_url;

    bool res = true;
    std::string upload_error;
    // No timeout_max: the U1 accepts uploads at ~1.25 MB/s, so a large job legitimately takes minutes. A stall is
    // told by progress, not by total time: when not one more byte has been taken for STALL_SECONDS the upload is given up,
    // so a dropped connection does not hold this thread (and the send queue behind it) for good.
    constexpr int STALL_SECONDS = 120;
    bool          stalled       = false;
    size_t        last_sent     = 0;
    auto          last_moved    = std::chrono::steady_clock::now();
    U1ApiKeys::post(m_base_url + "/server/files/upload")
        .form_add("root", "gcodes")
        .form_add("path", folder)
        .form_add("print", "false")
        .form_add_file("file", upload_data.source_path.string(), filename)
        .on_complete([&](std::string body, unsigned status) {
            BOOST_LOG_TRIVIAL(warning) << "U1 LAN: upload complete, HTTP " << status;
        })
        .on_error([&](std::string body, std::string err, unsigned status) {
            BOOST_LOG_TRIVIAL(error) << "U1 LAN: upload failed: " << err << ", HTTP " << status << ", body: " << body;
            upload_error = err.empty() ? "HTTP " + std::to_string(status) : err;
            error_fn(format_error(body, err, status));
            res = false;
        })
        .on_progress([&](Http::Progress progress, bool &cancel) {
            const auto now = std::chrono::steady_clock::now();
            if (progress.ulnow != last_sent) {
                last_sent  = progress.ulnow;
                last_moved = now;
            } else if (std::chrono::duration_cast<std::chrono::seconds>(now - last_moved).count() >= STALL_SECONDS && progress.ulnow < progress.ultotal) {
                stalled = true;
                cancel  = true;
            }
            progress_fn(std::move(progress), cancel);
            if (cancel)
                res = false;
        })
        .perform_sync();
    if (!res) {
        if (stalled) {
            U1Jobs::save(job, U1Jobs::State::Failed, "The upload stopped: the printer took no more data for " + std::to_string(STALL_SECONDS) + " seconds. Nothing was started.");
            error_fn(GUI::format_wxstr(_L("The upload stopped: the printer took no more data for %1% seconds, so it was given up. Nothing was started."), STALL_SECONDS));
        } else if (upload_error.empty())
            U1Jobs::save(job, U1Jobs::State::Cancelled, "Cancelled during the upload. Nothing was started.");
        else
            U1Jobs::save(job, U1Jobs::State::Failed, "The upload failed: " + upload_error + ". Nothing was started.");
        return false;
    }

    // Read the file back: a Start is only offered for bytes that match the prepared file.
    U1Jobs::save(job, U1Jobs::State::Verifying);
    std::string read_back;
    if (!read_back_sha256(path, job.bytes, read_back)) {
        U1Jobs::save(job, U1Jobs::State::Failed, "The uploaded file could not be read back from the printer. Nothing was started.");
        error_fn(_L("The uploaded file could not be read back from the printer to check it, so the print was not started."));
        return false;
    }
    job.uploaded_sha256 = read_back;
    if (read_back != job.sha256) {
        U1Jobs::save(job, U1Jobs::State::Failed, "The file on the printer does not match the prepared file. Nothing was started.");
        error_fn(_L("The file on the printer does not match the prepared file, so the print was not started."));
        return false;
    }
    // The bytes now proven to be on the printer are kept here too, so this job can be printed again.
    // Not being able to keep them changes nothing about this send.
    U1Jobs::keep_file(job, upload_data.source_path);
    if (!start) {
        U1Jobs::save(job, U1Jobs::State::Uploaded, "Uploaded and verified. No Start was requested.");
        released();
        return true;
    }

    // Re-check the printer immediately before the Start, then record the Start as sent before sending it.
    if (const auto refusal = blocker(facts, status(), true)) {
        U1Jobs::save(job, U1Jobs::State::Failed, "The printer changed before the Start. The file is on the printer; nothing was started.");
        error_fn(describe(refusal, m_target) + " " + _L("The file is on the printer; nothing was started."));
        return false;
    }
    job.start_sent = true;
    if (!U1Jobs::save(job, U1Jobs::State::Starting)) {
        // Nothing has been sent and the record on disk still says so.
        job.start_sent = false;
        error_fn(_L("The job record could not be written, so the Start was not sent. The file is on the printer."));
        return false;
    }
    wxString detail;
    const StartOutcome outcome = start_print(path, detail);
    if (outcome == StartOutcome::Accepted || outcome == StartOutcome::Unknown)
        released(); // the Start reached the printer, or may have
    switch (outcome) {
    case StartOutcome::Accepted: {
        if (m_target != Target::AfcLanes) {
            // If this write fails the record stays "Starting": the next send reconciles it against the printer.
            U1Jobs::save(job, U1Jobs::State::Printing, "The printer accepted the Start.");
            return true;
        }
        // Moonraker's own Start answers "ok" once the file is selected, whatever the file's first commands
        // then do (a start G-code the firmware answers with a shutdown, for one). The job counts as printing
        // only once the printer itself reports this job's file as the one it is running.
        std::string             seen = "no answer";
        U1Jobs::OtherPrintWatch other;
        const auto  watch_until = std::chrono::steady_clock::now() + std::chrono::seconds(START_CONFIRM_SECONDS);
        for (;;) {
            const nlohmann::json now   = query_status(m_base_url);
            const std::string    state = stats_string(now, "state");
            if ((state == "printing" || state == "paused") && U1Jobs::is_job_file(job, stats_string(now, "filename"))) {
                U1Jobs::save(job, U1Jobs::State::Printing, "The printer accepted the Start and reports it is printing this job's file.");
                return true;
            }
            seen = state.empty() ? "no answer" : state;
            other.saw(job, state, stats_string(now, "filename"));
            if (std::chrono::steady_clock::now() >= watch_until)
                break;
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        if (other_print_running(job, other, error_fn))
            return false;
        U1Jobs::save(job, U1Jobs::State::Held, "The printer accepted the Start but did not report this job's file as running (it reported: " + seen + "). The Start was not sent again.");
        error_fn(GUI::format_wxstr(_L("The printer accepted the Start, but it does not report that it is printing this file, and the Start was not sent again. The printer reports: %1%.\n\n"
                                      "Check the printer. The next time you press Print you will be asked whether this job started."),
                                   seen == "no answer" ? _L("no answer") : GUI::from_u8(seen)));
        return false;
    }
    case StartOutcome::NotSent:
        job.start_sent = false;
        U1Jobs::save(job, U1Jobs::State::Failed, "The Start request never left this computer. The file is on the printer; nothing was started.");
        error_fn(detail);
        return false;
    case StartOutcome::Rejected:
        U1Jobs::save(job, U1Jobs::State::Failed, "The printer refused the Start. The file is on the printer; nothing was started.");
        error_fn(detail);
        return false;
    case StartOutcome::Unknown: break;
    }

    // The Start may or may not have run. It is never sent again: the printer's own state decides.
    U1Jobs::save(job, U1Jobs::State::StartUnconfirmed, "The Start was sent and no reply came back: " + GUI::into_u8(detail));
    std::string             seen, read_file;
    U1Jobs::OtherPrintWatch other;
    // Bounded by the clock, not by a count of reads: a printer that stops answering makes each read slow.
    const auto watch_until = std::chrono::steady_clock::now() + std::chrono::seconds(RECONCILE_SECONDS);
    while (std::chrono::steady_clock::now() < watch_until) {
        const std::string state = reconcile(job, m_base_url, &read_file);
        other.saw(job, state, read_file); // the state and the file of one and the same read
        if (!state.empty())
            seen = state;
        if (job.state == U1Jobs::State::Printing) {
            BOOST_LOG_TRIVIAL(warning) << "U1 LAN: job " << job.id << " bound to the running print after a lost Start reply";
            return true;
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    if (other_print_running(job, other, error_fn))
        return false;
    U1Jobs::save(job, U1Jobs::State::Held, "The Start reply was lost and the printer does not show this job. The Start was not sent again.");
    error_fn(GUI::format_wxstr(_L("The printer did not confirm the Start, and it was not sent again (%1%). The printer reports: %2%.\n\n"
                                  "Check the printer. The next time you press Print you will be asked whether this job started."),
                               detail, seen.empty() ? std::string("no answer") : seen));
    return false;
}

U1LanPrintHost::StartOutcome U1LanPrintHost::start_print(const std::string &path, wxString &detail) const
{
    namespace beast     = boost::beast;
    namespace websocket = beast::websocket;
    using tcp           = boost::asio::ip::tcp;

    // The U1 registers start_local_print for websocket/MQTT only (HTTP is
    // excluded), so call it as JSON-RPC on Moonraker's websocket.
    std::mt19937         rng(std::random_device{}());
    const int            request_id = std::uniform_int_distribution<int>(100000, 2000000000)(rng);
    // A printer fed from lanes takes Moonraker's own Start: the lanes are already in the file.
    const nlohmann::json request    = m_target == Target::AfcLanes ?
                                          nlohmann::json{{"jsonrpc", "2.0"}, {"method", "printer.print.start"}, {"params", {{"filename", path}}}, {"id", request_id}} :
                                          nlohmann::json{{"jsonrpc", "2.0"},
                                                         {"method", "server.files.start_local_print"},
                                                         {"params", U1PrintTask::build_start_local_print_body(path, 1, m_options)},
                                                         {"id", request_id}};
    BOOST_LOG_TRIVIAL(warning) << "U1 LAN: start_local_print " << request.dump();

    std::string host = m_base_url.substr(m_base_url.find("://") + 3);
    std::string port = "80";
    if (const auto colon = host.rfind(':'); colon != std::string::npos) {
        port = host.substr(colon + 1);
        host = host.substr(0, colon);
    }

    // Before the first byte of the request is written the printer cannot have started anything.
    // From then on, anything short of a reply is "unknown" and is settled from the printer's state.
    // Every step is an asynchronous operation run to completion under a deadline on the stream (the
    // stream's expiry does not apply to blocking calls), so no step can hang this thread: run()
    // returns only once the step's handler has run, with success, an error or the timeout.
    bool write_begun = false;
    try {
        boost::asio::io_context            ioc;
        websocket::stream<beast::tcp_stream> ws{ioc};
        auto                              &stream = beast::get_lowest_layer(ws);
        beast::error_code                  step_error;
        const auto finish = [&](const char *what) {
            ioc.restart();
            ioc.run();
            if (step_error == beast::error::timeout)
                throw std::runtime_error(std::string(what) + " timed out");
            if (step_error)
                throw beast::system_error(step_error);
        };
        const auto endpoints = tcp::resolver{ioc}.resolve(host, port);

        step_error = boost::asio::error::operation_aborted;
        stream.expires_after(std::chrono::seconds(CONNECT_SECONDS));
        stream.async_connect(endpoints, [&step_error](beast::error_code ec, const tcp::endpoint &) { step_error = ec; });
        finish("connecting");

        step_error = boost::asio::error::operation_aborted;
        stream.expires_after(std::chrono::seconds(CONNECT_SECONDS));
        if (const std::string key = U1ApiKeys::for_url(m_base_url); !key.empty())
            ws.set_option(websocket::stream_base::decorator([key](websocket::request_type &req) { req.set("X-Api-Key", key); }));
        ws.async_handshake(host + ":" + port, "/websocket", [&step_error](beast::error_code ec) { step_error = ec; });
        finish("the websocket handshake");

        const std::string text = request.dump();
        write_begun            = true;
        step_error             = boost::asio::error::operation_aborted;
        stream.expires_after(std::chrono::seconds(CONNECT_SECONDS));
        ws.async_write(boost::asio::buffer(text), [&step_error](beast::error_code ec, std::size_t) { step_error = ec; });
        finish("sending the Start");

        // Moonraker also pushes status notifications on this socket; wait for our reply. The printer
        // scans metadata before starting, so allow time. One deadline covers the whole wait, so a
        // printer that goes silent, or stalls part-way through a frame, ends it as "unknown".
        stream.expires_after(std::chrono::seconds(START_REPLY_SECONDS));
        for (;;) {
            beast::flat_buffer buffer;
            step_error = boost::asio::error::operation_aborted;
            ws.async_read(buffer, [&step_error](beast::error_code ec, std::size_t) { step_error = ec; });
            finish("waiting for the reply");
            const auto reply = nlohmann::json::parse(beast::buffers_to_string(buffer.data()), nullptr, false);
            if (reply.is_discarded() || !reply.is_object() || reply.value("id", -1) != request_id)
                continue;
            beast::error_code ignored;
            beast::get_lowest_layer(ws).socket().shutdown(tcp::socket::shutdown_both, ignored);

            BOOST_LOG_TRIVIAL(warning) << "U1 LAN: start_local_print reply " << reply.dump();
            if (reply.contains("error")) {
                detail = GUI::format_wxstr(_L("The file was uploaded, but the print could not be started: %s"),
                                           reply["error"].is_object() ? reply["error"].value("message", std::string("unknown error")) : std::string("unknown error"));
                return StartOutcome::Rejected;
            }
            const auto result = reply.value("result", nlohmann::json::object());
            if (result.is_object() && result.value("state", "") == "error") {
                detail = GUI::format_wxstr(_L("The printer refused to start the print: %s"), result.value("message", std::string("unknown error")));
                return StartOutcome::Rejected;
            }
            return StartOutcome::Accepted;
        }
    } catch (const std::exception &e) {
        BOOST_LOG_TRIVIAL(error) << "U1 LAN: start_local_print failed (request begun: " << write_begun << "): " << e.what();
        if (!write_begun) {
            detail = GUI::format_wxstr(_L("The file was uploaded, but the printer could not be reached to start it: %s"), e.what());
            return StartOutcome::NotSent;
        }
        detail = wxString::FromUTF8(e.what());
        return StartOutcome::Unknown;
    }
}

} // namespace Slic3r
