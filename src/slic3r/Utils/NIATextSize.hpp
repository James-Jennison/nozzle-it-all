#pragma once

#include <string>
#include <vector>

// The app's text size setting, 100% to 200%: one factor applied to every font the app makes (its own widget fonts, the
// default window font and, through the layout unit em, the 3D view's overlays), read once when the app starts.
// No wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace NIATextSize {

/// The choices offered, in percent.
const std::vector<int> &choices();

/// The percent stored in the app config under "nia_text_size": one of choices(); anything else, or nothing, is 100.
int parse(const std::string &value);

/// Sets the factor for this run of the app (percent / 100). Called once at startup, before any font is made.
void set_percent(int percent);

/// The factor for this run: 1.0 for 100%, up to 2.0.
float scale();

/// *points* scaled by the factor, rounded, at least 1.
int scaled_points(int points);

}} // namespace Slic3r::NIATextSize
