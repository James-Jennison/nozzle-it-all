#pragma once

#include <map>
#include <string>
#include <vector>

// MyMiniFactory's API (v2), as documented in its own repository (github.com/MyMiniFactory/api-documentation):
// searching and an object's details with the API key; its files' download links only for a person signed in with
// OAuth. By MyMiniFactory's API guidelines, a model shown or imported names its designer and links to its page, and
// its licence stays with it. Parsing is wx-free and unit-tested; the calls and the keychain are in the .cpp.
namespace Slic3r { namespace MyMiniFactory {

struct Licence
{
    std::string type; // "mention", "remix", "commercial-use", "exclusivity", "share", "store"
    bool        value = false;
};

struct Item
{
    long long            id = 0;
    std::string          name, url, designer, designer_name, designer_url, thumbnail, license;
    std::vector<Licence> licences;
    // The designer's own words on remixing, from the licences: true, false, or unknown when not listed.
    int remix() const; // 1 allowed, 0 not allowed, -1 not said
};

struct File
{
    long long   id = 0;
    std::string filename, download_url, thumbnail;
    long long   size = -1; // bytes; -1 when not given
};

struct Page
{
    long long         total = 0;
    std::vector<Item> items;
    std::string       error; // empty when the answer could be read
};

Page              parse_search(const std::string &json);
Item              parse_object(const std::string &json);
std::vector<File> parse_files(const std::string &json, std::string *error = nullptr);

// The address to ask, from the base ("https://www.myminifactory.com/api/v2", or the one set for tests).
std::string search_url(const std::string &base, const std::string &key, const std::string &query, int page, int per_page);
std::string files_url(const std::string &base, const std::string &key, long long object_id);

// What the project keeps of where a model came from, one line: name, designer, page, licence.
std::string attribution(const Item &item);

// A file name safe to write: no path, no characters a file system refuses.
std::string safe_filename(const std::string &name);

// --- not unit-tested: network and keychain -------------------------------------------------------------------------

std::string api_base();      // app config "myminifactory_api_base" when set (a test server), else the official one
std::string load_secret(const std::string &which);           // "api_key", "client_secret", "access_token", "refresh_token"
bool        save_secret(const std::string &which, const std::string &value); // empty removes it

// Safe off the main thread: everything they need is passed in (read on the main thread with api_base() and
// load_secret()). The key and the sign-in go only to MyMiniFactory's own https addresses or to this computer.
Page              search(const std::string &base, const std::string &key, const std::string &query, int page);
std::vector<File> files(const std::string &base, const std::string &key, const std::string &token, long long object_id,
                        std::string *error); // with the person's sign-in when there is one

}} // namespace Slic3r::MyMiniFactory
