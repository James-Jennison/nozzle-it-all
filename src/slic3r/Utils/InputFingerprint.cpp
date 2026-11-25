#include "InputFingerprint.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <openssl/evp.h>
#include "SettingsWithoutPage.hpp"

#include "libslic3r/Model.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleSelector.hpp"

namespace Slic3r { namespace InputFingerprint {

namespace {
std::string hex(const unsigned char *d, unsigned n)
{
    static const char *digits = "0123456789abcdef";
    std::string        out;
    for (unsigned i = 0; i < n; ++i) {
        out += digits[d[i] >> 4];
        out += digits[d[i] & 15];
    }
    return out;
}

std::string sha256_bytes(const void *data, size_t size)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned      len = 0;
    EVP_MD_CTX   *ctx = EVP_MD_CTX_new();
    if (ctx == nullptr)
        return {};
    const bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 && EVP_DigestUpdate(ctx, data, size) == 1 && EVP_DigestFinal_ex(ctx, digest, &len) == 1;
    EVP_MD_CTX_free(ctx);
    return ok ? hex(digest, len) : std::string();
}

std::string matrix(const Transform3d &m)
{
    std::string out;
    char        one[32];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            std::snprintf(one, sizeof(one), "%s%.6f", out.empty() ? "" : " ", m(r, c) == 0. ? 0. : m(r, c)); // no "-0.000000"
            out += one;
        }
    return out;
}

void config_lines(std::ostringstream &out, const std::string &prefix, const DynamicPrintConfig &config)
{
    std::vector<std::string> keys = config.keys();
    std::sort(keys.begin(), keys.end());
    for (const std::string &key : keys)
        if (!volatile_key(key))
            out << prefix << key << " = " << config.opt_serialize(key) << "\n";
}

std::string paint(const FacetsAnnotation &facets)
{
    const TriangleSelector::TriangleSplittingData &d = facets.get_data();
    if (d.triangles_to_split.empty())
        return "none";
    std::vector<int> flat;
    for (const auto &t : d.triangles_to_split) {
        flat.push_back(t.triangle_idx);
        flat.push_back(t.bitstream_start_idx);
    }
    std::string bits;
    for (const bool b : d.bitstream)
        bits += b ? '1' : '0';
    return sha256_bytes(flat.data(), flat.size() * sizeof(int)) + sha256_bytes(bits.data(), bits.size()).substr(0, 16);
}
} // namespace

bool volatile_key(const std::string &key)
{
    static const std::set<std::string> keys = {"inherits", "print_settings_id", "filament_settings_id", "printer_settings_id", "compatible_printers",
                                               "compatible_printers_condition", "compatible_prints", "compatible_prints_condition",
                                               "different_settings_to_system", "version", "upward_compatible_machine", "print_host", "print_host_webui",
                                               "host_type"};
    // Credentials (a printer's serial number, keys, passwords) are never part of what is kept or compared.
    return keys.count(key) != 0 || key.rfind("printhost_", 0) == 0 || SettingsWithoutPage::is_secret(key);
}

std::string canonical(const DynamicPrintConfig &config, const PlateObjects &objects, int plate)
{
    std::ostringstream out;
    out << "fingerprint = " << kVersion << "\n";
    out << "plate = " << plate << "\n";
    config_lines(out, "config ", config);
    for (size_t i = 0; i < objects.size(); ++i) {
        const ModelObject *object = objects[i].first;
        if (object == nullptr)
            continue;
        const std::string o = "object " + std::to_string(i) + " ";
        out << o << "name = " << object->name << "\n";
        config_lines(out, o + "config ", object->config.get());
        out << o << "layer heights =";
        for (const coordf_t h : object->layer_height_profile.get())
            out << " " << h;
        out << "\n";
        for (const auto &[range, cfg] : object->layer_config_ranges) {
            char r[64];
            std::snprintf(r, sizeof(r), "layer range %.4f-%.4f ", range.first, range.second);
            config_lines(out, o + r, cfg.get());
        }
        for (const int j : objects[i].second)
            if (j >= 0 && size_t(j) < object->instances.size())
                out << o << "instance " << j << " placement = " << matrix(object->instances[size_t(j)]->get_matrix()) << "\n";
        for (size_t k = 0; k < object->volumes.size(); ++k) {
            const ModelVolume *v = object->volumes[k];
            const std::string  p = o + "volume " + std::to_string(k) + " ";
            const auto        &its = v->mesh().its;
            out << p << "type = " << int(v->type()) << "\n";
            out << p << "placement = " << matrix(v->get_matrix()) << "\n";
            out << p << "mesh = " << sha256_bytes(its.vertices.data(), its.vertices.size() * sizeof(its.vertices[0]))
                << sha256_bytes(its.indices.data(), its.indices.size() * sizeof(its.indices[0])).substr(0, 16) << "\n";
            config_lines(out, p + "config ", v->config.get());
            out << p << "paint colour = " << paint(v->mmu_segmentation_facets) << "\n";
            out << p << "paint supports = " << paint(v->supported_facets) << "\n";
            out << p << "paint seam = " << paint(v->seam_facets) << "\n";
            out << p << "paint fuzzy skin = " << paint(v->fuzzy_skin_facets) << "\n";
        }
    }
    return out.str();
}

std::string sha256_hex(const std::string &text) { return sha256_bytes(text.data(), text.size()); }

std::vector<std::string> differences(const std::string &before, const std::string &after)
{
    auto parse = [](const std::string &text) {
        std::vector<std::pair<std::string, std::string>> lines;
        std::istringstream                               in(text);
        std::string                                      line;
        while (std::getline(in, line)) {
            const size_t eq = line.find(" = ");
            if (eq == std::string::npos) {
                const size_t bare = line.rfind(" =");
                if (bare != std::string::npos && bare + 2 == line.size())
                    lines.emplace_back(line.substr(0, bare), "");
                continue;
            }
            lines.emplace_back(line.substr(0, eq), line.substr(eq + 3));
        }
        return lines;
    };
    const auto a = parse(before), b = parse(after);
    std::map<std::string, std::string> ma(a.begin(), a.end()), mb(b.begin(), b.end());
    auto show = [](const std::string &v) { return v.size() > 40 ? std::string() : v; };
    std::vector<std::string> out;
    for (const auto &[label, value] : a) {
        const auto it = mb.find(label);
        if (it == mb.end())
            out.push_back(label + ": removed");
        else if (it->second != value) {
            const std::string x = show(value), y = show(it->second);
            out.push_back(x.empty() || y.empty() ? label + ": changed" : label + ": " + x + " -> " + y);
        }
    }
    for (const auto &[label, value] : b)
        if (ma.count(label) == 0)
            out.push_back(label + ": added");
    return out;
}

}} // namespace Slic3r::InputFingerprint
