// How a guest thread's stop leaves one of the game's own fibers (pure; tests/host/rb_fiber_host_test.cpp, group b).
//
// The SDK ends a guest thread by throwing (rex::ThreadStop) from its next kernel call or wait, and catches it at the
// thread's entry. The game runs its main loop on fibers whose stacks we make ourselves (doa4_app_hooks.cpp FIX 3), so a
// stop that lands there never finds that catch: the process died with an unhandled C++ exception (0xE06D7363), at random,
// when the window was closed. The body of every guest fiber therefore runs under FiberBodyStopped; the caller then marks
// the thread as stopping and switches to the thread's first fiber, which throws the stop again on the thread's own stack.
// The SDK's fibers do the same (SDK src/kernel/shim/threading.cpp, FiberEntryPoint and SwitchToFiber).

#pragma once

#include <utility>

namespace doa4 {

// Runs body. True when a Stop ended it, with its exit code in *exit_code; false when body returned. The switch away from
// the fiber belongs after this call, never inside a catch block: the C++ runtime counts the exceptions in flight per
// thread, and the thread goes on running other fibers.
template <class Stop, class Body>
bool FiberBodyStopped(Body&& body, int* exit_code) {
  try {
    std::forward<Body>(body)();
  } catch (const Stop& stop) {
    *exit_code = stop.exit_code;
    return true;
  }
  return false;
}

}  // namespace doa4
