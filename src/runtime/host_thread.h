// A host thread the runtime starts (the event timer, a save state's writer): std::thread, except where
// the C++ library has none (Snakes 360, the Xbox 360 version: its toolchain's library was built
// without threads), where the platform names its own class with the same members (R2_HOST_THREAD).
#pragma once
#include <thread>

namespace rt {
#ifdef R2_HOST_THREAD
using HostThread = R2_HOST_THREAD;
#else
using HostThread = std::thread;
#endif
}  // namespace rt
