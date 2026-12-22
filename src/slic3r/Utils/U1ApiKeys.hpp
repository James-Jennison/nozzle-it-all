#ifndef slic3r_U1ApiKeys_hpp_
#define slic3r_U1ApiKeys_hpp_

#include <string>
#include <utility>
#include <vector>

#include "Http.hpp"

namespace Slic3r {

// The Moonraker API key of each saved printer, for the checked print, the job watcher, the live views and the fleet.
// OrcaSlicer's own Moonraker host sends the key of the printer preset it was made from; these classes are made from an
// address only, so without this a printer whose Moonraker asks for a key would answer the plain upload and refuse
// everything else. A key is only ever sent to the address it was saved with (the host and port, compared as the job
// records compare printers), never to another host.
namespace U1ApiKeys {

// Replaces what is remembered with *keys*: one pair of (the printer's address as typed, its key) for every printer that
// has a key. Called on the main thread whenever the saved printers may have changed; safe to read from any thread.
void set_all(std::vector<std::pair<std::string, std::string>> keys);

// The key saved for the printer *url* belongs to (a base URL, a request URL or a bare address), or "" when it has none.
std::string for_url(const std::string &url);

// Http::get / Http::post for *url*, with the key for it.
inline Http get(const std::string &url) { Http http = Http::get(url); if (const std::string key = for_url(url); !key.empty()) http.header("X-Api-Key", key); return http; }
inline Http post(const std::string &url) { Http http = Http::post(url); if (const std::string key = for_url(url); !key.empty()) http.header("X-Api-Key", key); return http; }

} // namespace U1ApiKeys
} // namespace Slic3r

#endif
