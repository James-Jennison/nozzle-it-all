#include "NIAStallWatch.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>
#include <thread>

#include <boost/log/trivial.hpp>
#include <boost/nowide/cstdio.hpp>

#include "slic3r/GUI/GUI_App.hpp"

namespace Slic3r { namespace GUI { namespace NIAStallWatch {

namespace {
using Clock = std::chrono::steady_clock;

struct State
{
    std::atomic<bool>      stop{false};
    std::atomic<long long> answered{0}; // the number of the last ping the main thread answered
};

std::shared_ptr<State> g_state;
std::thread            g_thread;

long long since_epoch_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

void write_line(const std::string &file, long long began_ms, long long waited_ms)
{
    if (FILE *f = boost::nowide::fopen(file.c_str(), "a")) {
        const std::time_t t = std::time_t(began_ms / 1000);
        char              when[32];
        std::strftime(when, sizeof(when), "%H:%M:%S", std::localtime(&t));
        std::fprintf(f, "%s.%03lld stall %lld ms\n", when, began_ms % 1000, waited_ms);
        std::fclose(f);
    }
}
} // namespace

void start()
{
    const char *file = std::getenv("NIA_STALL_WATCH");
    if (file == nullptr || *file == '\0' || g_state)
        return;
    g_state = std::make_shared<State>();
    BOOST_LOG_TRIVIAL(info) << "stall watch: writing main-thread waits over 500 ms to " << file;
    g_thread = std::thread([state = g_state, path = std::string(file)]() {
        long long sent = 0;
        while (!state->stop) {
            const long long ping      = ++sent;
            const auto      began     = Clock::now();
            const long long began_ms  = since_epoch_ms();
            // The answer only sets a number in the shared state, which outlives the app's windows.
            wxGetApp().CallAfter([state, ping]() { state->answered = ping; });
            while (!state->stop && state->answered < ping)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            const long long waited = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count();
            if (!state->stop && waited > 500)
                write_line(path, began_ms, waited);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
}

void stop()
{
    if (!g_state)
        return;
    g_state->stop = true;
    if (g_thread.joinable())
        g_thread.join();
}

}}} // namespace Slic3r::GUI::NIAStallWatch
