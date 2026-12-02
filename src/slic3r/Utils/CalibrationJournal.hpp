#pragma once

#include <string>
#include <vector>

namespace Slic3r {

/// The calibration tests the app generated and what a person read from each printed test. A test and its results
/// are linked by the test's id, so that what was tried, what was printed, what was read and what was saved stay
/// together. Kept in one file in the app's data folder.
namespace CalibrationJournal {

enum class Kind { FlowRatio, PressureAdvance, Temperature, MaxVolumetricSpeed, Retraction, Cornering, InputShapingFreq, InputShapingDamp, VFA };

/// The name a kind is written with in the file.
const char *kind_name(Kind kind);
bool        kind_from_name(const std::string &name, Kind &kind);
/// The filament setting a result of this kind changes; empty for a kind whose result is kept on record only.
std::string filament_setting(Kind kind);

struct Test
{
    std::string id;               ///< unique, set by add_test()
    Kind        kind = Kind::FlowRatio;
    std::string at;               ///< local time it was generated, "YYYY-MM-DD HH:MM"
    std::string printer_preset;
    std::string filament_preset;
    double      start = 0., end = 0., step = 0.; ///< the range tried; all 0 when the test has none
    int         pass  = 0;                       ///< flow ratio: the pass (1 or 2); 0 otherwise
};

struct Result
{
    std::string test_id;
    std::string at;
    std::string setting;          ///< the filament setting, or empty when only recorded
    std::string value;            ///< what the person read, as typed
    std::string before;           ///< the setting's value in the preset before, as preset files write it
    std::string saved_to;         ///< the filament preset it was saved to; empty when not saved
    std::string note;
};

struct Journal
{
    std::vector<Test>   tests;
    std::vector<Result> results;

    /// Reads *path*. A file that is missing gives an empty journal; one that cannot be read gives an empty
    /// journal and sets *damaged*.
    static Journal load(const std::string &path, bool *damaged = nullptr);
    /// Writes *path* whole, through a file beside it; false when it could not.
    bool save(const std::string &path) const;

    /// Adds *test* with a new id, which it returns.
    std::string add_test(Test test);
    const Test *find_test(const std::string &id) const;
    /// The results of one test, oldest first.
    std::vector<const Result *> results_of(const std::string &test_id) const;
};

/// The file in *data_dir*.
std::string journal_path(const std::string &data_dir);

/// Moves a record that could not be read out of the way, to "<path>.unreadable-<n>" with the first n not in use, so
/// no earlier kept record is replaced. True when it is moved (or there is nothing at *path*); false when it is still
/// there, and must then not be written over.
bool set_aside(const std::string &path);

} // namespace CalibrationJournal
} // namespace Slic3r
