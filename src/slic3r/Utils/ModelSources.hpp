#pragma once

#include <memory>
#include <string>
#include <cstddef>
#include <utility>
#include <vector>

// Where "Find models" looks: one interface, one adapter per provider, each using only that provider's official,
// documented way in (report/MODEL_SOURCES_INTEGRATION.md). An item carries what the person and the project need to
// credit it: its creator, page and licence. Parsing is wx-free and unit-tested on real responses (tests/data/model_sources).
namespace Slic3r { namespace ModelSources {

struct File
{
    std::string id, name, url;
    std::string note;        // what kind of file it is, when the provider says ("Watertight, stl, scale in m")
    long long   size = -1;   // bytes; -1 when not given
    bool        printable = true; // false where the provider says it is not meant for printing
};

struct Item
{
    std::string       source, id, name, url, creator, licence, thumbnail;
    int               remix = -1;                 // 1 allowed, 0 not allowed, -1 not said
    bool              attribution_required = true; // false only where the licence says no credit is needed
    std::vector<File> files;                      // filled from the search where the provider gives them there
};

struct Page
{
    long long         total = -1; // -1 when the provider does not say
    bool              more = false;
    std::vector<Item> items;
    std::string       error;
};

constexpr int kPerPage = 24;

// --- parsing (unit-tested) -------------------------------------------------------------------------------------------

std::string strip_html(const std::string &html);

// Wikimedia Commons: MediaWiki API, generator=search over files of type 3D (STL), with imageinfo and extmetadata.
std::string commons_search_url(const std::string &query, int offset);
Page        parse_commons(const std::string &json);

// Smithsonian Open Access: api.si.edu with an api.data.gov key, 3D models only.
std::string smithsonian_search_url(const std::string &query, int start); // the key goes in the X-Api-Key header, never in the address
Page        parse_smithsonian(const std::string &json);

// NASA 3D Resources: the official GitHub mirror (nasa/NASA-3D-Resources), its "3D Printing" folder, one item a folder.
std::string       nasa_tree_url();
std::vector<Item> parse_nasa_tree(const std::string &json);
Page              nasa_search(const std::vector<Item> &all, const std::string &query, int page);

// One line for the project: what it is, by whom, where, under which licence.
std::string attribution(const Item &item, const std::string &source_name);

// --- the sources ----------------------------------------------------------------------------------------------------

// What a source needs from the app's settings and the keychain: read on the main thread by Source::access() and
// handed by value to the worker that searches or lists files, so neither is read off the main thread.
struct Access
{
    std::string base;  // the service's API address
    std::string key;   // the API key
    std::string token; // the person's sign-in, where there is one
};

class Source
{
public:
    virtual ~Source() = default;
    virtual std::string id() const   = 0; // stable: "myminifactory", "commons", "nasa", "smithsonian"
    virtual std::string name() const = 0;
    virtual std::string rules() const = 0;                         // untranslated: what this source gives and asks
    virtual std::string missing() const { return {}; }            // untranslated: what it still needs (a key), empty when ready
    virtual bool        sign_in_to_download() const { return false; }
    virtual Access      access() const { return {}; } // main thread only
    virtual Page        search(const std::string &query, int page, const Access &access) = 0;
    virtual std::vector<File> files(const Item &item, std::string *error, const Access &) { return item.files; }
};

std::vector<std::unique_ptr<Source>> make_sources();

// --- network and keychain -------------------------------------------------------------------------------------------

using Headers = std::vector<std::pair<std::string, std::string>>;

constexpr size_t kAnswerLimit = size_t(32) << 20;  // an API answer or a thumbnail
constexpr size_t kFileLimit   = size_t(512) << 20; // one model file

std::string user_agent();
// Whether a key, token or secret may be sent to *url*: https to *domain* or one of its subdomains, or this computer
// itself (a stand-in service for tests). Anything else, such as an address changed in the configuration, is refused.
bool        may_send_secret(const std::string &url, const std::string &domain);
std::string get(const std::string &url, std::string *error, const std::string &bearer = {}, const Headers &headers = {}, size_t limit = kAnswerLimit);
// At most kFileLimit bytes; written to "<path>.part" and renamed, so a failed download leaves no file at *path*.
bool        download(const std::string &url, const std::string &path, std::string *error, const std::string &bearer = {});
std::string load_secret(const std::string &service, const std::string &which);
bool        save_secret(const std::string &service, const std::string &which, const std::string &value); // false: kept for this run only

constexpr const char *kKeysService = "NozzleItAll/ModelSources";

}} // namespace Slic3r::ModelSources
