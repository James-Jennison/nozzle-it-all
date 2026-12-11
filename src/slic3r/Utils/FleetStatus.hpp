#ifndef slic3r_FleetStatus_hpp_
#define slic3r_FleetStatus_hpp_

#include <nlohmann/json.hpp>

#include <string>

namespace Slic3r {

/// Where a printer stands among several: the rule behind the cards of the Printers view. No wxWidgets or
/// network dependency, so it is unit-tested directly. It only sorts what was read; it sends nothing.
namespace Fleet {

/// The groups of the Printers view, in the order they are shown.
enum class Band {
    NeedsAttention, ///< answered, and something waits for a person
    Printing,
    Ready,
    Offline,       ///< no address, or nothing answered there
    NotMonitored   ///< something answered that is not a Moonraker printer; its state is not read here
};

enum class Reason {
    None,
    NoAddress,
    NoAnswer,
    NotMoonraker,
    FirmwareNotReady, ///< Klippy is not ready; *firmware_message* says why
    PrintError,       ///< the last print ended in an error
    Paused,
    StartOpen         ///< a job sent from this app has a Start whose outcome is not settled
};

/// One read of one printer. Anything not known stays false or empty.
struct Reading
{
    bool        has_address = false;
    bool        reached     = false; ///< something answered HTTP at the address
    bool        moonraker   = false; ///< the answer was a Moonraker status with a print state
    bool        ready       = false; ///< webhooks.state is "ready"
    std::string firmware_message;    ///< webhooks.state_message when not ready
    std::string print_state;         ///< print_stats.state: "printing", "paused", "standby", "complete", "cancelled", "error"
    std::string filename;
    double      progress = 0.;       ///< 0..1
    bool        start_open = false;  ///< from this app's job journal, not from the printer
    /// The first nozzle's heater (Klipper's "extruder") and the bed's, in °C; -1 when the printer did not say, or gave
    /// something that is no temperature (not a number, below 0 or above 1000 °C). An unknown value is never shown.
    double      nozzle = -1., nozzle_target = -1., bed = -1., bed_target = -1.;
};

/// A heater is still coming up to the temperature it was given: its temperature and target are known, the target is
/// set and the heater is more than 2 °C short of it.
bool heating(const Reading &reading);

/// How a card shows a printer (the Printers view's living cards, Phase 8A A2). Presentation only: it is decided from
/// the verdict and what was read, and changes nothing about the groups.
enum class Look {
    Offline,  ///< offline, not monitored or not read yet
    Ready,
    Heating,  ///< a heater is coming up to temperature (and no print has made progress yet)
    Printing, ///< progress ring
    Done,     ///< the last print completed
    NeedsYou  ///< the verdict's Needs attention
};


struct Verdict
{
    Band   band   = Band::Offline;
    Reason reason = Reason::NoAddress;
};

Look look(const Reading &reading, const Verdict &verdict);

/// Fills the printer's part of a Reading from the "status" object of Moonraker's
/// printer/objects/query?webhooks&print_stats&virtual_sdcard. *moonraker* stays false unless the print state is there.
void read_status(const nlohmann::json &status, Reading &reading);

/// The group a printer belongs to and why. A printer that needs a person is never shown as Printing or Ready.
Verdict classify(const Reading &reading);

/// Where a printer's camera serves a still picture and where a stream this application can read (MJPEG).
struct CameraAddresses
{
    std::string snapshot, stream; ///< each empty when there is none
};
/// The printer's first enabled camera, from the body of Moonraker's answer to /server/webcams/list. *host* is
/// the printer's address as the preset has it. An address in the list may be a path; it is then on the
/// printer's web port: the preset's port, or the scheme's when the preset names Moonraker's own (7125). A camera played by WebRTC (the Snapmaker U1's) cannot be read here; such a camera
/// service also serves an MJPEG stream at /webcam/stream.mjpg, the one the Monitor side falls back on, and
/// that is the stream given.
CameraAddresses camera_addresses(const std::string &list_body, const std::string &host);

} // namespace Fleet

} // namespace Slic3r

#endif // slic3r_FleetStatus_hpp_
