#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// HostContext is the deliberately small boundary between the guest scheduler
// and the host's cooperative-context facility. Windows uses native Fibers;
// Linux uses libco's host backend; Intel macOS uses its System V x86-64 backend. macOS AArch64 uses
// the local assembly backend because it must preserve Darwin's platform-reserved
// x18 register, which libco's AArch64 backend does not save. Its handles are
// only valid on the thread that initialized the scheduler.
namespace HostContext {

using Handle = void*;
using Entry = void (*)(void*);

bool InitializeScheduler(Handle* scheduler);
void ShutdownScheduler(Handle scheduler);

Handle Create(std::size_t stackSize, Entry entry, void* argument);
void Destroy(Handle context);
bool IsCurrent(Handle context);
void Switch(Handle target);

// Save states (hle/save_state.cpp): a context that is not running can be copied, its registers and the part of its stack that is in use,
// and put back later in the same run. Only while nothing on that stack owns memory of the host.
struct Copied {
    Handle context = nullptr;
    std::uintptr_t from = 0;            // the lowest address in use
    std::vector<unsigned char> stack;   // from there up
    std::vector<unsigned char> registers;
};
// Whether this system can. The first call tries it out on a context of its own; call it on the scheduler's.
bool CanCopy();
// `top`: the end of the part to copy, null for all of the stack. False: the context does not look as expected.
bool Copy(Handle context, const void* top, Copied& out);
void PutBack(const Copied& copied);

} // namespace HostContext
