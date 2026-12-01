// mkw100 netplay host relay: see netplay_relay.h and docs/mkw100/netplay.md.
//
// The room: a client sends Join (its exe and pack hashes, name and racer choice) until it gets
// Welcome (its slot, a token) or Refuse (a different exe or pack, the room is full, or the race has
// started). Later datagrams carry the token, so a client whose address changes (a NAT mapping that
// expired while it loaded) is still known. Until the start every client gets the room (Room: every
// member's slot, name and racer) whenever it changes and every second. The host's game then sends
// Start (its race, as boot-race arguments and [local_vs] settings); the relay fills in every
// human's racer, closes the room and sends it to everyone until each one acknowledges it.
//
// Forwarding: each human's input for a race frame goes to every other client once, packed with the
// other humans' new frames into Bundle datagrams every kFlushInterval. Each client reports in its
// Input datagrams how far it knows every human's input (ack); a client whose ack stands still for
// kStall gets the frames after it again, which covers lost datagrams.
//
// Desync check: every client sends its race oracle trajectory hash every 120 race frames; the relay
// compares them and tells everyone the first time a human's race differs.
//
// Tests: MKW100_NETPLAY_RELAY_LAG=<ms> delays every datagram to and from the clients other than the
// host's own game (slot 0) by that much, one way, and MKW100_NETPLAY_RELAY_LOSS=<percent> drops that
// share in each direction, so an internet link can be tried on one PC. Lockstep makes the race
// itself independent of both.

#include "netplay_relay.h"

#include "netplay_protocol.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <map>
#include <random>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

// Named, not anonymous: the runtime is built in unity batches, where another file's names would clash.
namespace NetplayRelayDetail {

using namespace NetplayWire;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kRing = 512;  // race frames kept per slot
constexpr auto kFlushInterval = std::chrono::milliseconds(3);
constexpr auto kStall = std::chrono::milliseconds(40);
constexpr uint32_t kResendFrames = 8;
constexpr uint32_t kRecordMax = 48;        // states per record
constexpr uint32_t kCheckLogEvery = 1200;  // race frames between "races agree" lines
constexpr auto kStatsInterval = std::chrono::seconds(10);

struct Entry {
    uint32_t frame = kNoFrame;
    std::array<uint8_t, kStateBytes> state{};
};

struct Client {
    sockaddr_in address{};
    uint32_t token = 0;
    uint32_t first = 0, count = 0;  // its slots
    uint32_t ack = kNoFrame;        // it knows every human's input up to this race frame
    Clock::time_point ackChanged{}, lastResend{};
    bool lagged = false;            // MKW100_NETPLAY_RELAY_LAG / _LOSS apply
    bool tool = false;              // a test tool (netplay_hub.py), not a game
    bool startAcked = false;
    uint64_t bytesIn = 0, bytesOut = 0;  // since the last traffic line
};

struct Delayed {
    Clock::time_point due;
    sockaddr_in address;
    std::vector<uint8_t> data;
    bool incoming;
};

struct Member {
    std::array<char, kNameBytes> name{};
    uint8_t character = kNoChoice, vehicle = kNoChoice;
    bool tool = false;
};

struct CheckEntry {
    uint8_t slot = 0;
    uint64_t hash = 0;
    uint32_t reports = 0;
    bool differs = false;
};

std::atomic<uint32_t> g_clientsKnow{0};  // NetplayRelay::ClientsKnowUpTo, written by the relay thread

uint32_t EnvNumber(const char* name) {
    const char* text = std::getenv(name);
    return text ? uint32_t(std::max(std::atol(text), 0L)) : 0u;
}

class Relay {
public:
    Relay(const NetplayRelay::Options& options, Socket socket)
        : options_(options), socket_(socket), ring_(kSlots), owner_(kSlots, -1), lowest_(kSlots, kNoFrame),
          newest_(kSlots, kNoFrame), ready_(kSlots, false), desynced_(kSlots, false), members_(kSlots),
          lagMs_(EnvNumber("MKW100_NETPLAY_RELAY_LAG")), lossPercent_(std::min(EnvNumber("MKW100_NETPLAY_RELAY_LOSS"), 90u)),
          tokens_(std::random_device{}()) {
        for (auto& slot : ring_) slot.resize(kRing);
        if (lagMs_ || lossPercent_) {
            RT_LOGF("netplay-relay", "test link for every client but slot 0: %u ms each way, %u%% loss\n", lagMs_, lossPercent_);
        }
    }

    void Run() {
        std::vector<uint8_t> buffer(2048);
        auto lastFlush = Clock::now();
        auto lastStats = lastFlush;
        for (;;) {
            WaitReadable(socket_, 1);
            sockaddr_in from{};
            for (int size; (size = Receive(socket_, buffer.data(), buffer.size(), from)) > 0;) {
                Incoming(buffer.data(), size_t(size), from);
            }
            const auto now = Clock::now();
            while (!queue_.empty() && queue_.front().due <= now) {
                Delayed item = std::move(queue_.front());
                queue_.pop_front();
                if (item.incoming) Handle(item.data.data(), item.data.size(), item.address);
                else SendTo(socket_, item.data.data(), item.data.size(), item.address);
            }
            if (now - lastFlush >= kFlushInterval) {
                Flush();
                lastFlush = now;
            }
            RoomAndStart(now);
            uint32_t known = UINT32_MAX;
            for (Client& client : clients_) {
                Resend(client, now);
                if (!client.tool) known = std::min(known, client.ack == kNoFrame ? 0u : client.ack);
            }
            g_clientsKnow.store(clients_.empty() ? 0u : known, std::memory_order_relaxed);
            if (raceStarted_ && now - lastStats >= kStatsInterval) {
                const double seconds = std::chrono::duration<double>(now - lastStats).count();
                // Per game client (not a test tool) and race frame, as payload bytes: what each player's
                // connection carries at any speed (add 28 bytes of UDP/IP per datagram).
                const uint32_t frame = newest_[0] == kNoFrame ? 0 : newest_[0];
                // None before the first race frames (the start barrier's traffic): no per-frame figures.
                const double frames = statsFrame_ != 0 && frame > statsFrame_ ? double(frame - statsFrame_) : 0.0;
                uint64_t up = 0, down = 0, games = 0;
                for (Client& client : clients_) {
                    if (!client.tool) {
                        up += client.bytesIn;
                        down += client.bytesOut;
                        ++games;
                    }
                    client.bytesIn = client.bytesOut = 0;
                }
                RT_LOGF("netplay-relay",
                        "race %.0f frames/s; in %.1f KB/s (%.0f datagrams/s), out %.1f KB/s (%.0f/s), %u resends; "
                        "per game client and race frame: %.0f B up, %.0f B down\n",
                        frames / seconds, bytesIn_ / 1024.0 / seconds, datagramsIn_ / seconds, bytesOut_ / 1024.0 / seconds,
                        datagramsOut_ / seconds, resends_, games && frames ? double(up) / double(games) / frames : 0.0,
                        games && frames ? double(down) / double(games) / frames : 0.0);
                bytesIn_ = bytesOut_ = 0;
                datagramsIn_ = datagramsOut_ = resends_ = 0;
                lastStats = now;
                statsFrame_ = frame;
            }
        }
    }

private:
    bool Lost() { return lossPercent_ != 0 && loss_() % 100 < lossPercent_; }

    void Transmit(const sockaddr_in& to, bool lagged, const void* data, size_t size) {
        bytesOut_ += size;
        ++datagramsOut_;
        if (!lagged) {
            SendTo(socket_, data, size, to);
            return;
        }
        if (Lost()) return;
        const auto* bytes = static_cast<const uint8_t*>(data);
        queue_.push_back({Clock::now() + std::chrono::milliseconds(lagMs_), to, std::vector<uint8_t>(bytes, bytes + size), false});
    }

    void Send(Client& client, const void* data, size_t size) {
        client.bytesOut += size;
        Transmit(client.address, client.lagged, data, size);
    }

    Client* FindToken(uint32_t token) {
        if (token == 0) return nullptr;
        for (Client& client : clients_) {
            if (client.token == token) return &client;
        }
        return nullptr;
    }

    bool Owns(const Client& client, uint32_t slot) const { return slot >= client.first && slot < client.first + client.count; }

    void Incoming(const uint8_t* data, size_t size, const sockaddr_in& from) {
        bytesIn_ += size;
        ++datagramsIn_;
        Header header{};
        if (!ParseHeader(data, size, header)) {
            if (size >= 5 && std::memcmp(data, &kMagic, 4) == 0 && data[4] != kVersion) {
                Refuse(from, false, "this game's netplay version differs from the host's: both need the same MKW100 build");
            }
            return;
        }
        bool lagged = false;
        if (header.kind == Kind::Join) {
            lagged = (lagMs_ || lossPercent_) && header.slot != 0;
        } else if (const Client* client = FindToken(header.token)) {
            lagged = client->lagged;
        }
        if (!lagged) {
            Handle(data, size, from);
        } else if (!Lost()) {
            queue_.push_back({Clock::now() + std::chrono::milliseconds(lagMs_), from, std::vector<uint8_t>(data, data + size), true});
        }
    }

    void Handle(const uint8_t* data, size_t size, const sockaddr_in& from) {
        Header header{};
        if (!ParseHeader(data, size, header)) return;
        if (header.kind == Kind::Join) {
            HandleJoin(header, data, size, from);
            return;
        }
        Client* client = FindToken(header.token);
        if (!client) return;
        client->bytesIn += size;
        if (!SameAddress(client->address, from)) {
            RT_LOGF("netplay-relay", "slot %u moved from %s to %s\n", client->first, Describe(client->address).c_str(),
                    Describe(from).c_str());
            client->address = from;
        }
        switch (header.kind) {
        case Kind::Input:
            HandleInput(*client, header, data, size);
            break;
        case Kind::Ready:
            for (uint32_t slot = client->first; slot < client->first + client->count; ++slot) ready_[slot] = true;
            SendReadySet(*client);
            break;
        case Kind::Check:
            if (size >= sizeof(Header) + sizeof(CheckBody)) {
                CheckBody body{};
                std::memcpy(&body, data + sizeof(Header), sizeof(body));
                HandleCheck(*client, header.newest, body.hash);
            }
            break;
        case Kind::Start:
            if (Owns(*client, 0)) HandleStart(data, size);
            break;
        case Kind::StartAck:
            client->startAcked = true;
            break;
        default:
            break;  // Ping: only keeps the path open
        }
    }

    uint32_t Capacity() const { return options_.humans ? std::min<uint32_t>(options_.humans, kSlots) : kSlots; }

    // Before the start: the room to everyone when it changed, and every second. After it: Start again
    // to whoever has not acknowledged it.
    void RoomAndStart(Clock::time_point now) {
        if (started_) {
            if (now - lastStart_ < std::chrono::milliseconds(250)) return;
            lastStart_ = now;
            for (Client& client : clients_) {
                if (client.startAcked) continue;
                Header header = MakeHeader(Kind::Start, kAnySlot, 0, 0, kNoFrame, client.token);
                std::memcpy(start_.data(), &header, sizeof(header));
                Send(client, start_.data(), start_.size());
            }
            return;
        }
        if (!roomDirty_ && now - lastRoom_ < std::chrono::seconds(1)) return;
        roomDirty_ = false;
        lastRoom_ = now;
        std::vector<RoomEntry> entries;
        for (uint32_t slot = 0; slot < kSlots; ++slot) {
            if (owner_[slot] < 0) continue;
            RoomEntry entry{uint8_t(slot), members_[slot].character, members_[slot].vehicle, uint8_t(members_[slot].tool), {}};
            std::memcpy(entry.name, members_[slot].name.data(), kNameBytes);
            entries.push_back(entry);
        }
        constexpr size_t kPerDatagram = (kMaxDatagram - sizeof(Header)) / sizeof(RoomEntry);
        for (Client& client : clients_) {
            for (size_t first = 0; first < entries.size(); first += kPerDatagram) {
                const size_t count = std::min(kPerDatagram, entries.size() - first);
                std::vector<uint8_t> datagram(sizeof(Header) + count * sizeof(RoomEntry));
                const Header header = MakeHeader(Kind::Room, options_.humans > 255 ? 0 : options_.humans, uint32_t(count),
                                                 uint32_t(entries.size()), uint32_t(first), client.token);
                std::memcpy(datagram.data(), &header, sizeof(header));
                std::memcpy(datagram.data() + sizeof(header), entries.data() + first, count * sizeof(RoomEntry));
                Send(client, datagram.data(), datagram.size());
            }
        }
    }

    // The host's game starts the race: every member's racer goes in, and the room closes.
    void HandleStart(const uint8_t* data, size_t size) {
        if (started_ || size < sizeof(Header) + sizeof(StartBody)) return;
        StartBody body{};
        std::memcpy(&body, data + sizeof(Header), sizeof(body));
        const size_t text = std::min<size_t>(body.textLength, size - sizeof(Header) - sizeof(body));
        uint32_t humans = 0;
        for (uint32_t slot = 0; slot < kSlots; ++slot) {
            if (owner_[slot] >= 0) humans = slot + 1;
        }
        for (uint32_t slot = 0; slot < humans; ++slot) {
            if (owner_[slot] < 0) {
                RT_LOGF("netplay-relay", "start refused: slot %u is empty (slots must be 0-%u)\n", slot, humans - 1);
                return;
            }
        }
        body.humans = uint16_t(humans);
        body.textLength = uint16_t(text);
        start_.assign(sizeof(Header) + sizeof(body) + text + humans * 2, 0);
        std::memcpy(start_.data() + sizeof(Header), &body, sizeof(body));
        std::memcpy(start_.data() + sizeof(Header) + sizeof(body), data + sizeof(Header) + sizeof(body), text);
        for (uint32_t slot = 0; slot < humans; ++slot) {
            start_[sizeof(Header) + sizeof(body) + text + slot * 2] = members_[slot].character;
            start_[sizeof(Header) + sizeof(body) + text + slot * 2 + 1] = members_[slot].vehicle;
        }
        humans_ = humans;
        started_ = true;
        lastStart_ = Clock::time_point{};
        RT_LOGF("netplay-relay", "the host started the race with %u humans; the room is closed\n", humans);
    }

    void Refuse(const sockaddr_in& to, bool lagged, const std::string& reason) {
        std::vector<uint8_t> datagram(sizeof(Header));
        const Header header = MakeHeader(Kind::Refuse, kAnySlot);
        std::memcpy(datagram.data(), &header, sizeof(header));
        datagram.insert(datagram.end(), reason.begin(), reason.begin() + std::min<size_t>(reason.size(), kMaxDatagram - sizeof(Header)));
        Transmit(to, lagged, datagram.data(), datagram.size());
    }

    void SendWelcome(Client& client) {
        std::array<uint8_t, sizeof(Header) + sizeof(WelcomeBody)> datagram{};
        const Header header = MakeHeader(Kind::Welcome, client.first, client.count, 0, kNoFrame, client.token);
        WelcomeBody body{};
        body.capacity = uint16_t(options_.humans);
        body.delay = uint8_t(options_.delay);
        body.build = options_.build;
        std::memcpy(datagram.data(), &header, sizeof(header));
        std::memcpy(datagram.data() + sizeof(header), &body, sizeof(body));
        Send(client, datagram.data(), datagram.size());
    }

    void HandleJoin(const Header& header, const uint8_t* data, size_t size, const sockaddr_in& from) {
        const bool lagged = (lagMs_ || lossPercent_) && header.slot != 0;
        // A repeated Join (the Welcome was lost): the same answer.
        for (Client& client : clients_) {
            if (SameAddress(client.address, from)) {
                SendWelcome(client);
                return;
            }
        }
        JoinBody body{};
        std::memcpy(&body, data + sizeof(Header), std::min(size - sizeof(Header), sizeof(body)));
        body.name[kNameBytes - 1] = 0;
        if (body.build != 0 && body.build != options_.build) {
            RT_LOGF("netplay-relay", "refused %s: a different exe\n", Describe(from).c_str());
            Refuse(from, lagged, "this game's exe differs from the host's: both need the same MKW100 build");
            return;
        }
        if (body.build != 0 && body.pack != options_.pack) {
            RT_LOGF("netplay-relay", "refused %s: a different pack\n", Describe(from).c_str());
            Refuse(from, lagged, "this game runs a different pack than the host's (" + options_.packName + ")");
            return;
        }
        if (started_) {
            Refuse(from, lagged, "the race has already started");
            return;
        }
        const uint32_t count = std::max<uint32_t>(header.count, 1);
        uint32_t first = kNoFrame;
        if (header.slot == kAnySlot) {
            // The first free run of `count` slots; slot 0 is the host's.
            for (uint32_t start = 1; start + count <= Capacity() && first == kNoFrame; ++start) {
                bool free = true;
                for (uint32_t slot = start; slot < start + count; ++slot) free = free && owner_[slot] < 0;
                if (free) first = start;
            }
        } else if (header.slot + count <= Capacity()) {
            bool free = true;
            for (uint32_t slot = header.slot; slot < header.slot + count; ++slot) free = free && owner_[slot] < 0;
            if (free) first = header.slot;
        }
        if (first == kNoFrame) {
            Refuse(from, lagged, header.slot == kAnySlot ? "the room is full (" + std::to_string(Capacity()) + " humans)"
                                                         : "slot " + std::to_string(header.slot) + " is taken or past the room's " +
                                                               std::to_string(Capacity()) + " humans");
            return;
        }
        Client client;
        client.address = from;
        do client.token = uint32_t(tokens_()); while (client.token == 0 || FindToken(client.token));
        client.first = first;
        client.count = count;
        client.ackChanged = Clock::now();
        client.lagged = lagged;
        client.tool = body.build == 0;
        for (uint32_t slot = first; slot < first + count; ++slot) {
            owner_[slot] = int(clients_.size());
            Member& member = members_[slot];
            member = Member{};
            std::memcpy(member.name.data(), body.name, kNameBytes);
            member.character = count == 1 ? body.character : kNoChoice;
            member.vehicle = count == 1 ? body.vehicle : kNoChoice;
            member.tool = client.tool;
        }
        clients_.push_back(client);
        roomDirty_ = true;
        uint32_t joined = 0;
        for (uint32_t slot = 0; slot < kSlots; ++slot) joined += owner_[slot] >= 0;
        if (count == 1) {
            RT_LOGF("netplay-relay", "slot %u (%s) joined from %s: %u in the room\n", first, body.name, Describe(from).c_str(), joined);
        } else {
            RT_LOGF("netplay-relay", "slots %u-%u joined from %s (%s): %u in the room\n", first, first + count - 1,
                    Describe(from).c_str(), body.build == 0 ? "a test tool" : "a game", joined);
        }
        SendWelcome(clients_.back());
    }

    bool Has(uint32_t slot, uint32_t frame) const { return ring_[slot][frame % kRing].frame == frame; }

    void HandleInput(Client& client, const Header& header, const uint8_t* data, size_t size) {
        if (!Owns(client, header.slot) || header.count == 0 || header.count > kSendWindow ||
            size != sizeof(Header) + header.count * kStateBytes || header.newest + 1 < header.count) {
            return;
        }
        raceStarted_ = true;
        ready_[header.slot] = true;
        if (header.ack != kNoFrame && (client.ack == kNoFrame || header.ack > client.ack)) {
            client.ack = header.ack;
            client.ackChanged = Clock::now();
        }
        const uint32_t first = header.newest + 1 - header.count;
        for (uint32_t i = 0; i < header.count; ++i) {
            const uint32_t frame = first + i;
            Entry& entry = ring_[header.slot][frame % kRing];
            if (entry.frame == frame) continue;
            entry.frame = frame;
            std::memcpy(entry.state.data(), data + sizeof(Header) + i * kStateBytes, kStateBytes);
            fresh_.emplace_back(header.slot, frame);
            if (lowest_[header.slot] == kNoFrame || frame < lowest_[header.slot]) lowest_[header.slot] = frame;
            if (newest_[header.slot] == kNoFrame || frame > newest_[header.slot]) newest_[header.slot] = frame;
        }
    }

    // Packs records into Bundle datagrams for one client.
    class Packer {
    public:
        Packer(Relay& relay, Client& client) : relay_(relay), client_(client) { buffer_.resize(sizeof(Header)); }
        void Add(uint32_t slot, uint32_t from, uint32_t to) {
            while (from <= to) {
                const uint32_t last = std::min(to, from + kRecordMax - 1);
                const size_t bytes = sizeof(Record) + (last - from + 1) * kStateBytes;
                if (buffer_.size() + bytes > kMaxDatagram || records_ == 255) Finish();
                const Record record{uint8_t(slot), uint8_t(last - from + 1), 0, last};
                const auto* raw = reinterpret_cast<const uint8_t*>(&record);
                buffer_.insert(buffer_.end(), raw, raw + sizeof(record));
                for (uint32_t frame = from; frame <= last; ++frame) {
                    const auto& state = relay_.ring_[slot][frame % kRing].state;
                    buffer_.insert(buffer_.end(), state.begin(), state.end());
                }
                ++records_;
                from = last + 1;
            }
        }
        // Sends what is packed; true when anything was sent since the Packer was made.
        bool Finish() {
            if (records_ != 0) {
                const Header header = MakeHeader(Kind::Bundle, kAnySlot, records_, 0, kNoFrame, client_.token);
                std::memcpy(buffer_.data(), &header, sizeof(header));
                relay_.Send(client_, buffer_.data(), buffer_.size());
                buffer_.resize(sizeof(Header));
                records_ = 0;
                sent_ = true;
            }
            return sent_;
        }

    private:
        Relay& relay_;
        Client& client_;
        std::vector<uint8_t> buffer_;
        uint32_t records_ = 0;
        bool sent_ = false;
    };

    // Every client gets the other humans' new frames.
    void Flush() {
        if (fresh_.empty()) return;
        std::sort(fresh_.begin(), fresh_.end());
        fresh_.erase(std::unique(fresh_.begin(), fresh_.end()), fresh_.end());
        for (Client& client : clients_) {
            Packer packer(*this, client);
            for (size_t i = 0; i < fresh_.size();) {
                const uint32_t slot = fresh_[i].first;
                size_t j = i;
                while (j + 1 < fresh_.size() && fresh_[j + 1].first == slot && fresh_[j + 1].second == fresh_[j].second + 1) ++j;
                if (!Owns(client, slot)) packer.Add(slot, fresh_[i].second, fresh_[j].second);
                i = j + 1;
            }
            packer.Finish();
        }
        fresh_.clear();
    }

    // A client that has not moved on for kStall gets the frames after its ack again.
    void Resend(Client& client, Clock::time_point now) {
        if (!raceStarted_ || now - client.ackChanged < kStall || now - client.lastResend < kStall) return;
        Packer packer(*this, client);
        for (uint32_t slot = 0; slot < humans_; ++slot) {
            if (Owns(client, slot) || lowest_[slot] == kNoFrame) continue;
            const uint32_t from = client.ack == kNoFrame ? lowest_[slot] : std::max(client.ack + 1, lowest_[slot]);
            const uint32_t to = std::min(newest_[slot], from + kResendFrames - 1);
            for (uint32_t frame = from; frame <= to && to != kNoFrame;) {
                if (!Has(slot, frame)) {
                    ++frame;
                    continue;
                }
                uint32_t last = frame;
                while (last + 1 <= to && Has(slot, last + 1)) ++last;
                packer.Add(slot, frame, last);
                frame = last + 1;
            }
        }
        client.lastResend = now;
        if (packer.Finish()) ++resends_;
    }

    void SendReadySet(Client& client) {
        std::array<uint8_t, sizeof(Header) + 32> datagram{};
        const Header header = MakeHeader(Kind::ReadySet, kAnySlot, 0, 0, kNoFrame, client.token);
        std::memcpy(datagram.data(), &header, sizeof(header));
        for (uint32_t slot = 0; slot < humans_; ++slot) {
            if (ready_[slot]) datagram[sizeof(Header) + slot / 8] |= uint8_t(1u << (slot % 8));
        }
        Send(client, datagram.data(), datagram.size());
    }

    void HandleCheck(const Client& client, uint32_t frame, uint64_t hash) {
        CheckEntry& entry = checks_[frame];
        if (entry.reports++ == 0) {
            entry.slot = uint8_t(client.first);
            entry.hash = hash;
        } else if (hash != entry.hash) {
            entry.differs = true;
            if (!desynced_[client.first]) {
                desynced_[client.first] = true;
                RT_LOGF("netplay-relay", "DESYNC at race frame %u: slot %u's race (%016llx) differs from slot %u's (%016llx)\n", frame,
                        client.first, (unsigned long long)hash, entry.slot, (unsigned long long)entry.hash);
                std::array<uint8_t, sizeof(Header) + sizeof(DesyncBody)> datagram{};
                DesyncBody body{frame, uint8_t(client.first), entry.slot, 0, hash, entry.hash};
                std::memcpy(datagram.data() + sizeof(Header), &body, sizeof(body));
                for (Client& other : clients_) {
                    const Header header = MakeHeader(Kind::Desync, kAnySlot, 0, frame, kNoFrame, other.token);
                    std::memcpy(datagram.data(), &header, sizeof(header));
                    Send(other, datagram.data(), datagram.size());
                }
            }
        }
        // Frames everyone has reported long ago: a line now and then that the races agree.
        while (!checks_.empty() && checks_.begin()->first + 600 < frame) {
            const auto& [old, result] = *checks_.begin();
            if (old % kCheckLogEvery == 0) {
                RT_LOGF("netplay-relay", "race frame %u: %u races %s\n", old, result.reports, result.differs ? "differ" : "agree");
            }
            checks_.erase(checks_.begin());
        }
    }

    NetplayRelay::Options options_;
    Socket socket_;
    std::vector<Client> clients_;
    std::vector<std::vector<Entry>> ring_;
    std::vector<int> owner_;
    std::vector<uint32_t> lowest_, newest_;
    std::vector<bool> ready_, desynced_;
    std::vector<Member> members_;
    bool roomDirty_ = false, started_ = false;
    uint32_t humans_ = 0;  // set at the start
    std::vector<uint8_t> start_;  // the Start datagram everyone gets (its header filled per client)
    Clock::time_point lastRoom_{}, lastStart_{};
    std::vector<std::pair<uint32_t, uint32_t>> fresh_;  // (slot, race frame) received since the last flush
    std::map<uint32_t, CheckEntry> checks_;
    bool raceStarted_ = false;
    uint32_t lagMs_, lossPercent_;
    std::mt19937 loss_{12345};
    std::mt19937 tokens_;
    std::deque<Delayed> queue_;
    uint64_t bytesIn_ = 0, bytesOut_ = 0;
    uint32_t statsFrame_ = 0;
    uint32_t datagramsIn_ = 0, datagramsOut_ = 0, resends_ = 0;
};

} // namespace NetplayRelayDetail

void NetplayRelay::Start(const Options& options) {
    using namespace NetplayRelayDetail;
    uint32_t address = INADDR_ANY;
    if (options.bindHost != "0.0.0.0") {
        sockaddr_in resolved{};
        if (!Resolve(options.bindHost, options.port, resolved)) {
            throw std::runtime_error("netplay host: cannot resolve " + options.bindHost);
        }
        address = ntohl(resolved.sin_addr.s_addr);
    }
    const Socket socket = OpenUdp(address, options.port);
    if (socket == kNoSocket) {
        throw std::runtime_error("netplay host: cannot use UDP port " + std::to_string(options.port) + " (in use?)");
    }
    RT_LOGF("netplay-relay", "hosting on %s:%u, room for %u humans, input delay %u\n", options.bindHost.c_str(), unsigned(options.port),
            options.humans ? options.humans : kSlots, options.delay);
    auto* relay = new Relay(options, socket);  // runs until the game exits
    std::thread([relay] { relay->Run(); }).detach();
}

uint32_t NetplayRelay::ClientsKnowUpTo() {
    return NetplayRelayDetail::g_clientsKnow.load(std::memory_order_relaxed);
}
