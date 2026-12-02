#pragma once

#include <cstdint>
#include <string>

// mkw100 netplay host relay (docs/mkw100/netplay.md, "Playing across PCs"): runs in the host's game
// on its own thread. Every client, the host's own game included, sends only to the relay, and the
// relay passes every human's input on to the others, so only the host needs a reachable UDP port.
namespace NetplayRelay {
struct Options {
    std::string bindHost;  // "0.0.0.0": every network; "127.0.0.1": this PC only
    uint16_t port = 0;
    uint32_t humans = 0;   // the room's capacity (0: up to 255 humans)
    uint32_t delay = 0;    // input delay handed to joiners that don't set their own
    uint64_t build = 0;    // the host's exe hash; joiners must match
    uint64_t pack = 0;     // hash of the host's pack name; joiners must match
    std::string packName;
};
// Binds the port and starts the relay thread (stopping a running one first). Throws when the port
// can't be bound.
void Start(const Options& options);
// The host leaves: every other game is told the room closed, and the thread and port are released.
void Stop();
// The race frame up to which every game client (not a test tool) knows every human's input; 0 while
// one has not said yet. The host's game waits for it before it exits, since the relay goes with it.
uint32_t ClientsKnowUpTo();
} // namespace NetplayRelay
