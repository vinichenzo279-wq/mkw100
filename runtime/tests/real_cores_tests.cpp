#include "real_cores.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

static int failed = 0;
static void Expect(const char* what, int is, int should) {
    if (is == should) return;
    std::printf("%s: %d, not %d\n", what, is, should);
    ++failed;
}

static std::vector<RealCore> Cores(int number, RealCore core, int slowNumber = 0, RealCore slow = {}) {
    std::vector<RealCore> all(size_t(slowNumber), slow);
    all.insert(all.end(), size_t(number), core);
    return all;
}

int main() {
    Expect("4 cores, 8 threads", RealCores_Count(Cores(4, {2, 0})), 4);
    Expect("4 cores, 4 threads", RealCores_Count(Cores(4, {1, 0})), 4);
    Expect("6 cores, 6 threads", RealCores_Count(Cores(6, {1, 0})), 6);
    Expect("8 cores, 16 threads", RealCores_Count(Cores(8, {2, 0})), 8);
    Expect("8 fast with two threads, 4 slow", RealCores_Count(Cores(8, {2, 1}, 4, {1, 0})), 10);
    Expect("6 fast with one thread, 4 slow", RealCores_Count(Cores(6, {1, 1}, 4, {1, 0})), 6);
    Expect("2 fast with two threads, 8 slow", RealCores_Count(Cores(2, {2, 1}, 8, {1, 0})), 6);
    Expect("cores this program may not use", RealCores_Count(Cores(2, {1, 0}, 2, {0, 1})), 2);
    Expect("nothing known", RealCores_Count({}), 0);

    // A made-up /sys/devices.
    namespace fs = std::filesystem;
    const fs::path devices = fs::temp_directory_path() / ("mkw_real_cores_" + std::to_string(std::random_device{}()));
    const auto put = [&](const std::string& name, const std::string& text) {
        fs::create_directories((devices / name).parent_path());
        std::ofstream(devices / name) << text << '\n';
    };
    const auto cpu = [&](int thread, const std::string& siblings, int capacity) {
        const std::string name = "system/cpu/cpu" + std::to_string(thread);
        put(name + "/topology/thread_siblings_list", siblings);
        if (capacity != 0) put(name + "/cpu_capacity", std::to_string(capacity));
    };
    const auto count = [&](bool (*may)(int)) { return RealCores_Count(RealCores_FromLinux(devices.string(), may)); };
    const auto any = [](int) { return true; };
    Expect("no folder", count(any), 0);
    for (int t = 0; t < 8; ++t) cpu(t, std::to_string(t % 4) + "," + std::to_string(t % 4 + 4), 1024);
    Expect("Linux, 4 cores, 8 threads", count(any), 4);
    Expect("Linux, only the first threads allowed", count([](int t) { return t < 4; }), 4);
    Expect("Linux, only two cores allowed", count([](int t) { return t % 4 < 2; }), 2);
    fs::remove_all(devices);
    for (int t = 0; t < 6; ++t) cpu(t, std::to_string(t), 0);
    Expect("Linux, 6 cores, 6 threads", count(any), 6);
    put("cpu_core/cpus", "0-2,5");  // Intel, all with the same capacity
    for (int t = 0; t < 8; ++t) cpu(t, std::to_string(t), 1024);
    Expect("Linux, 4 fast and 4 slow, Intel", count(any), 4);
    fs::remove_all(devices);
    for (int t = 0; t < 10; ++t) cpu(t, std::to_string(t), t < 6 ? 1024 : 500);
    Expect("Linux, 6 fast and 4 slow, ARM", count(any), 6);
    fs::remove_all(devices);

    const int here = RealCores(), threads = int(std::thread::hardware_concurrency());
    std::printf("this machine: %d cores, %d threads\n", here, threads);
    if (here < 1 || (threads > 0 && here > threads)) ++failed;
    return failed != 0;
}
