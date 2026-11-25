#include "MyMiniFactory.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <vector>

#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <wx/secretstore.h>
#include <wx/string.h>

#include "libslic3r/AppConfig.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/Utils/Http.hpp"

namespace Slic3r { namespace MyMiniFactory {

namespace {
using json = nlohmann::json;

std::string text(const json &j, const char *key)
{
    if (!j.is_object() || !j.contains(key))
        return {};
    const json &v = j[key];
    if (v.is_string())
        return v.get<std::string>();
    if (v.is_number_integer())
        return std::to_string(v.get<long long>());
    return {};
}

long long number(const json &j, const char *key, long long otherwise)
{
    if (!j.is_object() || !j.contains(key))
        return otherwise;
    const json &v = j[key];
    if (v.is_number_integer())
        return v.get<long long>();
    if (v.is_string())
        try {
            return std::stoll(v.get<std::string>()); // the documented "size" is a string of bytes
        } catch (const std::exception &) {}
    return otherwise;
}

Item item_of(const json &o)
{
    Item it;
    it.id      = number(o, "id", 0);
    it.name    = text(o, "name");
    it.url     = text(o, "url");
    it.license = text(o, "license");
    if (o.contains("designer") && o["designer"].is_object()) {
        const json &d    = o["designer"];
        it.designer      = text(d, "username");
        it.designer_name = text(d, "name");
        it.designer_url  = text(d, "profile_url");
    }
    if (o.contains("images") && o["images"].is_array()) {
        // The primary picture, else the first; its thumbnail size.
        const json *chosen = nullptr;
        for (const json &img : o["images"])
            if (chosen == nullptr || (img.is_object() && img.value("is_primary", false)))
                chosen = &img;
        if (chosen != nullptr && chosen->contains("thumbnail") && (*chosen)["thumbnail"].is_object())
            it.thumbnail = text((*chosen)["thumbnail"], "url");
    }
    if (o.contains("licenses") && o["licenses"].is_array())
        for (const json &l : o["licenses"])
            if (l.is_object())
                it.licences.push_back({text(l, "type"), l.value("value", false)});
    return it;
}
} // namespace

int Item::remix() const
{
    for (const Licence &l : licences)
        if (l.type == "remix")
            return l.value ? 1 : 0;
    return -1;
}

Page parse_search(const std::string &body)
{
    Page p;
    const json j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("items") || !j["items"].is_array()) {
        p.error = "The answer could not be read.";
        if (!j.is_discarded() && j.is_object() && j.contains("error"))
            p.error = j["error"].is_string() ? j["error"].get<std::string>() : j["error"].dump();
        return p;
    }
    p.total = number(j, "total_count", 0);
    for (const json &o : j["items"])
        if (o.is_object())
            p.items.push_back(item_of(o));
    return p;
}

Item parse_object(const std::string &body)
{
    const json j = json::parse(body, nullptr, false);
    return j.is_discarded() || !j.is_object() ? Item() : item_of(j);
}

std::vector<File> parse_files(const std::string &body, std::string *error)
{
    std::vector<File> out;
    const json        j = json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("items") || !j["items"].is_array()) {
        if (error)
            *error = "The answer could not be read.";
        return out;
    }
    for (const json &f : j["items"]) {
        if (!f.is_object())
            continue;
        File file;
        file.id           = number(f, "id", 0);
        file.filename     = text(f, "filename");
        file.download_url = text(f, "download_url");
        file.thumbnail    = text(f, "thumbnail_url");
        file.size         = number(f, "size", -1);
        out.push_back(std::move(file));
    }
    return out;
}

std::string search_url(const std::string &base, const std::string &key, const std::string &query, int page, int per_page)
{
    return base + "/search?q=" + Http::url_encode(query) + "&page=" + std::to_string(std::max(1, page)) + "&per_page=" + std::to_string(per_page) +
           "&key=" + Http::url_encode(key);
}

std::string files_url(const std::string &base, const std::string &key, long long object_id)
{
    return base + "/objects/" + std::to_string(object_id) + "/files" + (key.empty() ? std::string() : "?key=" + Http::url_encode(key));
}

std::string attribution(const Item &item)
{
    std::string by = item.designer_name.empty() ? item.designer : item.designer_name;
    std::string out = "\"" + item.name + "\"";
    if (!by.empty())
        out += " by " + by;
    out += " on MyMiniFactory, " + item.url;
    if (!item.license.empty())
        out += ". Licence: " + item.license;
    return out;
}

std::string safe_filename(const std::string &name)
{
    std::string out;
    for (const char c : name.substr(name.find_last_of("/\\") == std::string::npos ? 0 : name.find_last_of("/\\") + 1))
        out += (std::string("<>:\"|?*").find(c) != std::string::npos || (unsigned char) c < 32) ? '_' : c;
    if (out.empty() || out == "." || out == "..")
        out = "model";
    return out;
}

// --- network and keychain -------------------------------------------------------------------------------------------

namespace {
constexpr const char *kService = "NozzleItAll/MyMiniFactory";
// Where there is no system keychain, a value is kept for this run only, in memory, and never written anywhere.
std::map<std::string, std::string> &session()
{
    static std::map<std::string, std::string> values;
    return values;
}
} // namespace

std::string api_base()
{
    const std::string set = GUI::wxGetApp().app_config->get("myminifactory_api_base");
    return set.empty() ? std::string("https://www.myminifactory.com/api/v2") : set;
}

std::string load_secret(const std::string &which)
{
    wxSecretStore store = wxSecretStore::GetDefault();
    wxString      user;
    wxSecretValue value;
    if (store.IsOk() && store.Load(wxString(kService) + "/" + wxString::FromUTF8(which), user, value))
        return std::string(static_cast<const char *>(value.GetData()), value.GetSize());
    const auto it = session().find(which);
    return it == session().end() ? std::string() : it->second;
}

bool save_secret(const std::string &which, const std::string &value)
{
    wxSecretStore store = wxSecretStore::GetDefault();
    const wxString service = wxString(kService) + "/" + wxString::FromUTF8(which);
    if (value.empty()) {
        session().erase(which);
        if (store.IsOk())
            store.Delete(service);
        return true;
    }
    if (store.IsOk() && store.Save(service, wxString::FromUTF8(which), wxSecretValue(value.size(), value.data()))) {
        session().erase(which);
        return true;
    }
    session()[which] = value;
    BOOST_LOG_TRIVIAL(warning) << "myminifactory: no system keychain; " << which << " kept for this run only";
    return false;
}

namespace {
std::string get(const std::string &url, bool signed_in, std::string *error)
{
    std::string body;
    auto        http  = Http::get(url);
    const std::string token = signed_in ? load_secret("access_token") : std::string();
    if (!token.empty())
        http.header("Authorization", "Bearer " + token);
    http.timeout_connect(10)
        .timeout_max(30)
        .on_complete([&](std::string b, unsigned) { body = std::move(b); })
        .on_error([&](std::string b, std::string e, unsigned status) {
            if (error)
                *error = "HTTP " + std::to_string(status) + (e.empty() ? std::string() : ": " + e);
            body.clear();
        })
        .perform_sync();
    return body;
}
} // namespace

Page search(const std::string &query, int page)
{
    std::string error;
    const std::string key  = load_secret("api_key");
    if (key.empty()) {
        Page p;
        p.error = "No MyMiniFactory API key is saved.";
        return p;
    }
    const std::string body = get(search_url(api_base(), key, query, page, 24), false, &error);
    Page              p    = parse_search(body);
    if (!error.empty())
        p.error = error;
    BOOST_LOG_TRIVIAL(info) << "myminifactory: search page " << page << ": " << p.items.size() << " of " << p.total << (p.error.empty() ? "" : ", " + p.error);
    return p;
}

std::vector<File> files(long long object_id, std::string *error)
{
    const std::string body = get(files_url(api_base(), load_secret("api_key"), object_id), true, error);
    std::vector<File> out  = parse_files(body, error && error->empty() ? error : nullptr);
    BOOST_LOG_TRIVIAL(info) << "myminifactory: object " << object_id << ": " << out.size() << " files";
    return out;
}

std::string fetch(const std::string &url, std::string *error) { return get(url, false, error); }

bool download(const std::string &url, const std::string &path, std::string *error)
{
    const std::string body = get(url, true, error);
    if (body.empty() || (error && !error->empty()))
        return false;
    boost::nowide::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(body.data(), std::streamsize(body.size()));
    return bool(out);
}

}} // namespace Slic3r::MyMiniFactory
