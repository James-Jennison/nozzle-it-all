#pragma once

#include <atomic>
#include <string>
#include <vector>

namespace Slic3r { namespace Meshy {

// Meshy's text-to-3D service (API v2), the only provider of "a job that makes a mesh". The user's own key is kept in the
// system keychain and sent only to Meshy's https address, or to a stand-in service on this computer. What Meshy says in an
// error is never shown: each failure has a fixed text of ours.

constexpr const char *kService = "NozzleItAll/Meshy";
constexpr const char *kDomain  = "api.meshy.ai"; // the only host the key is sent to (besides a stand-in on this computer)
// The model and the price are Meshy's as read in its documentation (docs.meshy.ai/api/v2) on the date below. A finished
// task reports what it really used, and that figure is shown too.
constexpr const char *kModel        = "meshy-7.5";
constexpr const char *kModelName    = "Meshy 7.5";
constexpr const char *kPriceRead    = "2026-12-08";
constexpr int         kPromptMax    = 800;    // characters, Meshy's limit
constexpr int         kReducedFaces = 300000; // Meshy's largest remesh target

enum class Detail { Full, Reduced };

// A picture to make a model from: a JPG, PNG or WebP file as read from disk, sent inside the request as a data URI.
struct Picture
{
    std::string name;   // the file's name, for the user
    std::string mime;   // image/png, image/jpeg or image/webp, from the file's own bytes
    std::string bytes;
    int         width{0};
    int         height{0};
};

// What is asked for: a description (Text to 3D), one picture (Image to 3D) or two to four of one object (Multi-Image to
// 3D, the front view first). The same shape-only Meshy 7.5 STL in each case.
enum class Kind { Text, Image, MultiImage };

struct Request
{
    std::string          prompt;
    std::vector<Picture> pictures;
    Detail               detail{Detail::Full};
    // With the model's colours: Meshy also textures it (Meshy 7 at 2K) and the file is a GLB, which NIA's texture
    // import paints with the loaded filaments. Without: the shape only, as an STL.
    bool                 colours{false};
    Kind                 kind() const { return pictures.empty() ? Kind::Text : pictures.size() == 1 ? Kind::Image : Kind::MultiImage; }
};

constexpr int kPicturesMax = 4;
constexpr size_t kPictureBytesMax = size_t(20) << 20; // Meshy's limit per picture
constexpr double kPicturePixelsMax = 178956970.0;     // the most pixels in one picture (Meshy's image decoder limit)
const char   *task_type(Kind kind); // "text-to-3d", "image-to-3d" or "multi-image-to-3d": the route and the list type

enum class Status { Pending, InProgress, Succeeded, Failed, Canceled, Unknown };

// One of the user's recent Text to 3D tasks, as Meshy lists them: enough to find a task whose number was never received.
struct Recent
{
    std::string id;
    std::string prompt;
    std::string ai_model;
    long long   created_ms{0}; // Unix milliseconds, as Meshy gives it; 0 when Meshy gave none
};

struct Task
{
    std::string id;
    Status      status{Status::Unknown};
    int         progress{0}; // 0 to 100
    int         queue{0};    // place in Meshy's queue while pending; 1 starts next
    int         credits{-1}; // what Meshy charged; -1 when it did not say
    std::string stl_url;     // set once the task has succeeded
    std::string glb_url;     // set once a task with the model's colours has succeeded
};

// Address and key.
// The address is read from the app config on the main thread by refresh_api_base() and handed to the calls below as a
// copy, so no worker thread reads the app config. Meshy's own address until refreshed.
void        refresh_api_base(); // main thread only
std::string api_base();
bool        may_send_key(const std::string &base);
std::string own_key();                         // NIA's own keychain entry; main thread only (wxSecretStore)
std::string key_for(const std::string &own);   // own, or else the earlier app's key; for worker threads (runs secret-tool)
std::string load_key();                        // both, on the calling thread: main-thread callers only
bool        save_key(const std::string &key);  // an empty key removes the key saved here; the earlier app's stays
bool        own_key_saved();
// The Meshy key the earlier Nozzle It All app saved in the system keychain (Linux), read in memory only. Empty if none.
std::string earlier_app_key();

// What a request is, before anything is sent.
std::string prompt_problem(const std::string &prompt); // empty when the prompt may be sent
// The picture's type from its bytes, and whether Meshy takes it (JPG, PNG or WebP, at most 20 MB, at least 32 pixels on
// each side, at most 178,956,970 pixels). Empty when it may be sent.
std::string picture_mime(const std::string &bytes);
std::string picture_problem(const Picture &picture);
// The exact JSON that is sent. For display, each picture's data URI is shown as its type, name and size instead.
std::string request_body(const Request &request, bool for_display = false);
int         estimated_credits(const Request &request);

// Meshy's answers. They return false on anything that is not what Meshy's documentation describes.
bool parse_task(const std::string &json, Task &task);
bool parse_balance(const std::string &json, int &balance);
bool parse_task_list(const std::string &json, std::vector<Recent> &tasks, bool *has_more = nullptr);
bool acceptable_file_url(const std::string &url);
int  retry_after(const std::string &headers); // seconds, 5 when Meshy gives none, kept within 1 to 60

// The calls. Each blocks, so it runs off the main thread; `stop` set ends it at once. `error` gets a fixed text of ours.
// status: Meshy's HTTP status, 0 when none came back (then Meshy may or may not have taken the task).
bool create(const Request &request, const std::string &key, Task &task, int &wait, std::string &error, const std::atomic<bool> *stop,
            unsigned *status = nullptr);
bool read(const std::string &id, const std::string &key, Task &task, int &wait, std::string &error, const std::atomic<bool> *stop);
bool remove(const std::string &id, const std::string &key, std::string &error, unsigned *status = nullptr); // a pending task only; Meshy refunds it
// The user's Text to 3D tasks, newest first, back to the first one made before `oldest_ms` (at most 4 pages of 50).
bool recent(const std::string &key, long long oldest_ms, std::vector<Recent> &tasks, std::string &error, Kind kind = Kind::Text);
// The task NIA asked for, from the list: same description and model, made from 2 minutes before to 10 minutes after the
// request was sent, the nearest to that time. Empty when none matches. `matches` gets how many did.
// A picture request is matched by model and time only: Meshy gives back a sent picture as a link to its own copy.
std::string match_sent_task(const std::vector<Recent> &tasks, const std::string &prompt, long long sent_ms, int *matches = nullptr,
                            bool by_prompt = true);
bool balance(const std::string &key, int &credits, std::string &error, unsigned *status = nullptr); // status: Meshy's HTTP status, 0 if none
// Whether a downloaded file is a model of the kind asked for: a GLB (with the model's colours) or an STL.
bool looks_like_model(const std::string &body, bool glb);
// Saves the model at `url` to `path`; a path ending in .glb must get a GLB, any other an STL.
bool download(const std::string &url, const std::string &path, std::string &error, const std::atomic<bool> *stop);

// Our fixed text for an HTTP status from Meshy.
std::string status_text(unsigned status);

// The history of generations: each model NIA downloaded stays in the data folder's nia/meshy with a record of what was
// asked, when and what it cost (<task>.json beside <task>.stl or <task>.glb), so it can be loaded again without a new
// request to Meshy. A model file there without a record (downloaded before the history was kept) is listed too, with what
// its file tells: its task number and when it was saved.
struct HistoryEntry
{
    std::string task;          // Meshy's task number, also the files' names
    std::string kind;          // task_type() of the request; empty when not recorded
    std::string asked;         // the description, or the pictures' label
    std::string model;         // the Meshy model asked for
    std::string file;          // the model file's name in the folder
    int         size_mm{0};    // the size asked for; 0 when not recorded
    bool        colours{false};
    int         credits{-1};   // what Meshy charged; -1 when it did not say or it was not recorded
    long long   sent{0};       // Unix seconds the request was sent; 0 when not known
    long long   fetched{0};    // Unix seconds the model was downloaded (the file's own time when not recorded)
    bool        recorded{false};
};
constexpr int kHistoryVersion = 1;   // the record's format
constexpr int kSizeMinMm      = 1;   // the sizes the dialog asks for; a record outside them is read as no size
constexpr int kSizeMaxMm      = 500;
// Whether a task number can name files: letters, digits and dashes only, 1 to 64 characters.
bool                      valid_task_id(const std::string &task);
bool                      save_history(const std::string &dir, const HistoryEntry &entry, std::string &error);
std::vector<HistoryEntry> history(const std::string &dir); // newest first
// Removes the model file and its record. `error` gets a fixed text of ours.
bool                      remove_history(const std::string &dir, const std::string &task, std::string &error);

}} // namespace Slic3r::Meshy
