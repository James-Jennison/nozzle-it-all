#include "NIAMotionGUI.hpp"

#include <string>

#include "libslic3r/AppConfig.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/Utils/NIAMotion.hpp"

#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace Slic3r { namespace GUI { namespace NIAMotion {

bool system_allows()
{
#ifdef __WXGTK__
    gboolean enabled = TRUE;
    if (GtkSettings *settings = gtk_settings_get_default())
        g_object_get(settings, "gtk-enable-animations", &enabled, nullptr);
    return enabled != FALSE;
#elif defined(_WIN32)
    BOOL enabled = TRUE;
    return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) || enabled != FALSE;
#elif defined(__APPLE__)
    // macOS's Reduce motion (System Settings > Accessibility > Display), as the system keeps it.
    Boolean found = false;
    const Boolean reduce = CFPreferencesGetAppBooleanValue(CFSTR("reduceMotion"), CFSTR("com.apple.universalaccess"), &found);
    return !(found && reduce);
#else
    return true;
#endif
}

bool allowed()
{
    const AppConfig *config = wxGetApp().app_config;
    if (config != nullptr && !Slic3r::NIAMotion::setting_on(config->get("nia_motion")))
        return false;
    return system_allows();
}

}}} // namespace Slic3r::GUI::NIAMotion
