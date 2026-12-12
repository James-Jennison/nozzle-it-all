#pragma once

// Whether NIA may move things now (Utils/NIAMotion.hpp holds the timing): the app's "nia_motion" setting
// (Preferences > General, on by default) and the system's own wish for reduced motion (GTK's gtk-enable-animations,
// Windows' client-area animation setting, macOS's Reduce motion). Read each time, so a change applies at once.
namespace Slic3r { namespace GUI { namespace NIAMotion {

/// True when both the setting and the system allow motion.
bool allowed();

/// True unless the system asks for reduced motion.
bool system_allows();

}}} // namespace Slic3r::GUI::NIAMotion
