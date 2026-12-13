#pragma once

#include <string>
#include <vector>

namespace Slic3r {

class DynamicPrintConfig;

/// One plate sliced for several printer setups, to compare them before choosing where to print. Each setup is
/// sliced by the app's own command-line slicer on a copy of the project; nothing in the open project changes.
namespace SetupCompare {

/// What a sliced G-code file says about itself, as the slicer writes it at the top and the end of the file.
struct Estimate
{
    bool                ok = false;    ///< the time and the total material were found
    std::string         time;          ///< as written, e.g. "1h 55m 56s"
    double              total_g = 0.;
    std::vector<double> filament_g;    ///< per filament, in the project's order
    int                 filament_changes = -1; ///< -1: not written
    double              flush_g = -1.;         ///< material purged; -1: the slicer wrote none for this printer
};

/// Reads *path*'s head and its last 512 KB. A missing file, or one without the figures, gives ok == false.
Estimate read_gcode(const std::string &path);
/// The same from text, for the head and the tail of a file.
Estimate read_gcode_text(const std::string &text);

/// Seconds in a time as the slicer writes it ("1d 2h 3m 4s", "55m 56s", "12s"); -1 when it is not of that form.
double seconds_of(const std::string &time);

/// What one print costs, from the slicer's estimate: the filament by weight, the electricity the printer draws for the
/// print time, and the printer's own cost per hour (its "Time cost" setting). Each is 0 where its figure is 0.
struct Cost
{
    double filament    = 0.;
    double electricity = 0.;
    double machine     = 0.;
    double total() const { return filament + electricity + machine; }
};
/// *cost_per_kg* per filament in the estimate's order (the last repeated where there are fewer); *watts* the printer's
/// average draw while printing, *price_kwh* the price of a kilowatt-hour, *per_hour* the printer's time cost.
Cost cost_of(const Estimate &estimate, const std::vector<double> &cost_per_kg, double watts, double price_kwh, double per_hour);

/// The settings whose values differ between two process configurations, sorted by key, including
/// settings only one of them has; names, inheritance and other bookkeeping left out.
std::vector<std::string> differing_settings(const DynamicPrintConfig &a, const DynamicPrintConfig &b);

/// What the slicer said about the run besides the file: its failure, and its warnings. It writes them to
/// result.json in the output folder on Linux only; elsewhere only the warning lines it printed are known.
struct Outcome
{
    bool                     result_file = false; ///< result.json was there to read
    int                      return_code = 0;
    std::string              error;
    std::vector<std::string> warnings;
};
/// *json* is result.json's text, *printed* what the slicer wrote to its error output.
Outcome read_outcome(const std::string &json, const std::string &printed);

/// The command line for one setup: the app's own slicer on *project*, writing into *outdir*. Preset files as the
/// app keeps them; filaments in the project's order.
std::vector<std::string> slicer_arguments(const std::string &project, const std::string &outdir, const std::string &datadir, const std::string &printer_file,
                                          const std::string &process_file, const std::vector<std::string> &filament_files);

/// The app's own executable to run the command-line slicer with: the AppImage when run from one.
std::string self_executable();

/// A complete settings file the command-line slicer reads without the app's preset folders: *config* already holds the
/// inherited values. Post-processing scripts are left out: a comparison never runs a person's scripts.
bool write_config(const DynamicPrintConfig &config, const std::string &name, const char *type, const std::string &path);

} // namespace SetupCompare
} // namespace Slic3r
