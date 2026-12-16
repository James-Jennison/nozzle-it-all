#ifndef slic3r_U1JobJournal_hpp_
#define slic3r_U1JobJournal_hpp_

#include <nlohmann/json.hpp>

#include <boost/filesystem/path.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

/// Durable record of every job sent to a Snapmaker U1 over the LAN, and the
/// rules that decide whether a job may be sent or started.
///
/// Each confirmed send gets an identity and one small JSON file under
/// data_dir()/u1_jobs. The record is written and synced to disk *before* the
/// Start is sent, so a crash or a lost reply can never lead to a second Start:
/// a job whose Start was sent but not confirmed keeps its printer held until
/// the printer's own state, or a person, settles what happened.
///
/// No wxWidgets or network dependency, so it is unit-tested directly.
namespace U1Jobs {

enum class State {
    Uploading,
    Verifying,        ///< reading the file back from the printer
    Starting,         ///< Start recorded as sent, reply pending
    StartUnconfirmed, ///< reply lost; reconciling against the printer
    Held,             ///< reply lost and the printer does not show this job; needs a person
    Printing,
    Uploaded,         ///< verified on the printer, no Start requested
    Completed,
    Cancelled,
    Failed,
    /// The Start was sent, this job's file never showed as running, and when the wait for it ended the printer
    /// was running another file. The printer has answered what Held leaves to a person: this job did not start.
    /// It does not hold the printer and it is not a print that ran and stopped.
    OtherPrint
};

/// Where a job came from: the project and plate that were sliced, and which state of the project.
struct Origin
{
    std::string file_name;          ///< the name the user gave the print, before the job's own suffix
    std::string project;            ///< path of the project file; empty for a project never saved
    long long   project_saved_ms = 0; ///< when that file was last written; 0 when there is none
    bool        project_changed = false; ///< the project had changes that were not in the file
    int         plate = 0;          ///< 1-based; 0 when unknown
    std::string plate_name;
    /// The job whose prepared file was sent again to make this one; empty for a job sliced and sent.
    std::string reprint_of;
    /// The saved version of the project kept when this was sent (ProjectVersions); empty when none was kept.
    std::string version;
    /// What the plate was sliced with, as the send dialog showed it; indexed by slicer filament.
    struct Filament
    {
        bool        used = false;
        std::string name;
        std::string type;
        std::string color;
        double      grams = 0.;
    };
    std::vector<Filament> filaments;
    std::string           estimated_time;
};

struct Job
{
    std::string id;              ///< UUID minted when the send is confirmed
    std::string printer;         ///< host[:port] of the printer it was sent to
    std::string sha256;          ///< of the prepared file
    std::string uploaded_sha256; ///< of the file read back from the printer
    /// Of the file as it was handed over, when that is not the file that was sent: a file whose tool numbers
    /// were rewritten for the slots chosen (sha256 is then of the rewritten file), or one released from the
    /// queue. Empty otherwise.
    std::string source_sha256;
    std::string remote_path;     ///< name on the printer; unique to this job
    std::string message;
    std::uintmax_t bytes = 0;
    bool        start = false;
    bool        start_sent = false;
    bool        recovered_from_lost_ack = false;
    Origin      origin;
    /// The person's own verdict on the print, apart from what the machine reported:
    /// "success", "partial", "failed", or empty while not judged.
    std::string assessment;
    /// The print notebook (NIA Phase 9 item 7): the person's notes, tags such as "stringing" or "perfect", and the file
    /// names of photos kept on this computer under photos_dir(). Shared with the companion app through the record; the
    /// photos themselves stay here. Bounded by kMaxNoteChars, kMaxTags (kMaxTagChars each) and kMaxPhotos.
    std::string              notes;
    std::vector<std::string> tags;
    std::vector<std::string> photos;
    /// The AI service's observation of the first-layer photo (item 8), when the person asked for one; kept apart from
    /// the person's own notes. At most kMaxNoteChars bytes.
    std::string              observation;
    State       state = State::Uploading;
    std::vector<int> toolhead_map;
    /// Per filament, the number of the spool the person had recorded in the toolhead or slot the filament was
    /// sent to print from, as the spool list stood when the job was sent; 0 where none was recorded. Empty for a
    /// job recorded before this was kept.
    std::vector<int> spools;
    long long   created_ms = 0;
    /// For a job that ended before its end (cancelled or failed): the last progress, 0 to 1, the printer showed for
    /// this job's own file while the watcher followed it. 0 when none was seen (and for records written before it
    /// was kept).
    double      progress = 0.;
    /// For a job that ended: the part of the file's filament the printer's own history says was fed (its
    /// "filament_used" over the file's "filament_total"), 0 to 1. -1 while the printer has not said.
    double      fed_part = -1.;
    /// When the print began and ended, by the printer's own job history. 0 while unknown: a time is
    /// never taken from this computer's clock.
    long long   started_ms = 0;
    long long   ended_ms = 0;
    /// State changes and decisions in order, with the time each was recorded.
    std::vector<std::pair<std::string, long long>> events;

    /// True while the Start may have run and nothing has settled it.
    bool unresolved() const { return start_sent && (state == State::Starting || state == State::StartUnconfirmed || state == State::Held); }
};

const char *state_name(State state);
std::string new_id();
long long   now_ms();

/// Where the records live. Tests point this at a scratch folder; empty restores data_dir()/u1_jobs.
void set_journal_dir_for_tests(const boost::filesystem::path &dir);

/// "host[:port]" from a URL or address, lower case, no scheme or path.
std::string printer_key(const std::string &address);
/// Same printer when the keys match, or the hosts match and both ports are among
/// "none", 80 and 7125: a U1 answers on its web proxy and on Moonraker's own port.
bool same_printer(const std::string &a, const std::string &b);

/// Name on the printer for *requested*: the file's own name and the first 8 characters of the job id (a random
/// UUID), so no other job, earlier or later, has the same name. No digest (the Owner, 2026-12-10: "I don't need the
/// hash mark sent with every print"); the upload is checked against the digest separately.
std::string remote_name(const std::string &requested, const std::string &job_id);
/// True when *reported* (print_stats.filename) is this job's file. Moonraker
/// may report the path with or without its folder.
bool        is_job_file(const Job &job, const std::string &reported);
/// How many reads in a row, the last of them the last read of the wait, must show the same other file running.
constexpr int OTHER_PRINT_READS = 3;
/// Kept through the wait that directly follows a Start, one saw() for each read of the printer in order. It tells
/// what a job whose own file never showed as running is recorded as when that wait ends: OtherPrint only when the
/// last OTHER_PRINT_READS reads all showed the printer printing or paused on one and the same file that is not
/// this job's; otherwise Held. One read is not enough: a printer can name the file of its last print for a moment
/// while a new one takes hold. A read with no answer, with another state, with no file name or with this job's
/// own file starts the count again. It is for that wait only: hours later the same readings would say nothing,
/// because this job could have run and ended in between. And it is for printers that refuse a Start while they
/// print (the Snapmaker U1, Klipper through Moonraker); a printer that queues a Start must not be judged by it.
struct OtherPrintWatch
{
    std::string file;
    int         reads = 0;
    void  saw(const Job &job, const std::string &state, const std::string &filename);
    State verdict() const { return reads >= OTHER_PRINT_READS ? State::OtherPrint : State::Held; }
};
/// The other file's name for a person to read: without its folder.
std::string file_leaf(const std::string &reported);

/// Sets the state, appends it to the events and writes the record to disk
/// (unique temp file, sync, rename, directory sync). On failure *job* is left
/// unchanged and false is returned: memory never runs ahead of the disk.
bool save(Job &job, State state, const std::string &message = {});

/// Re-reads job *id* from disk, lets *change* edit it, and saves it, all under
/// one lock, so two threads cannot overwrite each other's update. *change*
/// returns the new state, or nullopt to leave the record alone.
std::optional<Job> update(const std::string &id, const std::function<std::optional<State>(Job &)> &change, const std::string &message = {},
                          const std::string &event = {});

/// All readable records, oldest first. Files in the folder that look like
/// records but cannot be trusted are listed in *unreadable*, never guessed at.
std::vector<Job> load_all(std::vector<std::string> *unreadable = nullptr);
/// Newest job sent to *printer* whose file *reported_filename* is.
std::optional<Job> find(const std::string &printer, const std::string &reported_filename);
/// Jobs recorded as printing: the ones whose outcome is still to be read from the printer.
std::vector<Job> printing();

/// What the jobs say about one plate of a project. What the machine reported and what a person judged are
/// counted apart: a print the printer finished is not thereby one a person accepted.
struct PlateProgress
{
    int plate    = 0; ///< 1-based
    int waiting  = 0; ///< sent and not printing yet, or its Start not settled
    int printing = 0;
    int printed  = 0; ///< the printer reported the print complete
    int stopped  = 0; ///< cancelled, or failed on the printer or on the way to it
    int accepted = 0; ///< a person judged the print a success
    int rejected = 0; ///< a person judged it partial or failed
};
/// When the folder of job records last changed (a record written, added or removed), in milliseconds;
/// 0 while there is none. For a reader that keeps what it read until something changes.
long long journal_changed_ms();
/// Goes up with every record this process writes. With journal_changed_ms(), which also sees another
/// process's writes, it tells a reader that what it read may be out of date.
unsigned long long journal_generation();
/// Per plate of the project file *project*, in plate order, counted over *jobs*. Jobs of other projects, of
/// a project never saved and of an unknown plate are left out; so are all jobs when *project* is empty.
/// A job is counted on the plate number it was sent from.
std::vector<PlateProgress> plate_progress(const std::vector<Job> &jobs, const std::string &project);

/// What a printer's own record says about a job.
struct PrinterRecord
{
    std::optional<State> outcome; ///< Completed, Cancelled or Failed; empty while the printer still shows it running
    long long started_ms = 0;     ///< 0 when the record gives no time
    long long ended_ms   = 0;
    double    fed_part   = -1.;   ///< as Job::fed_part; -1 when the record does not give it
    double    progress   = -1.;   ///< the last progress seen while it printed, kept with an outcome; -1 when none
};
/// Reads *status* (Moonraker print_stats, as U1LanPrintHost queries it). An outcome is returned only when
/// the printer shows this job's own file as complete, cancelled or failed. Another file, no file or a
/// state it does not name gives nothing: the job's outcome is then unknown, not assumed.
std::optional<State> outcome_from_status(const Job &job, const nlohmann::json &status);
/// Finds this job in Moonraker's job history (the "result" of server/history/list) by its file name,
/// which is unique to the job. Empty when the history does not list it.
std::optional<PrinterRecord> record_from_history(const Job &job, const nlohmann::json &history);
/// Writes what the printer's record says into job *id*, under the journal's lock. Only a job still
/// recorded as printing takes an outcome; times and the part of the filament fed are filled in when they are not known yet.
/// Returns the record when something was written.
std::optional<Job> record_outcome(const std::string &id, const PrinterRecord &record, const std::string &message);

/// Records the person's verdict ("success", "partial", "failed", or empty to clear it) on job *id*.
/// The job's state, which is the machine's, is not touched. Any other text is refused.
std::optional<Job> set_assessment(const std::string &id, const std::string &assessment);

constexpr size_t kMaxNoteChars = 4000; ///< bytes of UTF-8
constexpr size_t kMaxTags      = 16;
constexpr size_t kMaxTagChars  = 40;
constexpr size_t kMaxPhotos    = 8;
/// Where a job's notebook photos are kept: <journal>/photos/<job id>.
boost::filesystem::path photos_dir(const std::string &id);
/// A photo file name the notebook accepts: 1-64 letters, digits, '-', '_' or '.', ending .jpg, .jpeg or .png, not
/// starting with a dot.
bool is_photo_name(const std::string &name);
/// Writes the job's notebook. Tags are trimmed, empty and repeated ones dropped; notes longer than kMaxNoteChars, more
/// than kMaxTags tags or kMaxPhotos photos, a tag longer than kMaxTagChars or a photo name not is_photo_name() are
/// refused (nullopt), as is a job that cannot be read or written.
std::optional<Job> set_notebook(const std::string &id, const std::string &notes, const std::vector<std::string> &tags,
                                const std::vector<std::string> &photos);
/// As set_notebook, but the photos are changed rather than replaced, under the journal's lock: *removed* taken out and
/// *added* put at the end of the list the record has now, so photos another window added meanwhile are kept. Refused
/// (nullopt) as set_notebook, or when the result would hold more than kMaxPhotos.
std::optional<Job> update_notebook(const std::string &id, const std::string &notes, const std::vector<std::string> &tags,
                                   const std::vector<std::string> &removed, const std::vector<std::string> &added);
/// Adds one photo to the job's notebook under the journal's lock, its notes and tags untouched. Refused when the name is
/// not is_photo_name(), the record holds kMaxPhotos already, or it cannot be read or written.
std::optional<Job> add_photo(const std::string &id, const std::string &name);
/// Keeps the AI service's observation of the job's first-layer photo (cut to kMaxNoteChars at a whole character).
std::optional<Job> set_observation(const std::string &id, const std::string &observation);
/// The first-layer photo's name prefix: a photo whose name starts so was taken by the app as the second layer began.
constexpr const char *kFirstLayerPrefix = "first-layer-";
/// *text* cut to at most *bytes* bytes of UTF-8 at a whole character, as the companion app cuts it.
std::string utf8_prefix(const std::string &text, size_t bytes);
/// Every job sent to *printer*, newest first.
std::vector<Job> history(const std::string &printer);

/// How many jobs keep their prepared file on this computer, so they can be printed again.
constexpr size_t KEPT_FILES = 10;
/// Where job's prepared file is kept. The file may not be there: it is kept only once the upload was
/// verified, and only for the newest KEPT_FILES jobs.
boost::filesystem::path kept_file(const Job &job);
/// Copies *prepared* (whose SHA-256 is job.sha256) to kept_file(job), then removes the kept files of
/// all but the newest KEPT_FILES jobs that have one. A failure leaves the job as it was.
bool keep_file(const Job &job, const boost::filesystem::path &prepared);
/// Job *id*, when its record is readable.
std::optional<Job> get(const std::string &id);

/// A print the printer's own history lists that no job of this app accounts for: started at the
/// printer's screen, from its web interface or from another program.
struct ExternalPrint
{
    std::string printer_job_id; ///< the printer's own id for the entry
    std::string file_name;
    std::string status;         ///< the printer's word: in_progress, completed, cancelled, error, ...
    long long   started_ms = 0;
    long long   ended_ms   = 0;
    std::string assessment;     ///< the person's verdict, as on Job
};
/// The entries of *history* (the "result" of server/history/list) that are not a file of any of *jobs*.
std::vector<ExternalPrint> external_from_history(const nlohmann::json &history, const std::vector<Job> &jobs);
/// Keeps *seen* for *printer* on disk, so such prints stay listed after the printer forgets them.
/// What the printer says replaces what was stored; a verdict already given is kept.
bool remember_external(const std::string &printer, const std::vector<ExternalPrint> &seen);
/// Every remembered outside print of *printer*, newest first.
std::vector<ExternalPrint> external_prints(const std::string &printer);
bool set_external_assessment(const std::string &printer, const std::string &printer_job_id, const std::string &assessment);

/// A job on *printer* whose Start outcome is still open.
std::optional<Job> unresolved(const std::string &printer);

/// One send per printer at a time, across threads and across running copies
/// of the app. Held from before the first check until the job is settled.
class PrinterLock
{
public:
    explicit PrinterLock(const std::string &printer);
    ~PrinterLock();
    PrinterLock(const PrinterLock &)            = delete;
    PrinterLock &operator=(const PrinterLock &) = delete;
    bool acquired() const { return m_acquired; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::string           m_key;
    bool                  m_acquired = false;
};
/// True while this process holds the lock for *printer*.
bool sending_now(const std::string &printer);
/// True while this process is sending a job to any printer.
bool sending_any();

// ---------------------------------------------------------------------------
// The queue

/// A prepared file waiting to be printed on one printer. Nothing of it has been sent: it is released by a
/// person, one at a time, through the same checked send as any other job, and then becomes a Job. Queue
/// entries are kept apart from the job records, so a record of a job is never anything but a job.
struct Queued
{
    std::string    id;
    std::string    printer;       ///< host[:port] of the printer it waits for
    std::string    printer_name;  ///< the printer preset it was prepared with
    std::string    printer_model; ///< the model that preset names
    bool           slots = false; ///< the printer is fed from a filament changer's slots
    std::string    sha256;        ///< of the prepared file
    std::uintmax_t bytes = 0;
    Origin         origin;
    long long      added_ms = 0;
    long long      position = 0;  ///< lower prints first
};
/// Copies *prepared* (whose SHA-256 is *sha256*) into the queue and writes its entry behind the others.
/// *entry* gives the printer, the preset's name and model, and the origin. Nothing on failure.
std::optional<Queued> queue_add(Queued entry, const boost::filesystem::path &prepared, const std::string &sha256);
/// The entries waiting for *printer*, or all of them when it is empty, first to print first.
std::vector<Queued> queue(const std::string &printer = {});
std::optional<Queued> queued(const std::string &id);
boost::filesystem::path queued_file(const Queued &entry);
/// Takes the entry and its file away.
bool queue_remove(const std::string &id);
/// Moves the entry one place among those of its own printer. Only entries whose place changes are written.
bool queue_move(const std::string &id, bool earlier);

/// Removes copies of prepared files that a send of an earlier run left in the temporary folder (a send works
/// on its own copy, and a run that was killed cannot remove it). Only files older than a day are touched,
/// so a copy another running copy of the app is using is left alone. Returns how many were removed.
size_t remove_stale_send_copies();

// ---------------------------------------------------------------------------
// Readiness

/// What the prepared G-code says it was sliced for (Orca writes its settings as trailing comments).
struct GcodeFacts
{
    std::string         printer_model;
    std::vector<double> nozzles; ///< per extruder
    /// False when the nozzle line holds anything but plain decimal numbers ("0.4mm", "abc", "0x1p-2", "nan", an empty
    /// place, a number too large or too small to hold): what is read of it may then name another extruder's nozzle.
    bool nozzles_plain = true;
    /// The commands the file runs: the first word of each line that is not a comment, upper case ("G1", "M729",
    /// "PRINT_START"). What a printer's own configuration refuses is looked for among them.
    std::set<std::string> commands;
    /// False when the file ran more different commands than are kept: what it runs is then not known in full.
    bool commands_complete = true;
    /// A pause or a custom G-code set on a layer in the preview's slider, as the slicer wrote it into the file:
    /// its marker comment and the lines that follow it up to the next empty line.
    struct LayerEvent
    {
        bool        pause = false; ///< a pause; otherwise custom G-code (typed, or the profile's template)
        int         layer = 0;     ///< the layer it stands in, counted from 1: the slicer writes it after that layer's own marker
        double      z     = 0.;    ///< the height the file gave last before it, mm
        std::string gcode;         ///< what the file runs for it; empty when the slicer wrote nothing
        bool        cut_short = false; ///< it ran on past the 64 lines that are read of one event
    };
    std::vector<LayerEvent> layer_events;
    /// False when the file held more such events than are kept.
    bool layer_events_complete = true;
};
GcodeFacts read_gcode_facts(const boost::filesystem::path &file);

struct Blocker
{
    enum class Kind {
        None,
        WrongModel,         ///< detail = the model the file was sliced for
        PrinterUnreachable, ///< no usable status
        PrinterNotIdle,     ///< detail = the printer's print state
        ToolheadUnknown,    ///< the printer does not say whether the toolhead is loaded
        ToolheadEmpty,
        NozzleUnknown,      ///< the printer does not report the toolhead's nozzle
        NozzleMismatch,
        ChangerNotReady,    ///< AFC reports an error or is busy; detail = what it reports
        LaneUnknown,        ///< no lane answers to the tool number (toolhead) the filament is to print from
        LaneEmpty,          ///< that lane has no filament ready
        FileNotChecked,     ///< the commands the file runs could not be listed in full, so they were not checked; or, with
                            ///< detail "nozzle_diameter", the file's nozzle line is not plain numbers (GcodeFacts::nozzles_plain)
        RefusedCommand      ///< the file runs a command this printer answers with an emergency stop; detail = the command, then a
                            ///< line break, then the printer's own message for it
    };
    Kind        kind = Kind::None;
    std::string detail;
    int         filament = -1; ///< 0-based
    int         toolhead = -1; ///< 0-based
    double      sliced   = 0.;
    double      fitted   = 0.;
    explicit operator bool() const { return kind != Kind::None; }
};

/// Why this file must not be sent to (and, with *start*, started on) the
/// printer whose Moonraker status is *status* (print_stats, print_task_config,
/// extruder..extruder3). Anything a Start depends on that the printer does not
/// report is a refusal, never a pass.
Blocker start_blocker(const GcodeFacts &facts, const nlohmann::json &status, const std::vector<int> &filament_to_toolhead, bool start);

/// The same for a printer whose filament comes from AFC lanes (a Centauri Carbon on COSMOS with a CANVAS):
/// one nozzle, and each filament prints from the lane mapped to its tool number. *status* holds print_stats,
/// extruder, AFC and the AFC_lane objects. *printer_model* is the model the selected printer preset names;
/// a file sliced for another model is refused, and an empty one is not compared.
Blocker afc_start_blocker(const GcodeFacts &facts, const nlohmann::json &status, const std::vector<int> &filament_to_tool, bool start,
                          const std::string &printer_model);

} // namespace U1Jobs
} // namespace Slic3r

#endif // slic3r_U1JobJournal_hpp_
