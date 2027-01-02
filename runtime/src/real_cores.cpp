// See real_cores.h. Until 02.01.2027 half of the threads were taken for the cores, which is right only where each core has two. An
// Intel Core i5-9400 has six cores with one thread each and counted as three.
#include "real_cores.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bit>
#include <cstddef>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <sched.h>
#endif

int RealCores_Count(const std::vector<RealCore>& cores) {
    int threads = 0, fastest = 0, count = 0;
    for (const RealCore& core : cores) {
        if (core.threads <= 0) continue;
        threads += core.threads;
        if (count == 0 || core.kind > fastest) fastest = core.kind, count = 0;
        count += core.kind == fastest;
    }
    return std::max(count, threads / 2);
}

std::vector<RealCore> RealCores_FromLinux(const std::string& devices, bool (*may)(int thread)) {
    const auto read = [&](const std::string& name) {
        std::string line;
        std::ifstream file(devices + "/" + name);
        std::getline(file, line);
        return line;
    };
    // Intel's processors with fast and slow cores list the threads of the fast ones here, as "0-15,24". Their cpu_capacity is the same
    // for all since Linux 6.16, and their highest clocks are too close to tell them apart.
    const std::string fastOnes = read("cpu_core/cpus");
    const auto listed = [&](int thread) {
        std::istringstream list(fastOnes);
        for (std::string part; std::getline(list, part, ',');) {
            int from = 0, to = 0;
            const int found = std::sscanf(part.c_str(), "%d-%d", &from, &to);
            if (found >= 1 && thread >= from && thread <= (found == 2 ? to : from)) return true;
        }
        return false;
    };
    // By the threads that share the core. Core numbers can start again at 0 in every group of cores on ARM.
    std::map<std::string, RealCore> cores;
    for (int thread = 0; thread < 1024; ++thread) {  // numbers can be missing, where a thread is switched off
        const std::string cpu = "system/cpu/cpu" + std::to_string(thread);
        const std::string siblings = may(thread) ? read(cpu + "/topology/thread_siblings_list") : std::string();
        if (siblings.empty()) continue;
        const std::string capacity = read(cpu + "/cpu_capacity");  // ARM
        RealCore& core = cores.try_emplace(siblings, RealCore{0, 0}).first->second;
        ++core.threads;
        core.kind = !fastOnes.empty() ? int(listed(thread)) : std::atoi(capacity.c_str());
    }
    std::vector<RealCore> all;
    for (const auto& [siblings, core] : cores) all.push_back(core);
    return all;
}

int RealCores() {
    const int half = std::max(int(std::thread::hardware_concurrency()) / 2, 1);
#if defined(_WIN32)
    DWORD_PTR own = 0, all = 0;
    DWORD size = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
    std::vector<std::byte> data(size);
    const auto entry = [&](DWORD at) { return reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(data.data() + at); };
    if (size == 0 || !GetProcessAffinityMask(GetCurrentProcess(), &own, &all) ||
        !GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(data.data()), &size)) {
        return half;
    }
    std::vector<RealCore> cores;
    for (DWORD at = 0; at < size; at += entry(at)->Size) {
        const PROCESSOR_RELATIONSHIP& core = entry(at)->Processor;
        if (core.GroupCount != 1 || core.GroupMask[0].Group != 0) return half;  // more than 64 threads
        cores.push_back({std::popcount(uint64_t(core.GroupMask[0].Mask & own)), core.EfficiencyClass});
    }
    return std::max(RealCores_Count(cores), 1);
#elif defined(__APPLE__) && defined(__aarch64__)
    // Every core has one thread. All count but those the system calls "Efficiency", and never fewer than half of all.
    const auto number = [](const std::string& name) {
        int value = 0;
        size_t size = sizeof value;
        return sysctlbyname(name.c_str(), &value, &size, nullptr, 0) == 0 ? value : 0;
    };
    int fast = 0;
    for (int level = 0, levels = number("hw.nperflevels"); level < levels; ++level) {
        const std::string key = "hw.perflevel" + std::to_string(level);
        char kind[32] = {};
        size_t size = sizeof kind - 1;
        if (sysctlbyname((key + ".name").c_str(), kind, &size, nullptr, 0) != 0 || std::string(kind) == "Efficiency") continue;
        fast += number(key + ".physicalcpu");
    }
    return std::max(fast, half);
#elif defined(__linux__)
    static cpu_set_t own;
    CPU_ZERO(&own);
    if (sched_getaffinity(0, sizeof own, &own) != 0) return half;
    const std::vector<RealCore> cores =
        RealCores_FromLinux("/sys/devices", [](int thread) { return thread < CPU_SETSIZE && CPU_ISSET(thread, &own) != 0; });
    return cores.empty() ? half : std::max(RealCores_Count(cores), 1);
#else
    return half;
#endif
}
