// How many real cores this machine has, for work that gains nothing from a second thread on the same core.
#pragma once

#include <string>
#include <vector>

// One core as the system shows it: the threads this program may use on it, and how fast its kind is (a higher number is faster; only
// the order counts).
struct RealCore {
    int threads = 1;
    int kind = 0;
};

// Of cores of one kind all count. With fast and slow ones it is the fast ones, or half of all threads if that is more: that half was
// the number for every PC until 02.01.2027, and nobody has measured a race with slow cores in it.
int RealCores_Count(const std::vector<RealCore>& cores);

// The cores as /sys/devices shows them (Linux), with the threads whose numbers `may` allows. Empty if it does not say.
std::vector<RealCore> RealCores_FromLinux(const std::string& devices, bool (*may)(int thread));

// This machine; half of its threads if the system does not show the cores. At least 1.
int RealCores();
