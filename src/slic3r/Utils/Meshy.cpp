#include "Meshy.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <iterator>
#include <mutex>
#include <string>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/filesystem/operations.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#ifdef __linux__
#include <chrono>
#include <thread>
#include <boost/process.hpp>
#endif
#include <nlohmann/json.hpp>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/SemanticPaint.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/ModelSources.hpp"

namespace Slic3r { namespace Meshy {

using nlohmann::json;

namespace {
constexpr size_t kJsonLimit = size_t(1) << 20;   // a task or a balance
constexpr size_t kFileLimit = size_t(1) << 30;   // a full-detail Meshy 7.5 STL can pass 100 MB
constexpr const char *kKeyName = "api_key";

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// A task id is used in an address, so only the characters Meshy's ids are made of are taken.
bool plausible_id(const std::string &id)
{
    if (id.empty() || id.size() > 128)
        return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; });
}

const json *member(const json &j, const char *name) { return j.is_object() && j.contains(name) ? &j.at(name) : nullptr; }

int whole(const json *j, int fallback)
{
    if (j == nullptr || !j->is_number())
        return fallback;
    const double v = j->get<double>();
    return v >= -1e9 && v <= 1e9 ? int(v) : fallback;
}

// One call to Meshy's API. A key goes only where may_send_key() allows; redirects only to https, and curl does not carry
// the Authorization header on to another host.
struct Reply
{
    bool        ok{false};
    unsigned    status{0};
    std::string body;
    std::string headers;
};

Reply call(Http http, const std::string &url, const std::string &key, const std::string *body, const std::atomic<bool> *stop)
{
    Reply r;
    http.redirect_https_only();
    http.header("User-Agent", ModelSources::user_agent());
    http.header("Accept", "application/json");
    if (!key.empty() && may_send_key(url))
        http.header("Authorization", "Bearer " + key);
    if (body != nullptr) {
        http.header("Content-Type", "application/json");
        http.set_post_body(*body);
    }
    http.size_limit(kJsonLimit)
        .timeout_connect(15)
        .timeout_max(60)
        .on_header_callback([&r](std::string h) { r.headers = std::move(h); })
        .on_progress([stop](Http::Progress, bool &cancel) {
            if (stop != nullptr && stop->load())
                cancel = true;
        })
        .on_complete([&r](std::string b, unsigned status) {
            r.ok     = true;
            r.status = status;
            r.body   = std::move(b);
        })
        .on_error([&r](std::string, std::string error, unsigned status) {
            // Meshy's own words are dropped: only the status is kept, for a fixed text of ours. curl's own error text (no
            // key or body in it) goes to the log only, so a failure to connect can be told apart.
            r.ok     = false;
            r.status = status;
            if (status == 0)
                BOOST_LOG_TRIVIAL(warning) << "meshy: request not completed: " << error;
        })
        .perform_sync();
    return r;
}

std::string failure(const Reply &r, const std::atomic<bool> *stop)
{
    if (stop != nullptr && stop->load())
        return _u8L("Stopped.");
    return status_text(r.status);
}
} // namespace

namespace {
std::mutex  g_base_mutex;
std::string g_base; // empty: Meshy's own address
} // namespace

void refresh_api_base()
{
    std::string set = GUI::wxGetApp().app_config != nullptr ? GUI::wxGetApp().app_config->get("meshy_api_base") : std::string();
    while (!set.empty() && set.back() == '/')
        set.pop_back();
    std::lock_guard<std::mutex> lock(g_base_mutex);
    g_base = set;
}

std::string api_base()
{
    std::lock_guard<std::mutex> lock(g_base_mutex);
    return g_base.empty() ? std::string("https://api.meshy.ai/openapi/v2") : g_base;
}

bool may_send_key(const std::string &url) { return ModelSources::may_send_secret(url, kDomain); }

std::string earlier_app_key()
{
#ifdef __linux__
    // The earlier Nozzle It All app kept its Meshy key in the Secret Service through secret-tool, with these attributes.
    // The key is read from secret-tool's output pipe into memory only: never written to a file, a log or the terminal.
    // The read has a deadline (a locked keyring may ask for its password); past it the child is ended and no key is used.
    namespace bp = boost::process;
    try {
        const boost::filesystem::path tool = bp::search_path("secret-tool");
        if (tool.empty())
            return {};
        bp::ipstream    out;
        std::error_code ec;
        bp::child child(tool, bp::args({"lookup", "application", "nozzle-it-all", "provider", "meshy"}), bp::std_in < bp::null,
                        bp::std_out > out, bp::std_err > bp::null, ec);
        if (ec)
            return {};
        // A reader thread takes the output while this one waits for the child; past the deadline the child is ended,
        // which closes the pipe and ends the reader, and no key is used.
        const auto  started = std::chrono::steady_clock::now();
        std::string key;
        std::thread reader([&out, &key]() {
            char c;
            while (key.size() <= 4096 && out.get(c))
                key.push_back(c);
        });
        const bool done = child.wait_for(std::chrono::seconds(60));
        if (!done) {
            std::error_code tec;
            child.terminate(tec);
            BOOST_LOG_TRIVIAL(warning) << "meshy: the earlier app's key was not read within 60 s";
        }
        reader.join();
        BOOST_LOG_TRIVIAL(info) << "meshy: earlier app key lookup took "
                                << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()
                                << " ms, " << (done && !key.empty() ? "an entry was found" : "no entry");
        if (!done || key.size() > 4096)
            return {};
        while (!key.empty() && (key.back() == '\n' || key.back() == '\r'))
            key.pop_back();
        const bool printable = std::all_of(key.begin(), key.end(), [](unsigned char ch) { return ch > 0x20 && ch < 0x7f; });
        return key.size() >= 8 && key.size() <= 512 && printable ? key : std::string();
    } catch (const std::exception &) {
        return {};
    }
#else
    return {};
#endif
}

std::string own_key() { return ModelSources::load_secret(kService, kKeyName); }

std::string key_for(const std::string &own) { return own.empty() ? earlier_app_key() : own; }

std::string load_key() { return key_for(own_key()); }

bool own_key_saved() { return !ModelSources::load_secret(kService, kKeyName).empty(); }

bool save_key(const std::string &key) { return ModelSources::save_secret(kService, kKeyName, key); }

std::string prompt_problem(const std::string &prompt)
{
    const auto first = prompt.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return _u8L("Describe the model first.");
    // Meshy counts characters; a UTF-8 continuation byte is not one.
    const size_t chars = size_t(std::count_if(prompt.begin(), prompt.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; }));
    if (chars > size_t(kPromptMax))
        return _u8L("The description is longer than Meshy takes (800 characters).");
    return {};
}

const char *task_type(Kind kind)
{
    return kind == Kind::Text ? "text-to-3d" : kind == Kind::Image ? "image-to-3d" : "multi-image-to-3d";
}

std::string picture_mime(const std::string &b)
{
    if (b.size() >= 8 && b.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0)
        return "image/png";
    if (b.size() >= 3 && (unsigned char) b[0] == 0xFF && (unsigned char) b[1] == 0xD8 && (unsigned char) b[2] == 0xFF)
        return "image/jpeg";
    if (b.size() >= 12 && b.compare(0, 4, "RIFF") == 0 && b.compare(8, 4, "WEBP") == 0)
        return "image/webp";
    return {};
}

std::string picture_problem(const Picture &p)
{
    if (picture_mime(p.bytes).empty())
        return _u8L("Meshy takes JPG, PNG or WebP pictures only.");
    if (p.bytes.size() > kPictureBytesMax)
        return _u8L("Meshy takes pictures of at most 20 MB.");
    if (p.width < 32 || p.height < 32)
        return _u8L("Meshy takes pictures of at least 32 pixels on each side.");
    if (double(p.width) * double(p.height) > kPicturePixelsMax)
        return _u8L("This picture has more pixels than Meshy takes.");
    return {};
}

std::string request_body(const Request &request, bool for_display)
{
    // One call. Without the model's colours, no texture: the printer prints the shape (a picture request textures by
    // default, so this is said). STL keeps
    // the model's own size for text (pictures are scaled by Meshy to at most 150 mm), and NIA scales it on import to the
    // size the user chose.
    const auto uri = [for_display](const Picture &p) {
        const std::string mime = picture_mime(p.bytes);
        if (for_display) {
            char         size[32];
            const double kb = double(p.bytes.size()) / 1024.0;
            if (kb < 1024.0)
                snprintf(size, sizeof(size), "%.0f kB", kb < 1.0 ? 1.0 : kb);
            else
                snprintf(size, sizeof(size), "%.1f MB", kb / 1024.0);
            return "data:" + mime + ";base64,... (" + p.name + ", " + size + ")";
        }
        return "data:" + mime + ";base64," + SemanticPaint::base64_encode(p.bytes);
    };
    json j;
    if (request.kind() == Kind::Text)
        j["prompt"] = request.prompt;
    else if (request.kind() == Kind::Image)
        j["image_url"] = uri(request.pictures.front());
    else {
        json urls = json::array();
        for (const Picture &p : request.pictures)
            urls.push_back(uri(p));
        j["image_urls"] = urls;
    }
    j["ai_model"] = kModel;
    if (request.colours) {
        // The model's colours: Meshy 7 paints it at 2K (2K is the default resolution) and the file is a GLB, the
        // texture inside it; NIA's texture import matches those colours to the loaded filaments.
        j["should_texture"] = true;
        j["texture_model"]  = "meshy-7";
        j["target_formats"] = json::array({"glb"});
    } else {
        j["should_texture"] = false;
        j["target_formats"] = json::array({"stl"});
    }
    if (request.detail == Detail::Reduced) {
        j["should_remesh"]    = true;
        j["topology"]         = "triangle";
        j["target_polycount"] = kReducedFaces;
    }
    return j.dump(2);
}

// Meshy's price list as read on kPriceRead: a Meshy 7.5 mesh is 20 credits, with or without a remesh, and a Meshy 7
// texture at 2K is 10 more (a textured task was charged 30 on 2026-12-09).
int estimated_credits(const Request &request) { return request.colours ? 30 : 20; }

bool parse_task(const std::string &text, Task &task)
{
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object())
        return false;
    const json *id     = member(j, "id");
    const json *status = member(j, "status");
    if (id == nullptr || !id->is_string() || status == nullptr || !status->is_string())
        return false;
    Task t;
    t.id = id->get<std::string>();
    if (!plausible_id(t.id))
        return false;
    const std::string s = status->get<std::string>();
    t.status = s == "PENDING" ? Status::Pending : s == "IN_PROGRESS" ? Status::InProgress : s == "SUCCEEDED" ? Status::Succeeded :
               s == "FAILED" ? Status::Failed : s == "CANCELED" || s == "CANCELLED" ? Status::Canceled : Status::Unknown;
    t.progress = std::clamp(whole(member(j, "progress"), 0), 0, 100);
    t.queue    = std::max(0, whole(member(j, "preceding_tasks"), 0));
    t.credits  = whole(member(j, "consumed_credits"), -1);
    if (t.credits < -1)
        t.credits = -1;
    if (t.status == Status::Succeeded) {
        const json *output = member(j, "output");
        const json *urls   = output != nullptr ? member(*output, "model_urls") : nullptr;
        const json *stl    = urls != nullptr ? member(*urls, "stl") : nullptr;
        const json *glb    = urls != nullptr ? member(*urls, "glb") : nullptr;
        if (stl != nullptr && stl->is_string() && acceptable_file_url(stl->get<std::string>()))
            t.stl_url = stl->get<std::string>();
        if (glb != nullptr && glb->is_string() && acceptable_file_url(glb->get<std::string>()))
            t.glb_url = glb->get<std::string>();
    }
    task = t;
    return true;
}

bool parse_balance(const std::string &text, int &balance)
{
    const json j = json::parse(text, nullptr, false);
    const json *b = j.is_discarded() ? nullptr : member(j, "balance");
    if (b == nullptr || !b->is_number())
        return false;
    balance = whole(b, 0); // an overdrawn account is shown as it is
    return true;
}

bool parse_task_list(const std::string &text, std::vector<Recent> &tasks, bool *has_more)
{
    const json  j    = json::parse(text, nullptr, false);
    const json *data = j.is_discarded() ? nullptr : member(j, "data");
    if (data == nullptr || !data->is_array())
        return false;
    if (has_more != nullptr) {
        const json *more = member(j, "has_more");
        *has_more        = more != nullptr && more->is_boolean() && more->get<bool>();
    }
    tasks.clear();
    for (const json &t : *data) {
        const json *id    = member(t, "id");
        const json *input = member(t, "input");
        const json *p     = input != nullptr ? member(*input, "prompt") : nullptr;
        const json *at    = member(t, "created_at");
        if (id == nullptr || !id->is_string() || !plausible_id(id->get<std::string>()))
            continue;
        Recent r;
        r.id         = id->get<std::string>();
        r.prompt     = p != nullptr && p->is_string() ? p->get<std::string>() : std::string();
        const json *m = input != nullptr ? member(*input, "ai_model") : nullptr;
        r.ai_model    = m != nullptr && m->is_string() ? m->get<std::string>() : std::string();
        r.created_ms = at != nullptr && at->is_number() ? at->get<long long>() : 0;
        tasks.push_back(std::move(r));
    }
    return true;
}

bool acceptable_file_url(const std::string &url)
{
    // Meshy's files sit at signed https addresses. No key goes with the download, so any https host will do; a stand-in
    // service on this computer may use http.
    const std::string l = lower(url);
    if (l.size() > 4096 || l.find_first_of(" \t\r\n") != std::string::npos)
        return false;
    const size_t sep = l.find("://");
    if (sep == std::string::npos)
        return false;
    const size_t end  = l.find_first_of("/?#", sep + 3);
    const std::string host = l.substr(sep + 3, end == std::string::npos ? std::string::npos : end - sep - 3);
    if (host.empty() || host.find('@') != std::string::npos)
        return false;
    if (l.compare(0, 8, "https://") == 0)
        return true;
    return l.compare(0, 7, "http://") == 0 && ModelSources::may_send_secret(url, std::string());
}

int retry_after(const std::string &headers)
{
    // The last Retry-After in what was received, as whole seconds.
    int    seconds = 5;
    size_t at      = 0;
    const std::string l = lower(headers);
    while ((at = l.find("retry-after:", at)) != std::string::npos) {
        at += 12;
        while (at < l.size() && (l[at] == ' ' || l[at] == '\t'))
            ++at;
        size_t end = at;
        while (end < l.size() && std::isdigit((unsigned char) l[end]))
            ++end;
        if (end > at && end - at < 6)
            seconds = std::stoi(l.substr(at, end - at));
    }
    return std::clamp(seconds, 1, 60);
}

std::string status_text(unsigned status)
{
    switch (status) {
    case 0: return _u8L("Meshy could not be reached.");
    case 400: return _u8L("Meshy did not accept the request.");
    case 401: return _u8L("Meshy did not accept the API key.");
    case 402: return _u8L("Meshy says the account has no credits left for this, or has reached a limit.");
    case 403: return _u8L("Meshy refused the description under its content rules.");
    case 404: return _u8L("Meshy does not know this task. It may have been deleted, or kept for less time than expected.");
    case 409: return _u8L("Meshy cannot delete a task while it is being made.");
    case 429: return _u8L("Meshy is limiting requests. Wait a minute and try again.");
    default: return status >= 500 ? _u8L("Meshy had a problem on its side. Try again later.") : _u8L("Meshy could not complete the request.");
    }
}

bool create(const Request &request, const std::string &key, Task &task, int &wait, std::string &error, const std::atomic<bool> *stop,
            unsigned *status)
{
    const std::string base = api_base();
    if (!may_send_key(base)) {
        error = _u8L("The Meshy address in the configuration is not Meshy's own, so the key is not sent to it.");
        return false;
    }
    if (request.kind() == Kind::Text) {
        if (const std::string problem = prompt_problem(request.prompt); !problem.empty()) {
            error = problem;
            return false;
        }
    } else {
        if (int(request.pictures.size()) > kPicturesMax) {
            error = _u8L("Meshy takes at most four pictures.");
            return false;
        }
        for (const Picture &p : request.pictures)
            if (const std::string problem = picture_problem(p); !problem.empty()) {
                error = problem;
                return false;
            }
    }
    const std::string body = request_body(request);
    const Reply       r    = call(Http::post(base + "/" + task_type(request.kind())), base, key, &body, stop);
    if (status != nullptr)
        *status = r.status;
    if (!r.ok || (r.status != 200 && r.status != 202)) {
        error = r.ok ? status_text(r.status) : failure(r, stop);
        return false;
    }
    if (!parse_task(r.body, task)) {
        error = _u8L("Meshy's answer was not a task.");
        return false;
    }
    wait = retry_after(r.headers);
    return true;
}

bool read(const std::string &id, const std::string &key, Task &task, int &wait, std::string &error, const std::atomic<bool> *stop)
{
    const std::string base = api_base();
    if (!plausible_id(id) || !may_send_key(base)) {
        error = _u8L("This is not a Meshy task NIA can read.");
        return false;
    }
    const Reply r = call(Http::get(base + "/tasks/" + id), base, key, nullptr, stop);
    if (!r.ok || r.status != 200) {
        error = r.ok ? status_text(r.status) : failure(r, stop);
        return false;
    }
    if (!parse_task(r.body, task) || task.id != id) {
        error = _u8L("Meshy's answer was not this task.");
        return false;
    }
    wait = retry_after(r.headers);
    return true;
}

bool remove(const std::string &id, const std::string &key, std::string &error, unsigned *status)
{
    const std::string base = api_base();
    if (!plausible_id(id) || !may_send_key(base)) {
        error = _u8L("This is not a Meshy task NIA can delete.");
        return false;
    }
    const Reply r = call(Http::del(base + "/tasks/" + id), base, key, nullptr, nullptr);
    if (status != nullptr)
        *status = r.status;
    if (!r.ok || (r.status != 200 && r.status != 204)) {
        error = status_text(r.status);
        return false;
    }
    return true;
}

bool recent(const std::string &key, long long oldest_ms, std::vector<Recent> &tasks, std::string &error, Kind kind)
{
    const std::string base = api_base();
    if (!may_send_key(base)) {
        error = _u8L("The Meshy address in the configuration is not Meshy's own, so the key is not sent to it.");
        return false;
    }
    tasks.clear();
    for (int page = 1; page <= 4; ++page) {
        const Reply r = call(Http::get(base + "/tasks?type=" + task_type(kind) + "&sort_by=-created_at&page_size=50&page_num=" + std::to_string(page)), base, key,
                             nullptr, nullptr);
        if (!r.ok || r.status != 200) {
            error = status_text(r.status);
            return false;
        }
        std::vector<Recent> got;
        bool                more = false;
        if (!parse_task_list(r.body, got, &more)) {
            error = _u8L("Meshy's answer was not a list of tasks.");
            return false;
        }
        tasks.insert(tasks.end(), got.begin(), got.end());
        // Newest first: once the page reaches tasks made before the window, there is nothing older to look at.
        if (!more || got.empty() || (got.back().created_ms > 0 && got.back().created_ms < oldest_ms))
            break;
    }
    return true;
}

std::string match_sent_task(const std::vector<Recent> &tasks, const std::string &prompt, long long sent_ms, int *matches, bool by_prompt)
{
    std::string found;
    long long   best = -1;
    int         n    = 0;
    if ((!by_prompt || !prompt.empty()) && sent_ms > 0)
        for (const Recent &t : tasks) {
            if ((by_prompt && t.prompt != prompt) || t.ai_model != kModel || t.created_ms < sent_ms - 120000 || t.created_ms > sent_ms + 600000)
                continue;
            ++n;
            const long long off = t.created_ms > sent_ms ? t.created_ms - sent_ms : sent_ms - t.created_ms;
            if (best < 0 || off < best) {
                best  = off;
                found = t.id;
            }
        }
    if (matches != nullptr)
        *matches = n;
    return found;
}

bool balance(const std::string &key, int &credits, std::string &error, unsigned *status)
{
    const std::string base = api_base();
    if (!may_send_key(base)) {
        error = _u8L("The Meshy address in the configuration is not Meshy's own, so the key is not sent to it.");
        return false;
    }
    const Reply r = call(Http::get(base + "/balance"), base, key, nullptr, nullptr);
    if (status != nullptr)
        *status = r.status;
    if (!r.ok || r.status != 200) {
        error = status_text(r.status);
        return false;
    }
    if (!parse_balance(r.body, credits)) {
        error = _u8L("Meshy's answer was not a balance.");
        return false;
    }
    return true;
}

bool looks_like_model(const std::string &body, bool glb)
{
    auto u32 = [&body](size_t at) {
        const unsigned char *p = reinterpret_cast<const unsigned char *>(body.data()) + at;
        return uint64_t(p[0]) | uint64_t(p[1]) << 8 | uint64_t(p[2]) << 16 | uint64_t(p[3]) << 24;
    };
    // A GLB starts with "glTF", the version (2) and the length of the whole file.
    if (glb)
        return body.size() >= 12 && body.compare(0, 4, "glTF") == 0 && u32(4) == 2 && u32(8) == body.size();
    // A binary STL holds 84 bytes of header and count, then 50 per triangle; an ASCII one starts with "solid".
    if (body.size() >= 5 && lower(body.substr(0, 5)) == "solid")
        return true;
    return body.size() >= 84 && u32(80) > 0 && 84 + 50 * u32(80) == body.size();
}

bool download(const std::string &url, const std::string &path, std::string &error, const std::atomic<bool> *stop)
{
    if (!acceptable_file_url(url)) {
        error = _u8L("Meshy gave a download address NIA does not use.");
        return false;
    }
    std::string body;
    bool        ok     = false;
    unsigned    status = 0;
    auto        http   = Http::get(url);
    http.redirect_https_only();
    http.header("User-Agent", ModelSources::user_agent());
    http.size_limit(kFileLimit)
        .timeout_connect(15)
        .timeout_max(1800)
        .on_progress([stop](Http::Progress, bool &cancel) {
            if (stop != nullptr && stop->load())
                cancel = true;
        })
        .on_complete([&](std::string b, unsigned s) {
            ok     = true;
            status = s;
            body   = std::move(b);
        })
        .on_error([&](std::string, std::string e, unsigned s) {
            ok     = false;
            status = s;
            BOOST_LOG_TRIVIAL(warning) << "meshy: download not completed: HTTP " << s << " " << e;
        })
        .perform_sync();
    if (!ok || status != 200) {
        error = stop != nullptr && stop->load() ? _u8L("Stopped.") : _u8L("The model file could not be downloaded from Meshy.");
        return false;
    }
    const bool glb = boost::iends_with(path, ".glb");
    if (!looks_like_model(body, glb)) {
        error = glb ? _u8L("Meshy's file is not a GLB model.") : _u8L("Meshy's file is not an STL model.");
        return false;
    }
    const std::string part = path + ".part";
    {
        boost::nowide::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(body.data(), std::streamsize(body.size()));
        out.close();
        if (!out) {
            boost::system::error_code ec;
            boost::filesystem::remove(part, ec);
            error = _u8L("The model file could not be written.");
            return false;
        }
    }
    boost::system::error_code ec;
    boost::filesystem::rename(part, path, ec);
    if (ec) {
        boost::filesystem::remove(part, ec);
        error = _u8L("The model file could not be written.");
        return false;
    }
    BOOST_LOG_TRIVIAL(info) << "meshy: model file saved, " << body.size() << " bytes";
    return true;
}

bool valid_task_id(const std::string &task)
{
    return !task.empty() && task.size() <= 64 &&
           std::all_of(task.begin(), task.end(), [](unsigned char c) { return std::isalnum(c) || c == '-'; });
}

bool save_history(const std::string &dir, const HistoryEntry &entry, std::string &error)
{
    namespace fs = boost::filesystem;
    if (!valid_task_id(entry.task) || entry.file.empty()) {
        error = _u8L("This model could not be added to the history.");
        return false;
    }
    boost::system::error_code dec;
    fs::create_directories(fs::path(dir), dec);
    json j;
    j["version"]  = kHistoryVersion;
    j["task"]     = entry.task;
    j["kind"]     = entry.kind;
    j["asked"]    = entry.asked;
    j["model"]    = entry.model;
    j["file"]     = entry.file;
    j["size_mm"]  = entry.size_mm;
    j["colours"]  = entry.colours;
    j["credits"]  = entry.credits;
    j["sent"]     = entry.sent;
    j["fetched"]  = entry.fetched;
    const fs::path to  = fs::path(dir) / (entry.task + ".json");
    const fs::path tmp = fs::path(dir) / (entry.task + ".json.tmp");
    {
        boost::nowide::ofstream out(tmp.string(), std::ios::binary | std::ios::trunc);
        out << j.dump(1);
        if (!out.good()) {
            out.close();
            boost::system::error_code rec;
            fs::remove(tmp, rec);
            error = _u8L("This model could not be added to the history.");
            return false;
        }
    }
    boost::system::error_code ec;
    fs::rename(tmp, to, ec);
    if (ec) {
        fs::remove(tmp, ec);
        error = _u8L("This model could not be added to the history.");
        return false;
    }
    return true;
}

std::vector<HistoryEntry> history(const std::string &dir)
{
    namespace fs = boost::filesystem;
    std::vector<HistoryEntry> out;
    boost::system::error_code ec;
    if (!fs::is_directory(fs::path(dir), ec))
        return out;
    std::vector<std::string> recorded_files;
    for (fs::directory_iterator it(fs::path(dir), ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        boost::system::error_code jec;
        if (p.extension() != ".json" || !valid_task_id(p.stem().string()) || !fs::is_regular_file(fs::symlink_status(p, jec)))
            continue;
        std::string text;
        {
            boost::nowide::ifstream in(p.string(), std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        if (text.size() > kJsonLimit)
            continue;
        const json j = json::parse(text, nullptr, false);
        if (!j.is_object())
            continue;
        HistoryEntry e;
        auto str = [&](const char *k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
        auto num = [&](const char *k, long long dflt) { return j.contains(k) && j[k].is_number_integer() ? j[k].get<long long>() : dflt; };
        e.task     = str("task");
        e.kind     = str("kind");
        e.asked    = str("asked");
        e.model    = str("model");
        e.file     = str("file");
        // A record is local, editable text: values outside what NIA writes are read as unknown, never used as given.
        if (num("version", kHistoryVersion) > kHistoryVersion)
            continue;
        // Checked as read, before any narrowing: a value that would wrap is read as unknown.
        const long long size = num("size_mm", 0);
        e.size_mm  = size >= kSizeMinMm && size <= kSizeMaxMm ? int(size) : 0;
        e.colours  = j.contains("colours") && j["colours"].is_boolean() && j["colours"].get<bool>();
        const long long credits = num("credits", -1);
        e.credits  = credits >= 0 && credits <= 100000 ? int(credits) : -1;
        // Times from 1970 to 2100 (Unix seconds); anything else is read as unknown.
        auto when  = [&](const char *k) { const long long t = num(k, 0); return t > 0 && t < 4102444800LL ? t : 0LL; };
        e.sent     = when("sent");
        e.fetched  = when("fetched");
        e.recorded = true;
        // The record names its own file, in this folder, of this task: nothing else is loaded from it. (Its own error
        // code: the folder walk's must only report the walk.)
        boost::system::error_code fec;
        // A link is never followed: the model must be a regular file itself (as in the walk below, Load and Delete).
        if (e.task != p.stem().string() || (e.file != e.task + ".stl" && e.file != e.task + ".glb") ||
            !fs::is_regular_file(fs::symlink_status(fs::path(dir) / e.file, fec)))
            continue;
        recorded_files.push_back(e.file);
        out.push_back(std::move(e));
    }
    boost::system::error_code ec2; // the second walk's own code: an error ending the first does not skip it
    for (fs::directory_iterator it(fs::path(dir), ec2), end; !ec2 && it != end; it.increment(ec2)) {
        const fs::path p = it->path();
        const std::string ext = p.extension().string();
        boost::system::error_code rec;
        if (!fs::is_regular_file(fs::symlink_status(p, rec)))
            continue;
        if ((ext != ".stl" && ext != ".glb") || !valid_task_id(p.stem().string()) ||
            std::find(recorded_files.begin(), recorded_files.end(), p.filename().string()) != recorded_files.end())
            continue;
        HistoryEntry e;
        e.task    = p.stem().string();
        e.file    = p.filename().string();
        e.colours = ext == ".glb";
        boost::system::error_code tec;
        const std::time_t t = fs::last_write_time(p, tec);
        e.fetched = tec ? 0 : (long long) t;
        out.push_back(std::move(e));
    }
    if (ec || ec2)
        BOOST_LOG_TRIVIAL(warning) << "meshy: the history folder could not be read completely: " << (ec ? ec : ec2).message();
    std::sort(out.begin(), out.end(), [](const HistoryEntry &a, const HistoryEntry &b) {
        return a.fetched != b.fetched ? a.fetched > b.fetched : a.task < b.task;
    });
    return out;
}

bool remove_history(const std::string &dir, const std::string &task, std::string &error)
{
    namespace fs = boost::filesystem;
    if (!valid_task_id(task)) {
        error = _u8L("This model could not be deleted.");
        return false;
    }
    // Only regular files of this task, in this folder; the model first, and its record only once the model is gone (a
    // record left without its model is not listed; a model left without its record is listed as one without a record).
    bool ok = true;
    for (const char *ext : {".stl", ".glb"}) {
        boost::system::error_code ec;
        const fs::path p = fs::path(dir) / (task + ext);
        const fs::file_status st = fs::symlink_status(p, ec);
        if (!fs::exists(st))
            continue;
        if (!fs::is_regular_file(st)) {
            ok = false;
            continue;
        }
        fs::remove(p, ec);
        if (ec)
            ok = false;
    }
    if (ok) {
        boost::system::error_code ec;
        const fs::path p = fs::path(dir) / (task + ".json");
        const fs::file_status st = fs::symlink_status(p, ec);
        if (fs::exists(st)) {
            if (!fs::is_regular_file(st))
                ok = false;
            else {
                fs::remove(p, ec);
                if (ec)
                    ok = false;
            }
        }
    }
    if (!ok)
        error = _u8L("This model could not be deleted.");
    return ok;
}

}} // namespace Slic3r::Meshy
