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

#ifdef __linux__
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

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

#ifdef __linux__
// Linux only: while the main thread has not answered for 300 ms, it is asked every 100 ms (SIGUSR2) to write its own
// call stack to <file>.stacks, so a long wait shows where it was spent. A measuring aid, not for normal use: glibc lists
// backtrace() as not async-signal-safe (its first call loads libgcc, so it is called once at start;
// backtrace_symbols_fd() is listed as AS-Safe). The handler, the previous SIGUSR2 action and the file are all put back
// by stop(), except the handler: it stays, doing nothing once the file is closed, so a signal already on its way when
// the watch stops cannot meet the default action (which ends the process).
pthread_t        g_main;
std::atomic<int> g_stack_fd{-1};
void      write_stack(int)
{
    const int fd = g_stack_fd.load();
    if (fd < 0)
        return; // the watch has stopped
    void     *frames[48];
    const int n = backtrace(frames, 48);
    static const char head[] = "-- main thread stack\n";
    if (write(fd, head, sizeof(head) - 1) < 0)
        return;
    backtrace_symbols_fd(frames, n, fd);
}
#endif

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
#ifdef __linux__
    g_main     = pthread_self();
    g_stack_fd = ::open((std::string(file) + ".stacks").c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (g_stack_fd >= 0) {
        void *warm[2];
        backtrace(warm, 2);
        struct sigaction sa{};
        sa.sa_handler = write_stack;
        sa.sa_flags   = SA_RESTART;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGUSR2, &sa, nullptr);
    }
#endif
    BOOST_LOG_TRIVIAL(info) << "stall watch: writing main-thread waits over 500 ms to " << file;
    g_thread = std::thread([state = g_state, path = std::string(file)]() {
        long long sent = 0;
        while (!state->stop) {
            const long long ping      = ++sent;
            const auto      began     = Clock::now();
            const long long began_ms  = since_epoch_ms();
            // The answer only sets a number in the shared state, which outlives the app's windows.
            wxGetApp().CallAfter([state, ping]() { state->answered = ping; });
            int sampled = 0;
            while (!state->stop && state->answered < ping) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
#ifdef __linux__
                const auto waited_now = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count();
                if (g_stack_fd >= 0 && waited_now >= 300 + 100 * sampled && sampled < 30) {
                    char line[64];
                    const int len = std::snprintf(line, sizeof(line), "== ping %lld waited %lld ms\n", ping, (long long) waited_now);
                    if (len > 0 && ::write(g_stack_fd, line, size_t(len)) >= 0)
                        pthread_kill(g_main, SIGUSR2);
                    ++sampled;
                }
#endif
            }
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
        g_thread.join(); // the only sender of SIGUSR2; none comes after this
#ifdef __linux__
    // The handler runs on the main thread, as stop() does, so it cannot be writing while the file is closed here.
    const int fd = g_stack_fd.exchange(-1);
    if (fd >= 0)
        ::close(fd);
#endif
    // A ping still queued holds the state by itself; it only sets a number there.
    g_state.reset();
}

}}} // namespace Slic3r::GUI::NIAStallWatch
