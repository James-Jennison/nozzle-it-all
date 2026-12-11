#include <catch2/catch_all.hpp>

#include "slic3r/Utils/FleetStatus.hpp"

#include <nlohmann/json.hpp>

using namespace Slic3r;
using Fleet::Band;
using Fleet::Reason;

namespace {

Fleet::Reading printer(const char *print_state, const char *firmware = "ready")
{
    Fleet::Reading reading;
    reading.has_address = reading.reached = true;
    Fleet::read_status({{"webhooks", {{"state", firmware}, {"state_message", "MCU shutdown"}}},
                        {"print_stats", {{"state", print_state}, {"filename", "part.gcode"}}},
                        {"virtual_sdcard", {{"progress", 0.25}}}},
                       reading);
    return reading;
}

} // namespace

TEST_CASE("A printer is sorted by what it reports, and one that needs a person is never shown as printing or ready", "[Fleet]")
{
    CHECK(Fleet::classify(Fleet::Reading{}).band == Band::Offline);
    CHECK(Fleet::classify(Fleet::Reading{}).reason == Reason::NoAddress);

    Fleet::Reading silent;
    silent.has_address = true;
    CHECK(Fleet::classify(silent).band == Band::Offline);
    CHECK(Fleet::classify(silent).reason == Reason::NoAnswer);

    // Something answers, but not with a Moonraker status: its state is not guessed.
    Fleet::Reading other = silent;
    other.reached        = true;
    CHECK(Fleet::classify(other).band == Band::NotMonitored);
    Fleet::read_status(nlohmann::json::object(), other);
    CHECK(Fleet::classify(other).band == Band::NotMonitored);
    Fleet::read_status({{"webhooks", {{"state", "ready"}}}}, other);
    CHECK(Fleet::classify(other).band == Band::NotMonitored);

    CHECK(Fleet::classify(printer("printing")).band == Band::Printing);
    CHECK(printer("printing").progress == 0.25);
    CHECK(printer("printing").filename == "part.gcode");
    for (const char *state : {"standby", "complete", "cancelled"}) {
        CHECK(Fleet::classify(printer(state)).band == Band::Ready);
        CHECK(Fleet::classify(printer(state)).reason == Reason::None);
    }
    CHECK(Fleet::classify(printer("paused")).band == Band::NeedsAttention);
    CHECK(Fleet::classify(printer("paused")).reason == Reason::Paused);
    CHECK(Fleet::classify(printer("error")).reason == Reason::PrintError);

    // The firmware not being ready outranks the print state, and its message is kept.
    for (const char *state : {"printing", "standby", "paused"}) {
        const Fleet::Reading down = printer(state, "shutdown");
        CHECK(Fleet::classify(down).band == Band::NeedsAttention);
        CHECK(Fleet::classify(down).reason == Reason::FirmwareNotReady);
        CHECK(down.firmware_message == "MCU shutdown");
    }
    CHECK(printer("printing").firmware_message.empty());

    // A Start of ours whose outcome is open outranks everything the printer says.
    for (const char *state : {"printing", "standby", "paused", "error"}) {
        Fleet::Reading held = printer(state);
        held.start_open     = true;
        CHECK(Fleet::classify(held).band == Band::NeedsAttention);
        CHECK(Fleet::classify(held).reason == Reason::StartOpen);
    }
    // Also when the printer does not answer now: the open Start still waits for a person.
    silent.start_open = true;
    CHECK(Fleet::classify(silent).band == Band::NeedsAttention);
    CHECK(Fleet::classify(silent).reason == Reason::StartOpen);

    // The groups are shown in this order.
    CHECK(int(Band::NeedsAttention) < int(Band::Printing));
    CHECK(int(Band::Printing) < int(Band::Ready));
    CHECK(int(Band::Ready) < int(Band::Offline));
    CHECK(int(Band::Offline) < int(Band::NotMonitored));
}

TEST_CASE("A card's camera is the printer's first enabled camera, by an address this application can read", "[FleetStatus]")
{
    using Slic3r::Fleet::camera_addresses;
    // A camera server on its own port, whole addresses.
    auto camera = camera_addresses(R"({"result": {"webcams": [{"name": "webcam", "enabled": true, "service": "mjpegstreamer",
        "stream_url": "http://192.168.1.114:8080/stream", "snapshot_url": "http://192.168.1.114:8080/snapshot"}]}})", "192.168.1.114");
    CHECK(camera.stream == "http://192.168.1.114:8080/stream");
    CHECK(camera.snapshot == "http://192.168.1.114:8080/snapshot");
    // Paths are on the printer's web port, whatever port the preset names for Moonraker.
    camera = camera_addresses(R"({"result": {"webcams": [{"name": "off", "enabled": false, "stream_url": "/other/stream"},
        {"name": "cam", "stream_url": "/webcam/?action=stream", "snapshot_url": "webcam/?action=snapshot"}]}})", "192.168.1.50:7125");
    CHECK(camera.stream == "http://192.168.1.50/webcam/?action=stream");
    CHECK(camera.snapshot == "http://192.168.1.50/webcam/?action=snapshot");
    // A WebRTC camera, as a Snapmaker U1 lists it: the MJPEG stream beside it is the one a card can read.
    camera = camera_addresses(R"({"result": {"webcams": [{"name": "u1", "enabled": true, "service": "webrtc-camerastreamer",
        "stream_url": "/webcam/webrtc", "snapshot_url": "/webcam/snapshot.jpg"}]}})", "192.168.1.243");
    CHECK(camera.stream == "http://192.168.1.243/webcam/stream.mjpg");
    CHECK(camera.snapshot == "http://192.168.1.243/webcam/snapshot.jpg");
    // A web server on a port of its own keeps it, for a path and for the stream beside a WebRTC camera.
    camera = camera_addresses(R"({"result": {"webcams": [{"name": "cam", "stream_url": "/webcam/?action=stream"}]}})", "192.168.1.50:8080");
    CHECK(camera.stream == "http://192.168.1.50:8080/webcam/?action=stream");
    camera = camera_addresses(R"({"result": {"webcams": [{"name": "u1", "service": "webrtc-camerastreamer", "stream_url": "/webcam/webrtc"}]}})", "127.0.0.1:47225");
    CHECK(camera.stream == "http://127.0.0.1:47225/webcam/stream.mjpg");
    // No camera, or no list.
    CHECK(camera_addresses(R"({"result": {"webcams": []}})", "192.168.1.50").stream.empty());
    CHECK(camera_addresses("not json", "192.168.1.50").stream.empty());
}

TEST_CASE("A card shows heating, printing, done and needs-you from what the printer reports", "[Fleet]")
{
    using Fleet::Look;
    const auto look_of = [](const Fleet::Reading &reading) { return Fleet::look(reading, Fleet::classify(reading)); };

    Fleet::Reading idle = printer("standby");
    CHECK(look_of(idle) == Look::Ready);
    CHECK_FALSE(Fleet::heating(idle));

    // The nozzle's target is set and it is more than 2 °C short of it: heating. At the target it is not.
    Fleet::Reading warming = idle;
    Fleet::read_status({{"extruder", {{"temperature", 150.}, {"target", 210.}}}, {"heater_bed", {{"temperature", 60.}, {"target", 60.}}}}, warming);
    REQUIRE(warming.heaters.size() == 2);
    CHECK(Fleet::heating(warming));
    CHECK(look_of(warming) == Look::Heating);
    Fleet::read_status({{"extruder", {{"temperature", 209.}, {"target", 210.}}}}, warming);
    CHECK_FALSE(Fleet::heating(warming));

    // A print that has not moved yet while it heats shows heating; once it has progress, the ring.
    Fleet::Reading printing = printer("printing");
    Fleet::read_status({{"extruder", {{"temperature", 100.}, {"target", 210.}}}, {"virtual_sdcard", {{"progress", 0.}}}}, printing);
    CHECK(look_of(printing) == Look::Heating);
    Fleet::read_status({{"virtual_sdcard", {{"progress", 0.4}}}}, printing);
    CHECK(look_of(printing) == Look::Printing);

    CHECK(look_of(printer("complete")) == Look::Done);
    CHECK(look_of(printer("cancelled")) == Look::Ready);
    CHECK(look_of(printer("paused")) == Look::NeedsYou);
    CHECK(look_of(printer("standby", "shutdown")) == Look::NeedsYou);
    CHECK(look_of(Fleet::Reading{}) == Look::Offline);

    // A temperature the printer reports out of reason is unknown, never taken as 0, so it cannot make a card heat.
    Fleet::Reading odd = idle;
    Fleet::read_status({{"extruder", {{"temperature", -40.}, {"target", "hot"}}}}, odd);
    REQUIRE(odd.heaters.size() == 1);
    CHECK(odd.heaters[0].temperature == -1.);
    CHECK(odd.heaters[0].target == -1.);
    Fleet::read_status({{"extruder", {{"temperature", -40.}, {"target", 210.}}}}, odd);
    CHECK_FALSE(Fleet::heating(odd));
    Fleet::read_status({{"extruder", {{"temperature", 5000.}, {"target", 210.}}}}, odd);
    CHECK_FALSE(Fleet::heating(odd));
    // A printer that does not report a heater has none on its card.
    CHECK(idle.heaters.empty());
}

TEST_CASE("Every heater the printer lists is read, so a card heats when any nozzle does", "[Fleet]")
{
    // A four-toolhead printer lists its heaters; the next read asks for each.
    Fleet::Reading u1 = printer("standby");
    Fleet::read_status({{"heaters", {{"available_heaters", {"heater_bed", "extruder", "extruder1", "extruder2", "extruder3"}}}}}, u1);
    REQUIRE(u1.available_heaters.size() == 5);
    const std::string query = Fleet::status_query(u1.available_heaters);
    for (const char *name : {"&heaters", "&extruder&", "&extruder1", "&extruder2", "&extruder3", "&heater_bed"})
        CHECK(query.find(name) != std::string::npos);
    // Before any list is known, the first nozzle and the bed are asked for.
    CHECK(Fleet::status_query({}) == "webhooks&print_stats&virtual_sdcard&heaters&extruder&heater_bed");
    // A name with a space is escaped; one with anything else is not asked for.
    CHECK(Fleet::status_query({"heater_generic chamber", "x&y"}).find("&heater_generic%20chamber") != std::string::npos);
    CHECK(Fleet::status_query({"x&y"}).find("x") == std::string::npos);

    // T1 idle, T3 and T4 heating: the card heats, and the heaters are in nozzle order, then the bed.
    Fleet::read_status({{"extruder", {{"temperature", 27.}, {"target", 0.}}},
                        {"extruder2", {{"temperature", 30.}, {"target", 220.}}},
                        {"extruder3", {{"temperature", 150.}, {"target", 210.}}},
                        {"extruder1", {{"temperature", 26.}, {"target", 0.}}},
                        {"heater_bed", {{"temperature", 25.}, {"target", 0.}}}},
                       u1);
    REQUIRE(u1.heaters.size() == 5);
    CHECK(u1.heaters[0].name == "extruder");
    CHECK(u1.heaters[1].name == "extruder1");
    CHECK(u1.heaters[2].name == "extruder2");
    CHECK(u1.heaters[3].name == "extruder3");
    CHECK(u1.heaters[4].name == "heater_bed");
    CHECK_FALSE(Fleet::heating(u1.heaters[0]));
    CHECK(Fleet::heating(u1.heaters[2]));
    CHECK(Fleet::heating(u1.heaters[3]));
    CHECK(Fleet::heating(u1));
    CHECK(Fleet::look(u1, Fleet::classify(u1)) == Fleet::Look::Heating);

    CHECK(Fleet::heater_label("extruder") == "T1");
    CHECK(Fleet::heater_label("extruder2") == "T3");
    CHECK(Fleet::heater_label("heater_bed") == "bed");
    CHECK(Fleet::heater_label("heater_generic chamber") == "chamber");
}
