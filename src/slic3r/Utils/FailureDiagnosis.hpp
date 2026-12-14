#pragma once

#include <string>

#include "slic3r/Utils/SettingsAdvice.hpp"

namespace Slic3r {
class DynamicPrintConfig;
namespace FailureDiagnosis {

// Failure diagnosis after a print (NIA Phase 9 item 2): what is known about one job of the app's own (what the printer
// reported, the person's verdict and words, the settings the file was sliced with, and a photo if the person adds one)
// is sent to the AI service the person chose, which names the likely causes and may propose changes to the same
// settings as settings advice, checked by SettingsAdvice::parse. This part reads the job's file and builds the text the
// person sees before anything is sent; it sends nothing and changes nothing. No wxWidgets dependency.

/// The settings the slicer wrote into a G-code file's configuration block ("; key = value" lines between
/// "; CONFIG_BLOCK_START" and "; CONFIG_BLOCK_END"); settings the app does not know, and values it cannot read, are
/// skipped. False when *text* holds no such block.
bool config_of(const std::string &text, DynamicPrintConfig &out);
/// The same from the last 4 MB of the file at *path*, where the slicer writes the block. False when the file cannot be
/// read or has no block.
bool config_of_file(const std::string &path, DynamicPrintConfig &out);

/// The pixel size a picture says it has, read from the start of the file (PNG, JPEG, BMP, WebP) without decoding it,
/// so a picture too large to decode can be refused first. False when the bytes are none of those or are cut short.
bool picture_size(const std::string &head, int &width, int &height);
/// The same for a file: its first megabyte.
bool picture_size_of_file(const std::string &path, int &width, int &height);

/// The printer, process, nozzle, layer range and settings of SettingsAdvice::keys() as a configuration read by config_of
/// gives them, for the prompt and for checking the answer. Objects, findings and filaments are left empty.
SettingsAdvice::Plate plate_of(const DynamicPrintConfig &config);

struct Case
{
    std::string           file_name;
    std::string           reported;       ///< what the printer reported at the end, in English: "finished", "cancelled", "failed"...
    std::string           message;        ///< the last message recorded with the job, if any
    std::string           verdict;        ///< the person's: "success", "partial", "failed", or empty when not judged
    double                progress = -1.; ///< how far the printer showed it got, 0 to 1; -1 when not known
    double                fed_part = -1.; ///< the part of the file's filament the printer says was fed, 0 to 1; -1 when not known
    long long             minutes  = -1;  ///< how long it ran by the printer's own record; -1 when not known
    std::string           estimated_time; ///< the slicer's estimate, as written
    std::string           words;          ///< what the person wrote about it; may be empty
    bool                  photo = false;  ///< a photo of the print goes with the text
    bool                  settings_known = false; ///< the file the job sent was kept and its settings read
    bool                  first_layer = false; ///< the photo is of the first layer, taken by the printer's camera as the second began (item 8)
    SettingsAdvice::Plate plate;          ///< printer, process, filaments in use, settings as sliced
};

/// The whole prompt: how to answer, what happened and the settings it was sliced with.
std::string prompt(const Case &c);

}} // namespace Slic3r::FailureDiagnosis
