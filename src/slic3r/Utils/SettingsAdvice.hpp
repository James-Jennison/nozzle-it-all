#pragma once

#include <string>
#include <vector>

namespace Slic3r {
class DynamicPrintConfig;
namespace Printability { struct Finding; }
namespace SettingsAdvice {

// Settings advice before slicing (NIA Phase 9 item 1): the plate, the likely problems read from its shape and a fixed
// list of process settings with their values, sent to the AI service the person chose (Preferences > AI services),
// which may propose changes to those settings only, each with a reason. This part builds the text the person sees
// before anything is sent and checks the answer; it sends nothing and changes nothing. No wxWidgets dependency, so it
// is unit-tested directly. The changes it accepts are applied, if the person chooses, by the print goals window as
// the objects' own settings in one Undo step.

/// The process settings the advice may change: scalar ones only (per-extruder lists such as speeds are left out).
const std::vector<std::string> &keys();

/// At most this many changes are taken from an answer; any further ones are dropped.
constexpr size_t kMaxChanges = 5;
/// Bounds on reading an answer, whatever comes back: the bytes read, how deep an object may nest, how many candidate
/// objects are parsed and how many places where one may start are examined.
constexpr size_t kMaxReplyBytes = 64 * 1024;
constexpr int    kMaxDepth      = 16;
constexpr size_t kMaxCandidates = 32;
constexpr size_t kMaxScans      = 256;

struct Setting
{
    std::string key;
    std::string label;   ///< the setting's name as the app shows it, in English
    std::string value;   ///< as the configuration writes it
    std::string allowed; ///< what it may be set to: the choices, or the range and unit
    bool        varies = false; ///< the plate's objects print it with different values; value is then the process's
                                ///< for objects without their own, or empty when every object has its own
};

struct Plate
{
    std::string              printer;   ///< printer preset name
    double                   nozzle = 0.4;
    double                   min_layer = 0., max_layer = 0.; ///< the printer's layer height range; 0 when not known
    std::string              process;   ///< process preset name
    std::vector<std::string> filaments; ///< one line per filament in use: preset name and type
    std::vector<std::string> objects;   ///< one line per object on the plate: name and size
    std::vector<std::string> findings;  ///< the likely problems, one line each, in English
    std::vector<Setting>     settings;
};

/// A likely problem as one English line for the prompt, *name* being its object's name.
std::string finding_text(const Printability::Finding &finding, const std::string &name);

/// The settings in keys() that *config* has, with their values and what each may be set to.
std::vector<Setting> settings_of(const DynamicPrintConfig &config);

/// The whole prompt: how to answer, the plate and the settings.
std::string prompt(const Plate &plate);
/// The prompt's list of settings, with their values and what each may be set to (also used by failure diagnosis).
std::string settings_section(const Plate &plate);

/// At most *limit* bytes of *s*, never cutting a UTF-8 character.
std::string clipped(std::string s, size_t limit);

struct Change
{
    std::string key;
    std::string label;
    std::string now;      ///< as the configuration writes it; empty when the plate's objects print it differently
    std::string proposed; ///< as the configuration writes it
    std::string reason;
};

struct Advice
{
    bool                ok = false; ///< an answer of the expected form was found
    std::string         summary;
    std::vector<Change> changes;
    size_t              dropped = 0; ///< proposals not taken: an unknown setting, a value it cannot take, the same value, no reason, a repeat, or past kMaxChanges
};

/// Reads the answer: the first JSON object with "summary" and "suggestions" in *reply*; each suggestion is checked
/// against *plate*'s settings (only those, a value the setting can take and that differs from the current one).
Advice parse(const std::string &reply, const Plate &plate);

}} // namespace Slic3r::SettingsAdvice
