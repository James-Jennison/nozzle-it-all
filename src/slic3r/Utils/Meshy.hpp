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

struct Request
{
    std::string prompt;
    Detail      detail{Detail::Full};
};

enum class Status { Pending, InProgress, Succeeded, Failed, Canceled, Unknown };

// One of the user's recent Text to 3D tasks, as Meshy lists them: enough to find a task whose number was never received.
struct Recent
{
    std::string id;
    std::string prompt;
    long long   created_ms{0};
};

struct Task
{
    std::string id;
    Status      status{Status::Unknown};
    int         progress{0}; // 0 to 100
    int         queue{0};    // place in Meshy's queue while pending; 1 starts next
    int         credits{-1}; // what Meshy charged; -1 when it did not say
    std::string stl_url;     // set once the task has succeeded
};

// Address and key.
std::string api_base(); // "meshy_api_base" in the app config, for a stand-in service; Meshy's own address otherwise
bool        may_send_key(const std::string &base);
std::string load_key();                        // the key saved here, or else the earlier app's (see below)
bool        save_key(const std::string &key);  // an empty key removes the key saved here; the earlier app's stays
bool        own_key_saved();
// The Meshy key the earlier Nozzle It All app saved in the system keychain (Linux), read in memory only. Empty if none.
std::string earlier_app_key();

// What a request is, before anything is sent.
std::string prompt_problem(const std::string &prompt); // empty when the prompt may be sent
std::string request_body(const Request &request);      // the exact JSON that is sent, as shown to the user
int         estimated_credits(const Request &request);

// Meshy's answers. They return false on anything that is not what Meshy's documentation describes.
bool parse_task(const std::string &json, Task &task);
bool parse_balance(const std::string &json, int &balance);
bool parse_task_list(const std::string &json, std::vector<Recent> &tasks);
bool acceptable_file_url(const std::string &url);
int  retry_after(const std::string &headers); // seconds, 5 when Meshy gives none, kept within 1 to 60

// The calls. Each blocks, so it runs off the main thread; `stop` set ends it at once. `error` gets a fixed text of ours.
// status: Meshy's HTTP status, 0 when none came back (then Meshy may or may not have taken the task).
bool create(const Request &request, const std::string &key, Task &task, int &wait, std::string &error, const std::atomic<bool> *stop,
            unsigned *status = nullptr);
bool read(const std::string &id, const std::string &key, Task &task, int &wait, std::string &error, const std::atomic<bool> *stop);
bool remove(const std::string &id, const std::string &key, std::string &error, unsigned *status = nullptr); // a pending task only; Meshy refunds it
bool recent(const std::string &key, std::vector<Recent> &tasks, std::string &error); // the newest Text to 3D tasks, newest first
bool balance(const std::string &key, int &credits, std::string &error, unsigned *status = nullptr); // status: Meshy's HTTP status, 0 if none
bool download(const std::string &url, const std::string &path, std::string &error, const std::atomic<bool> *stop);

// Our fixed text for an HTTP status from Meshy.
std::string status_text(unsigned status);

}} // namespace Slic3r::Meshy
