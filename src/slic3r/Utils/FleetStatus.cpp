#include "FleetStatus.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <utility>
#include <vector>
#include <cmath>

namespace Slic3r {
namespace Fleet {

void read_status(const nlohmann::json &status, Reading &reading)
{
    if (!status.is_object())
        return;
    const auto object = [&status](const char *name) -> const nlohmann::json * {
        const auto it = status.find(name);
        return it != status.end() && it->is_object() ? &*it : nullptr;
    };
    const auto text = [](const nlohmann::json &from, const char *key) {
        const auto it = from.find(key);
        return it != from.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    if (const nlohmann::json *stats = object("print_stats")) {
        reading.print_state = text(*stats, "state");
        reading.filename    = text(*stats, "filename");
        reading.moonraker   = !reading.print_state.empty();
    }
    if (const nlohmann::json *webhooks = object("webhooks")) {
        reading.ready = text(*webhooks, "state") == "ready";
        if (!reading.ready)
            reading.firmware_message = text(*webhooks, "state_message");
    }
    if (const nlohmann::json *sd = object("virtual_sdcard"))
        if (const auto it = sd->find("progress"); it != sd->end() && it->is_number())
            reading.progress = std::clamp(it->get<double>(), 0., 1.);
    const auto number = [](const nlohmann::json &from, const char *key) {
        const auto it = from.find(key);
        if (it == from.end() || !it->is_number())
            return -1.;
        const double value = it->get<double>();
        return std::isfinite(value) && value >= 0. && value <= 1000. ? value : -1.; // no temperature: unknown, not 0
    };
    if (const nlohmann::json *list = object("heaters"))
        if (const auto it = list->find("available_heaters"); it != list->end() && it->is_array()) {
            reading.available_heaters.clear();
            for (const auto &name : *it)
                if (name.is_string() && !name.get<std::string>().empty() && reading.available_heaters.size() < 32)
                    reading.available_heaters.push_back(name.get<std::string>());
        }
    // Every heater the status carries: the ones listed, or before a list is known the first nozzle and the bed.
    std::vector<std::string> names = reading.available_heaters;
    if (names.empty())
        names = {"extruder", "heater_bed"};
    for (const std::string &name : names)
        if (const nlohmann::json *heater = object(name.c_str())) {
            Reading::Heater one{name, number(*heater, "temperature"), number(*heater, "target")};
            const auto known = std::find_if(reading.heaters.begin(), reading.heaters.end(), [&name](const Reading::Heater &h) { return h.name == name; });
            if (known != reading.heaters.end())
                *known = one;
            else
                reading.heaters.push_back(one);
        }
    // Nozzles first in their number order, then the bed, then the rest.
    const auto rank = [](const std::string &name) -> std::pair<int, int> {
        if (name == "extruder")
            return {0, 0};
        if (name.rfind("extruder", 0) == 0 && name.size() > 8 && std::all_of(name.begin() + 8, name.end(), ::isdigit))
            return {0, std::atoi(name.c_str() + 8)};
        return {name == "heater_bed" ? 1 : 2, 0};
    };
    std::stable_sort(reading.heaters.begin(), reading.heaters.end(),
                     [&rank](const Reading::Heater &a, const Reading::Heater &b) { return rank(a.name) < rank(b.name); });
}

std::string heater_label(const std::string &name)
{
    if (name == "extruder")
        return "T1";
    if (name.rfind("extruder", 0) == 0 && name.size() > 8 && std::all_of(name.begin() + 8, name.end(), ::isdigit))
        return "T" + std::to_string(std::atoi(name.c_str() + 8) + 1);
    if (name == "heater_bed")
        return "bed";
    const size_t space = name.find(' ');
    return space == std::string::npos ? name : name.substr(space + 1);
}

std::string status_query(const std::vector<std::string> &known)
{
    std::string query = "webhooks&print_stats&virtual_sdcard&heaters";
    const std::vector<std::string> names = known.empty() ? std::vector<std::string>{"extruder", "heater_bed"} : known;
    for (const std::string &name : names) {
        // Klipper object names are letters, digits, '_' and a space before an object's own name: the space is escaped,
        // anything else makes the name not asked for.
        std::string escaped;
        bool        ok = true;
        for (const char c : name) {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_')
                escaped += c;
            else if (c == ' ')
                escaped += "%20";
            else
                ok = false;
        }
        if (ok && !escaped.empty())
            query += "&" + escaped;
    }
    return query;
}

bool heating(const Reading::Heater &heater)
{
    return heater.temperature >= 0. && heater.target > 0. && heater.temperature < heater.target - 2.;
}

bool heating(const Reading &reading)
{
    return std::any_of(reading.heaters.begin(), reading.heaters.end(), [](const Reading::Heater &h) { return heating(h); });
}

Look look(const Reading &reading, const Verdict &verdict)
{
    switch (verdict.band) {
    case Band::NeedsAttention: return Look::NeedsYou;
    case Band::Printing: return heating(reading) && reading.progress < 0.005 ? Look::Heating : Look::Printing;
    case Band::Ready:
        if (heating(reading))
            return Look::Heating;
        return reading.print_state == "complete" ? Look::Done : Look::Ready;
    case Band::Offline:
    case Band::NotMonitored: break;
    }
    return Look::Offline;
}

Verdict classify(const Reading &reading)
{
    if (!reading.has_address)
        return {Band::Offline, Reason::NoAddress};
    // A Start of ours whose outcome is open waits for a person whether or not the printer answers now.
    if (reading.start_open)
        return {Band::NeedsAttention, Reason::StartOpen};
    if (!reading.reached)
        return {Band::Offline, Reason::NoAnswer};
    if (!reading.moonraker)
        return {Band::NotMonitored, Reason::NotMoonraker};
    // What waits for a person comes first, whatever else the printer is doing.
    if (!reading.ready)
        return {Band::NeedsAttention, Reason::FirmwareNotReady};
    if (reading.print_state == "error")
        return {Band::NeedsAttention, Reason::PrintError};
    if (reading.print_state == "paused")
        return {Band::NeedsAttention, Reason::Paused};
    if (reading.print_state == "printing")
        return {Band::Printing, Reason::None};
    return {Band::Ready, Reason::None};
}

CameraAddresses camera_addresses(const std::string &list_body, const std::string &host)
{
    CameraAddresses found;
    const auto doc = nlohmann::json::parse(list_body, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("result") || !doc["result"].is_object())
        return found;
    const auto cams = doc["result"].find("webcams");
    if (cams == doc["result"].end() || !cams->is_array())
        return found;
    // Moonraker gives a path on the printer's web port, or a whole address. A preset that names Moonraker's own
    // port (7125) reaches Moonraker beside the web server, which is on the scheme's port; any other port in the
    // preset is the web server's and is kept.
    const size_t      colon = host.rfind(':');
    const bool        own   = colon != std::string::npos && host.compare(colon, std::string::npos, ":7125") == 0;
    const std::string web   = "http://" + (own ? host.substr(0, colon) : host);
    const auto address = [&web](const nlohmann::json &cam, const char *key) {
        const auto it = cam.find(key);
        if (it == cam.end() || !it->is_string() || it->get<std::string>().empty())
            return std::string();
        std::string url = it->get<std::string>();
        if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0)
            url = web + (url.front() == '/' ? "" : "/") + url;
        return url;
    };
    for (const auto &cam : *cams) {
        if (!cam.is_object() || !cam.value("enabled", true))
            continue;
        found = {address(cam, "snapshot_url"), address(cam, "stream_url")};
        const auto service = cam.find("service");
        if (service != cam.end() && service->is_string() && service->get<std::string>().find("webrtc") != std::string::npos)
            found.stream = web + "/webcam/stream.mjpg"; // its stream address is a WebRTC one; this is the MJPEG beside it
        if (!found.snapshot.empty() || !found.stream.empty())
            return found;
    }
    return CameraAddresses();
}

} // namespace Fleet

} // namespace Slic3r
