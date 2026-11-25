#include "ModelSources.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <exception>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <boost/filesystem/operations.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <wx/secretstore.h>
#include <wx/string.h>

#include "libslic3r_version.h"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/MyMiniFactory.hpp"

namespace Slic3r { namespace ModelSources {

namespace {
using json = nlohmann::json;

std::string str(const json &j, const char *key)
{
    if (!j.is_object() || !j.contains(key))
        return {};
    const json &v = j[key];
    return v.is_string() ? v.get<std::string>() : v.is_number() ? v.dump() : std::string();
}

// Percent-encoding of a URL's path or query value; '/' kept where asked.
std::string encode(const std::string &text, bool keep_slash)
{
    std::string out;
    char        hex[4];
    for (const unsigned char c : text) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || (keep_slash && c == '/'))
            out += char(c);
        else {
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string extension(const std::string &name)
{
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos ? std::string() : lower(name.substr(dot + 1));
}
} // namespace

std::string strip_html(const std::string &html)
{
    std::string out;
    bool        tag = false;
    for (const char c : html) {
        if (c == '<')
            tag = true;
        else if (c == '>')
            tag = false;
        else if (!tag)
            out += c;
    }
    // The few entities MediaWiki writes in names.
    const std::pair<const char *, const char *> entities[] = {{"&amp;", "&"}, {"&quot;", "\""}, {"&#039;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&nbsp;", " "}};
    for (const auto &[from, to] : entities)
        for (size_t at = out.find(from); at != std::string::npos; at = out.find(from, at + 1))
            out.replace(at, std::string(from).size(), to);
    const size_t a = out.find_first_not_of(" \n\t"), b = out.find_last_not_of(" \n\t");
    return a == std::string::npos ? std::string() : out.substr(a, b - a + 1);
}

// --- Wikimedia Commons ---------------------------------------------------------------------------------------------

std::string commons_search_url(const std::string &query, int offset)
{
    return "https://commons.wikimedia.org/w/api.php?action=query&format=json&generator=search&gsrsearch=" + encode("filetype:3d " + query, false) +
           "&gsrnamespace=6&gsrlimit=" + std::to_string(kPerPage) + "&gsroffset=" + std::to_string(std::max(0, offset)) +
           "&prop=imageinfo&iiprop=url%7Csize%7Cmime%7Cextmetadata&iiurlwidth=200"
           "&iiextmetadatafilter=Artist%7CLicenseShortName%7CLicenseUrl%7CAttributionRequired%7CObjectName";
}

Page parse_commons(const std::string &body)
{
    Page       p;
    const json j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        p.error = "The answer could not be read.";
        return p;
    }
    if (j.contains("error")) {
        p.error = str(j["error"], "info");
        return p;
    }
    p.more = j.contains("continue");
    if (!j.contains("query") || !j["query"].contains("pages"))
        return p; // nothing found
    std::vector<std::pair<int, Item>> found;
    for (const auto &[pageid, page] : j["query"]["pages"].items()) {
        if (!page.contains("imageinfo") || !page["imageinfo"].is_array() || page["imageinfo"].empty())
            continue;
        const json &info = page["imageinfo"][0];
        const json  meta = info.value("extmetadata", json::object());
        auto        value = [&meta](const char *k) { return meta.contains(k) ? strip_html(str(meta[k], "value")) : std::string(); };
        Item        it;
        it.source    = "commons";
        it.id        = str(page, "title");
        std::string file = it.id.rfind("File:", 0) == 0 ? it.id.substr(5) : it.id;
        it.name      = value("ObjectName").empty() ? file : value("ObjectName");
        it.url       = str(info, "descriptionurl");
        it.creator   = value("Artist");
        it.licence   = value("LicenseShortName");
        it.attribution_required = lower(value("AttributionRequired")) != "false";
        it.thumbnail = str(info, "thumburl");
        File f;
        f.id   = it.id;
        f.name = file;
        f.url  = str(info, "url");
        f.size = info.value("size", -1LL);
        f.note = "stl";
        it.files.push_back(f);
        found.emplace_back(page.value("index", 0), std::move(it));
    }
    std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (auto &f : found)
        p.items.push_back(std::move(f.second));
    return p;
}

// --- Smithsonian Open Access ---------------------------------------------------------------------------------------

std::string smithsonian_search_url(const std::string &query, int start)
{
    return "https://api.si.edu/openaccess/api/v1.0/search?q=" + encode(query + " AND online_media_type:\"3D Models\"", false) + "&start=" +
           std::to_string(std::max(0, start)) + "&rows=" + std::to_string(kPerPage);
}

Page parse_smithsonian(const std::string &body)
{
    Page       p;
    const json j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        p.error = "The answer could not be read.";
        return p;
    }
    if (j.contains("error")) {
        p.error = j["error"].is_object() ? str(j["error"], "message") : str(j, "error");
        return p;
    }
    if (!j.contains("response") || !j["response"].is_object()) {
        p.error = "The answer could not be read.";
        return p;
    }
    const json &r = j["response"];
    p.total       = r.value("rowCount", -1LL);
    for (const json &row : r.value("rows", json::array())) {
        Item it;
        it.source = "smithsonian";
        it.id     = str(row, "id");
        it.name   = str(row, "title");
        const json dn = row.contains("content") ? row["content"].value("descriptiveNonRepeating", json::object()) : json::object();
        it.url     = str(dn, "record_link").empty() ? str(dn, "guid") : str(dn, "record_link");
        it.creator = str(dn, "data_source");
        it.licence = dn.contains("metadata_usage") ? str(dn["metadata_usage"], "access") : std::string();
        if (dn.contains("online_media") && dn["online_media"].contains("media"))
            for (const json &m : dn["online_media"]["media"]) {
                if (str(m, "type") != "3d_voyager")
                    continue;
                if (it.thumbnail.empty())
                    it.thumbnail = str(m, "thumbnail");
                if (it.licence.empty() && m.contains("usage"))
                    it.licence = str(m["usage"], "access");
                for (const json &res : m.value("resources", json::array())) {
                    const json  attr  = res.contains("attributes") && res["attributes"].is_array() && !res["attributes"].empty() ? res["attributes"][0] : json::object();
                    const std::string kind = lower(str(attr, "MODEL_FILE_TYPE"));
                    // Files this app cannot open are left out: USDZ, and Draco-compressed glTF.
                    if (kind == "usdz" || attr.value("DRACO_COMPRESSED", false))
                        continue;
                    File f;
                    f.id   = str(res, "url");
                    f.url  = str(res, "url");
                    f.name = str(res, "filename");
                    const std::string category = str(res, "category");
                    f.note = category + ", " + kind + (str(attr, "UNITS").empty() ? std::string() : ", scale in " + str(attr, "UNITS"));
                    // Smithsonian marks the meshes made for printing; the scans are not closed and are not.
                    f.printable = lower(category).find("watertight") != std::string::npos || lower(f.name).find("print_ready") != std::string::npos;
                    it.files.push_back(f);
                }
            }
        it.attribution_required = lower(it.licence) != "cc0";
        p.items.push_back(std::move(it));
    }
    p.more = p.total > 0;
    return p;
}

// --- NASA (GitHub mirror) -------------------------------------------------------------------------------------------

std::string nasa_tree_url() { return "https://api.github.com/repos/nasa/NASA-3D-Resources/git/trees/master?recursive=1"; }

std::vector<Item> parse_nasa_tree(const std::string &body)
{
    std::vector<Item> out;
    const json        j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("tree"))
        return out;
    const std::string prefix = "3D Printing/";
    std::map<std::string, Item> by_folder;
    std::vector<std::string>    order;
    for (const json &e : j["tree"]) {
        const std::string path = str(e, "path");
        if (str(e, "type") != "blob" || path.rfind(prefix, 0) != 0)
            continue;
        const std::string rest  = path.substr(prefix.size());
        const size_t      slash = rest.find('/');
        if (slash == std::string::npos)
            continue;
        const std::string folder = rest.substr(0, slash), file = rest.substr(rest.find_last_of('/') + 1);
        if (!by_folder.count(folder)) {
            Item it;
            it.source  = "nasa";
            it.id      = folder;
            it.name    = folder;
            it.url     = "https://github.com/nasa/NASA-3D-Resources/tree/master/" + encode(prefix + folder, true);
            it.creator = "NASA";
            it.licence = "NASA media guidelines: generally not copyrighted in the US; credit NASA; no NASA endorsement implied";
            by_folder[folder] = it;
            order.push_back(folder);
        }
        Item &it = by_folder[folder];
        const std::string raw = "https://raw.githubusercontent.com/nasa/NASA-3D-Resources/master/" + encode(path, true);
        const std::string ext = extension(file);
        if ((ext == "png" || ext == "jpg" || ext == "jpeg") && it.thumbnail.empty())
            it.thumbnail = raw;
        else if (ext == "stl" || ext == "obj" || ext == "3mf" || ext == "zip") {
            File f;
            f.id   = path;
            f.name = file;
            f.url  = raw;
            f.size = e.value("size", -1LL);
            f.note = ext;
            it.files.push_back(f);
        }
    }
    for (const std::string &folder : order)
        if (!by_folder[folder].files.empty())
            out.push_back(by_folder[folder]);
    return out;
}

Page nasa_search(const std::vector<Item> &all, const std::string &query, int page)
{
    std::vector<std::string> words;
    std::istringstream       in(lower(query));
    for (std::string w; in >> w;)
        words.push_back(w);
    std::vector<const Item *> hit;
    for (const Item &it : all) {
        const std::string name = lower(it.name);
        if (std::all_of(words.begin(), words.end(), [&name](const std::string &w) { return name.find(w) != std::string::npos; }))
            hit.push_back(&it);
    }
    Page   p;
    p.total            = (long long) hit.size();
    const size_t from  = size_t(std::max(0, page - 1)) * kPerPage;
    for (size_t i = from; i < hit.size() && i < from + kPerPage; ++i)
        p.items.push_back(*hit[i]);
    p.more = from + kPerPage < hit.size();
    return p;
}

std::string attribution(const Item &item, const std::string &source_name)
{
    std::string out = "\"" + item.name + "\"";
    if (!item.creator.empty())
        out += " by " + item.creator;
    out += ", from " + source_name + ", " + item.url;
    if (!item.licence.empty())
        out += ". Licence: " + item.licence;
    return out;
}

// --- network and keychain -------------------------------------------------------------------------------------------

std::string user_agent() { return std::string("NozzleItAllDesktop/") + NIA_DESKTOP_VERSION + " (3D printing slicer; model search)"; }

bool may_send_secret(const std::string &url, const std::string &domain)
{
    const size_t sep = url.find("://");
    if (sep == std::string::npos)
        return false;
    std::string scheme = url.substr(0, sep);
    const size_t start = sep + 3;
    const size_t end   = url.find_first_of("/?#", start);
    std::string  host  = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (host.find('@') != std::string::npos)
        return false; // credentials in the address: never
    if (!host.empty() && host.front() == '[') {
        const size_t close = host.find(']');
        host               = close == std::string::npos ? std::string() : host.substr(0, close + 1);
    } else
        host = host.substr(0, host.find(':'));
    for (std::string *s : {&scheme, &host})
        std::transform(s->begin(), s->end(), s->begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (host == "localhost" || host == "127.0.0.1" || host == "[::1]")
        return scheme == "http" || scheme == "https";
    if (scheme != "https" || domain.empty())
        return false;
    return host == domain || (host.size() > domain.size() + 1 && host.compare(host.size() - domain.size(), domain.size(), domain) == 0 &&
                              host[host.size() - domain.size() - 1] == '.');
}

std::string get(const std::string &url, std::string *error, const std::string &bearer, const Headers &headers, size_t limit)
{
    std::string body;
    auto        http = Http::get(url);
    http.header("User-Agent", user_agent());
    // A redirect may only go to https. curl sends neither this Authorization header nor other credentials on to another
    // host when it follows one.
    http.redirect_https_only();
    if (!bearer.empty())
        http.header("Authorization", "Bearer " + bearer);
    for (const auto &h : headers)
        http.header(h.first, h.second);
    http.size_limit(limit)
        .timeout_connect(10)
        .timeout_max(600)
        .on_complete([&](std::string b, unsigned) { body = std::move(b); })
        .on_error([&](std::string, std::string e, unsigned status) {
            if (error)
                *error = "HTTP " + std::to_string(status) + (e.empty() ? std::string() : ": " + e);
            body.clear();
        })
        .perform_sync();
    return body;
}

bool download(const std::string &url, const std::string &path, std::string *error, const std::string &bearer)
{
    std::string err;
    const std::string body = get(url, &err, bearer, {}, kFileLimit);
    if (!err.empty() || body.empty()) {
        if (error)
            *error = err.empty() ? "The file was empty." : err;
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
            if (error)
                *error = "The file could not be written.";
            return false;
        }
    }
    boost::system::error_code ec;
    boost::filesystem::rename(part, path, ec);
    if (ec) {
        boost::filesystem::remove(part, ec);
        if (error)
            *error = "The file could not be written.";
        return false;
    }
    return true;
}

namespace {
std::map<std::string, std::string> &session()
{
    static std::map<std::string, std::string> values; // where there is no keychain: this run only, never written
    return values;
}
std::mutex &session_mutex()
{
    static std::mutex m;
    return m;
}
} // namespace

std::string load_secret(const std::string &service, const std::string &which)
{
    wxSecretStore  store = wxSecretStore::GetDefault();
    wxString       user;
    wxSecretValue  value;
    const wxString name = wxString::FromUTF8(service + "/" + which);
    if (store.IsOk() && store.Load(name, user, value))
        return std::string(static_cast<const char *>(value.GetData()), value.GetSize());
    std::lock_guard<std::mutex> lock(session_mutex());
    const auto it = session().find(service + "/" + which);
    return it == session().end() ? std::string() : it->second;
}

bool save_secret(const std::string &service, const std::string &which, const std::string &value)
{
    wxSecretStore  store = wxSecretStore::GetDefault();
    const wxString name  = wxString::FromUTF8(service + "/" + which);
    std::lock_guard<std::mutex> lock(session_mutex());
    if (value.empty()) {
        session().erase(service + "/" + which);
        if (store.IsOk())
            store.Delete(name);
        return true;
    }
    if (store.IsOk() && store.Save(name, wxString::FromUTF8(which), wxSecretValue(value.size(), value.data()))) {
        session().erase(service + "/" + which);
        return true;
    }
    session()[service + "/" + which] = value;
    BOOST_LOG_TRIVIAL(warning) << "model sources: no system keychain; " << which << " kept for this run only";
    return false;
}

// --- the sources ----------------------------------------------------------------------------------------------------

namespace {
class MyMiniFactorySource : public Source
{
public:
    std::string id() const override { return "myminifactory"; }
    std::string name() const override { return "MyMiniFactory"; }
    std::string rules() const override { return "Searching needs your MyMiniFactory API key; downloading needs you signed in to your MyMiniFactory account."; }
    std::string missing() const override { return MyMiniFactory::load_secret("api_key").empty() ? "No MyMiniFactory API key is saved." : std::string(); }
    bool        sign_in_to_download() const override { return true; }
    Access      access() const override
    {
        Access a;
        a.base  = MyMiniFactory::api_base();
        a.key   = MyMiniFactory::load_secret("api_key");
        a.token = MyMiniFactory::load_secret("access_token");
        return a;
    }
    Page search(const std::string &query, int page, const Access &access) override
    {
        const MyMiniFactory::Page m = MyMiniFactory::search(access.base, access.key, query, page);
        Page                      p;
        p.total = m.total;
        p.error = m.error;
        p.more  = (long long) (page * kPerPage) < m.total;
        for (const MyMiniFactory::Item &x : m.items) {
            Item it;
            it.source    = id();
            it.id        = std::to_string(x.id);
            it.name      = x.name;
            it.url       = x.url;
            it.creator   = x.designer_name.empty() ? x.designer : x.designer_name;
            it.licence   = x.license;
            it.thumbnail = x.thumbnail;
            it.remix     = x.remix();
            p.items.push_back(std::move(it));
        }
        return p;
    }
    std::vector<File> files(const Item &item, std::string *error, const Access &access) override
    {
        std::vector<File> out;
        long long         oid = 0;
        try {
            oid = std::stoll(item.id);
        } catch (const std::exception &) {
            return out;
        }
        for (const MyMiniFactory::File &x : MyMiniFactory::files(access.base, access.key, access.token, oid, error)) {
            File f;
            f.id   = std::to_string(x.id);
            f.name = x.filename;
            f.url  = x.download_url;
            f.size = x.size;
            out.push_back(std::move(f));
        }
        return out;
    }
};

class CommonsSource : public Source
{
public:
    std::string id() const override { return "commons"; }
    std::string name() const override { return "Wikimedia Commons"; }
    std::string rules() const override { return "STL files, each under its own licence; its creator is credited where the licence asks for it."; }
    Page        search(const std::string &query, int page, const Access &) override
    {
        std::string error;
        const std::string body = get(commons_search_url(query, (page - 1) * kPerPage), &error);
        Page p = parse_commons(body);
        if (!error.empty())
            p.error = error;
        return p;
    }
};

class NasaSource : public Source
{
    std::vector<Item> m_all;
    std::mutex        m_mutex;

public:
    std::string id() const override { return "nasa"; }
    std::string name() const override { return "NASA 3D Resources"; }
    std::string rules() const override
    {
        return "NASA's printable models, from its official GitHub copy. Generally not copyrighted in the US; NASA is credited, and no NASA "
               "endorsement is implied.";
    }
    Page search(const std::string &query, int page, const Access &) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_all.empty()) {
            std::string error;
            m_all = parse_nasa_tree(get(nasa_tree_url(), &error));
            if (m_all.empty()) {
                Page p;
                p.error = error.empty() ? "NASA's list of models could not be read." : error;
                return p;
            }
        }
        return nasa_search(m_all, query, page);
    }
};

class SmithsonianSource : public Source
{
public:
    std::string id() const override { return "smithsonian"; }
    std::string name() const override { return "Smithsonian Open Access"; }
    std::string rules() const override
    {
        return "3D scans and models from the Smithsonian, CC0. Only the files marked watertight or print-ready are made for printing; many are "
               "in metres.";
    }
    std::string missing() const override
    {
        return load_secret(kKeysService, "smithsonian_api_key").empty() ? "No api.data.gov key for the Smithsonian is saved." : std::string();
    }
    Access access() const override
    {
        Access a;
        a.key = load_secret(kKeysService, "smithsonian_api_key");
        return a;
    }
    Page search(const std::string &query, int page, const Access &access) override
    {
        std::string       error;
        const std::string body = get(smithsonian_search_url(query, (page - 1) * kPerPage), &error, {}, {{"X-Api-Key", access.key}});
        Page              p    = parse_smithsonian(body);
        if (!error.empty())
            p.error = error;
        p.more = p.total > (long long) page * kPerPage;
        return p;
    }
};
} // namespace

std::vector<std::unique_ptr<Source>> make_sources()
{
    std::vector<std::unique_ptr<Source>> out;
    out.push_back(std::make_unique<MyMiniFactorySource>());
    out.push_back(std::make_unique<CommonsSource>());
    out.push_back(std::make_unique<NasaSource>());
    out.push_back(std::make_unique<SmithsonianSource>());
    return out;
}

}} // namespace Slic3r::ModelSources
