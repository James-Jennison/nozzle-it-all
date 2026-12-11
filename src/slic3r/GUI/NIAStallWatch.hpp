#pragma once

// A measuring aid for NIA's "never stiff" work (Phase 8A, A1): with NIA_STALL_WATCH=<file> in the environment, a
// background thread asks the main thread to answer every 100 ms and writes a line to <file> for each answer that took
// longer than 500 ms: when the wait began and how long the main thread did not answer; on Linux the main thread also
// writes its call stack to <file>.stacks every 100 ms while it has not answered for 300 ms. Without the variable nothing
// is started. It changes nothing the person sees.
namespace Slic3r { namespace GUI { namespace NIAStallWatch {

// Starts the watch if NIA_STALL_WATCH is set. Main thread, once the main window is shown.
void start();
// Stops the watch and waits for its thread. Main thread, before the app's objects go.
void stop();

}}} // namespace Slic3r::GUI::NIAStallWatch
