#include "host_context.h"

#include <cstdlib>

// Save states: only 64-bit Windows can copy a context so far. The others say so.
#if defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64))
constexpr bool kCopies = true;
#else
constexpr bool kCopies = false;
#endif

namespace {
// The worker yields twice; each return to the scheduler must preserve both
// context identities and the worker's continuation point.
HostContext::Handle g_scheduler = nullptr;
HostContext::Handle g_worker = nullptr;
int g_steps = 0;
int g_seen = 0;

void Worker(void*)
{
    volatile int own = 5;  // on the stack that is copied
    if (!HostContext::IsCurrent(g_worker)) {
        std::abort();
    }
    ++g_steps;
    HostContext::Switch(g_scheduler);
    if (!HostContext::IsCurrent(g_worker)) {
        std::abort();
    }
    own = own + 1;
    g_seen = own;
    ++g_steps;
    HostContext::Switch(g_scheduler);
}
} // namespace

int main()
{
    if (!HostContext::InitializeScheduler(&g_scheduler) ||
        !HostContext::IsCurrent(g_scheduler)) {
        return 1;
    }
    g_worker = HostContext::Create(64 * 1024, Worker, nullptr);
    if (!g_worker) {
        return 1;
    }

    HostContext::Switch(g_worker);
    if (g_steps != 1 || !HostContext::IsCurrent(g_scheduler)) {
        return 1;
    }
    HostContext::Copied copied;
    if (HostContext::CanCopy() != kCopies || HostContext::Copy(g_worker, nullptr, copied) != kCopies) {
        return 2;
    }
    HostContext::Switch(g_worker);
    if (g_steps != 2 || g_seen != 6 || !HostContext::IsCurrent(g_scheduler)) {
        return 1;
    }
    if (kCopies) {  // back to its first yield, so it takes the second step once more
        HostContext::PutBack(copied);
        HostContext::Switch(g_worker);
        if (g_steps != 3 || g_seen != 6 || !HostContext::IsCurrent(g_scheduler)) {
            return 3;
        }
    }

    HostContext::Destroy(g_worker);
    HostContext::ShutdownScheduler(g_scheduler);
}
