#include "FleetStatus.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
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
    if (const nlohmann::json *nozzle = object("extruder")) {
        reading.nozzle        = number(*nozzle, "temperature");
        reading.nozzle_target = number(*nozzle, "target");
    }
    if (const nlohmann::json *bed = object("heater_bed")) {
        reading.bed        = number(*bed, "temperature");
        reading.bed_target = number(*bed, "target");
    }
}

bool heating(const Reading &reading)
{
    const auto short_of = [](double now, double target) { return now >= 0. && target > 0. && now < target - 2.; };
    return short_of(reading.nozzle, reading.nozzle_target) || short_of(reading.bed, reading.bed_target);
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
