#pragma once

#include <string>
#include <vector>

namespace Slic3r {

/// Post-processing scripts set in the process run on the G-code of every export and upload. A list of them runs only
/// after a person has allowed that exact list on this computer; the allowed lists are kept by their digest. Safe to
/// read from the slicing thread.
namespace PostProcessApproval {

/// SHA-256, in hex, of the scripts as they would run, one per line.
std::string digest(const std::vector<std::string> &scripts);

/// Takes the allowed digests as stored ("digest;digest;..."), replacing what was held.
void load(const std::string &stored);
bool is_allowed(const std::string &digest);
/// Adds *digest* and returns the text to store.
std::string allow(const std::string &digest);

/// The scripts of a post_process value as the runner runs them: each entry's lines, trimmed, blank ones left out.
std::vector<std::string> scripts_that_run(const std::vector<std::string> &post_process);

} // namespace PostProcessApproval
} // namespace Slic3r
