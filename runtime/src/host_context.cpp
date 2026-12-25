#include "host_context.h"

#include <cstddef>
#include <cstring>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__) && defined(__aarch64__)
#include <sys/mman.h>
#include <unistd.h>

extern "C" void mkw_co_switch(void** targetSp, void** sourceSp);
extern "C" void* mkw_co_init(void* stackTop, void (*entry)(void*), void* argument);
#elif defined(__linux__) || (defined(__APPLE__) && defined(__x86_64__))
#include <libco.h>

#include <cstdlib>
#include <unordered_map>
#else
#error "HostContext needs a supported cooperative-context backend"
#endif

namespace HostContext {

#if defined(_WIN32)

namespace {
thread_local bool g_convertedScheduler = false;
}

bool InitializeScheduler(Handle* scheduler)
{
    void* context = ConvertThreadToFiber(nullptr);
    g_convertedScheduler = context != nullptr;
    if (!context) {
        context = GetCurrentFiber();
    }
    *scheduler = context;
    return context != nullptr;
}

void ShutdownScheduler(Handle scheduler)
{
    if (scheduler && g_convertedScheduler) {
        ConvertFiberToThread();
    }
    g_convertedScheduler = false;
}

Handle Create(std::size_t stackSize, Entry entry, void* argument)
{
    return CreateFiber(stackSize, entry, argument);
}

void Destroy(Handle context)
{
    if (context) {
        DeleteFiber(context);
    }
}

bool IsCurrent(Handle context)
{
    return context != nullptr && GetCurrentFiber() == context;
}

void Switch(Handle target)
{
    SwitchToFiber(target);
}

#if defined(__x86_64__) || defined(_M_X64)

namespace {
// Where SwitchToFiber keeps what it needs of a fiber that is not running. Not documented, the same in every 64-bit Windows so far; CanCopy
// tries it out before anything relies on it.
constexpr std::size_t kFiberStackBase = 0x10, kFiberStackLimit = 0x18, kFiberRegisters = 0x30;

std::uintptr_t FiberWord(Handle context, std::size_t offset)
{
    std::uintptr_t value = 0;
    std::memcpy(&value, static_cast<unsigned char*>(context) + offset, sizeof value);
    return value;
}

struct Trial {
    Handle back = nullptr;
    int steps = 0;
};

void CALLBACK RunTrial(void* argument)
{
    Trial& trial = *static_cast<Trial*>(argument);
    volatile int steps = 0;  // on the stack that is copied
    for (;;) {
        steps = steps + 1;
        trial.steps = steps;
        SwitchToFiber(trial.back);
    }
}

// Three steps, then back to after the first: the next one has to be the second again.
bool TryCopying()
{
    // With a shadow stack there is a second one that cannot be put back. The headers have this function from Windows 8 on only.
    using GetPolicy = BOOL(WINAPI*)(HANDLE, PROCESS_MITIGATION_POLICY, PVOID, SIZE_T);
    const auto getPolicy = reinterpret_cast<GetPolicy>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcessMitigationPolicy")));
    PROCESS_MITIGATION_USER_SHADOW_STACK_POLICY shadow{};
    if (getPolicy && getPolicy(GetCurrentProcess(), ProcessUserShadowStackPolicy, &shadow, sizeof shadow) && shadow.EnableUserShadowStack) {
        return false;
    }
    Trial trial;
    trial.back = GetCurrentFiber();
    const Handle fiber = CreateFiber(64 * 1024, RunTrial, &trial);
    if (!fiber) {
        return false;
    }
    Copied copied;
    SwitchToFiber(fiber);
    bool works = trial.steps == 1 && Copy(fiber, nullptr, copied);
    if (works) {
        SwitchToFiber(fiber);
        SwitchToFiber(fiber);
        works = trial.steps == 3;
        PutBack(copied);
        SwitchToFiber(fiber);
        works = works && trial.steps == 2;
    }
    DeleteFiber(fiber);
    return works;
}
}

bool CanCopy()
{
    static const bool can = TryCopying();
    return can;
}

bool Copy(Handle context, const void* top, Copied& out)
{
    const std::uintptr_t base = FiberWord(context, kFiberStackBase), limit = FiberWord(context, kFiberStackLimit);
    const std::uintptr_t end = top ? reinterpret_cast<std::uintptr_t>(top) : base;
    out.context = context;
    out.from = FiberWord(context, kFiberRegisters + offsetof(CONTEXT, Rsp));
    if (out.from % sizeof(void*) != 0 || out.from < limit || out.from >= end || end > base) {
        return false;
    }
    const auto* const stack = reinterpret_cast<const unsigned char*>(out.from);
    out.stack.assign(stack, stack + (end - out.from));
    const auto* const registers = static_cast<const unsigned char*>(context) + kFiberRegisters;
    out.registers.assign(registers, registers + sizeof(CONTEXT));
    return true;
}

// The stack's committed part only ever grows, so the part that was in use is still there.
void PutBack(const Copied& copied)
{
    std::memcpy(reinterpret_cast<void*>(copied.from), copied.stack.data(), copied.stack.size());
    std::memcpy(static_cast<unsigned char*>(copied.context) + kFiberRegisters, copied.registers.data(), copied.registers.size());
}

#define MKW_HOST_CONTEXT_COPIES 1
#endif

#elif defined(__APPLE__) && defined(__aarch64__)

namespace {
struct Context {
    void* savedStackPointer = nullptr;
    void* stack = nullptr;
    std::size_t stackSize = 0;
};

// Guest scheduling is confined to the initialized main host thread. Keeping
// this as ordinary process state also avoids relying on Darwin TLS internals
// while executing on a manually managed stack.
Context* g_current = nullptr;
}

bool InitializeScheduler(Handle* scheduler)
{
    auto* context = new Context();
    g_current = context;
    *scheduler = context;
    return true;
}

void ShutdownScheduler(Handle scheduler)
{
    auto* context = static_cast<Context*>(scheduler);
    if (g_current == context) {
        g_current = nullptr;
    }
    delete context;
}

Handle Create(std::size_t stackSize, Entry entry, void* argument)
{
    auto* context = new Context();
    const std::size_t guardSize = static_cast<std::size_t>(getpagesize());
    const std::size_t totalSize = stackSize + guardSize;
    context->stack = mmap(nullptr, totalSize, PROT_READ | PROT_WRITE,
                          MAP_ANON | MAP_PRIVATE, -1, 0);
    if (context->stack == MAP_FAILED) {
        delete context;
        return nullptr;
    }
    // Fault on stack overflow instead of corrupting the preceding mapping.
    if (mprotect(context->stack, guardSize, PROT_NONE) != 0) {
        munmap(context->stack, totalSize);
        delete context;
        return nullptr;
    }
    context->stackSize = totalSize;

    auto* stackTop = static_cast<char*>(context->stack) + totalSize;
    context->savedStackPointer = mkw_co_init(stackTop, entry, argument);
    return context;
}

void Destroy(Handle context)
{
    auto* nativeContext = static_cast<Context*>(context);
    if (!nativeContext) {
        return;
    }
    if (nativeContext->stack) {
        munmap(nativeContext->stack, nativeContext->stackSize);
    }
    delete nativeContext;
}

bool IsCurrent(Handle context)
{
    return context != nullptr && context == g_current;
}

void Switch(Handle target)
{
    auto* destination = static_cast<Context*>(target);
    Context* source = g_current;
    if (!destination || destination == source) {
        return;
    }

    g_current = destination;
    mkw_co_switch(&destination->savedStackPointer, &source->savedStackPointer);
    g_current = source;
}

#elif defined(__linux__) || (defined(__APPLE__) && defined(__x86_64__))

namespace {
struct Context {
    cothread_t native = nullptr;
    Entry entry = nullptr;
    void* argument = nullptr;
    bool ownsNative = false;
};

thread_local Context* g_current = nullptr;
thread_local std::unordered_map<cothread_t, Context*> g_contexts;

void ContextEntry()
{
    const auto found = g_contexts.find(co_active());
    if (found == g_contexts.end() || !found->second || !found->second->entry) {
        std::abort();
    }

    Context* context = found->second;
    g_current = context;
    context->entry(context->argument);

    // A guest fiber must return through FiberProc's scheduler handoff. There
    // is no valid native caller to return to from libco's entry trampoline.
    std::abort();
}
} // namespace

bool InitializeScheduler(Handle* scheduler)
{
    auto* context = new Context();
    context->native = co_active();
    if (!context->native) {
        delete context;
        return false;
    }

    g_current = context;
    g_contexts.emplace(context->native, context);
    *scheduler = context;
    return true;
}

void ShutdownScheduler(Handle scheduler)
{
    auto* context = static_cast<Context*>(scheduler);
    if (!context) {
        return;
    }

    g_contexts.erase(context->native);
    if (g_current == context) {
        g_current = nullptr;
    }
    delete context;
}

Handle Create(std::size_t stackSize, Entry entry, void* argument)
{
    auto* context = new Context();
    context->entry = entry;
    context->argument = argument;
    context->native = co_create(static_cast<unsigned int>(stackSize), ContextEntry);
    context->ownsNative = context->native != nullptr;
    if (!context->native) {
        delete context;
        return nullptr;
    }

    g_contexts.emplace(context->native, context);
    return context;
}

void Destroy(Handle context)
{
    auto* nativeContext = static_cast<Context*>(context);
    if (!nativeContext) {
        return;
    }

    g_contexts.erase(nativeContext->native);
    if (nativeContext->ownsNative) {
        co_delete(nativeContext->native);
    }
    delete nativeContext;
}

bool IsCurrent(Handle context)
{
    return context != nullptr && context == g_current;
}

void Switch(Handle target)
{
    auto* destination = static_cast<Context*>(target);
    Context* source = g_current;
    if (!destination || destination == source) {
        return;
    }

    g_current = destination;
    co_switch(destination->native);
    g_current = source;
}

#endif

#if !defined(MKW_HOST_CONTEXT_COPIES)
// Not written for this system yet.
bool CanCopy() { return false; }
bool Copy(Handle, const void*, Copied&) { return false; }
void PutBack(const Copied&) {}
#endif

} // namespace HostContext
