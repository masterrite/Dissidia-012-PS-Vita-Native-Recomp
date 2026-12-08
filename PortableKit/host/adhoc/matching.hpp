#pragma once

// sceNetAdhocMatching: the PSP library many games build their lobbies on,
// as one protocol engine per matching object. It knows nothing of guest
// memory or of the relay; the HLE layer feeds it the datagrams that arrive on
// the object's port, gives it a way to send, and turns its notices into calls
// of the game's event handler.
//
// What the game sees, as PSP games use it:
// - A parent (mode 1) advertises itself with a hello carrying the game's data
//   while it has room for children; a child (mode 2) hears parents' hellos
//   and says nothing until it picks one; in P2P mode (3) both sides advertise
//   until they are paired with one other.
// - SelectTarget on a peer asks to join it (the peer gets REQUEST with the
//   caller's data). SelectTarget on a peer that asked accepts it: the
//   accepter gets ESTABLISHED at once, and the asker gets ACCEPT with the
//   accepter's data, then ESTABLISHED. The accepter does not wait to hear
//   back: a game may leave the group the moment it is matched (Dissidia 012
//   does), and its last datagrams can be lost with it.
// - CancelTarget withdraws a request (the peer gets CANCEL), refuses one (the
//   asker gets DENY) or leaves an established peer (it gets LEAVE). Stopping
//   says goodbye to every peer heard from (BYE).
// - SendData goes to an established peer (DATA there), and is acknowledged
//   (DATA_ACK here); one at a time per peer.
// - A request with no answer and an established peer gone quiet end in
//   TIMEOUT; unacknowledged data in DATA_TIMEOUT.
//
// The wire format is this engine's own: both ends of a session run it. The
// timings are the game's own: the hello, keepalive and retransmission
// intervals and the retry count it passes to Create.
#include "adhoc/protocol.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace portablekit::adhoc {

enum class MatchingMode : std::uint32_t { Parent = 1u, Child = 2u, P2P = 3u };

// The PSP's event numbers, as the game's handler receives them.
enum class MatchingEvent : std::uint32_t {
    Hello = 1u,
    Request = 2u,
    Leave = 3u,
    Deny = 4u,
    Cancel = 5u,
    Accept = 6u,
    Established = 7u,
    Timeout = 8u,
    Error = 9u,
    Bye = 10u,
    Data = 11u,
    DataAck = 12u,
    DataTimeout = 13u,
};

[[nodiscard]] const char *matching_event_name(MatchingEvent event);

namespace matching_error {
inline constexpr std::uint32_t kInvalidMode = 0x80410801u;
inline constexpr std::uint32_t kInvalidMaxPeers = 0x80410803u;
inline constexpr std::uint32_t kInvalidOptLen = 0x80410805u;
inline constexpr std::uint32_t kInvalidArg = 0x80410806u;
inline constexpr std::uint32_t kInvalidId = 0x80410807u;
inline constexpr std::uint32_t kIsRunning = 0x8041080Au;
inline constexpr std::uint32_t kNotRunning = 0x8041080Bu;
inline constexpr std::uint32_t kUnknownTarget = 0x8041080Cu;
inline constexpr std::uint32_t kTargetNotReady = 0x8041080Du;
inline constexpr std::uint32_t kExceedMaxPeers = 0x8041080Eu;
inline constexpr std::uint32_t kRequestInProgress = 0x8041080Fu;
inline constexpr std::uint32_t kAlreadyEstablished = 0x80410810u;
inline constexpr std::uint32_t kAlreadyInitialized = 0x80410812u;
inline constexpr std::uint32_t kNotInitialized = 0x80410813u;
inline constexpr std::uint32_t kPortInUse = 0x80410814u;
inline constexpr std::uint32_t kInvalidDataLen = 0x80410816u;
inline constexpr std::uint32_t kNotEstablished = 0x80410817u;
inline constexpr std::uint32_t kDataBusy = 0x80410818u;
} // namespace matching_error

struct MatchingConfig {
    MatchingMode mode{MatchingMode::P2P};
    std::uint32_t max_peers{2u};  // this PSP included
    std::uint64_t hello_us{5'000'000u};
    std::uint64_t keepalive_us{10'000'000u};
    std::uint32_t retries{30u};
    std::uint64_t retransmit_us{2'000'000u};
};

struct MatchingNotice {
    MatchingEvent event{};
    Mac peer{};
    std::string data;  // the peer's hello, request or accept data, or a DATA payload
};

class Matching {
public:
    // Sends one datagram to `to` on the object's port; kBroadcastMac means
    // every member of the group.
    using Send = std::function<void(const Mac &to, const std::string &packet)>;

    Matching(const Mac &self, const MatchingConfig &config, Send send);

    [[nodiscard]] const MatchingConfig &config() const noexcept { return config_; }
    [[nodiscard]] bool running() const noexcept { return running_; }

    void start(std::string hello, std::uint64_t now_us);
    // Says goodbye to every peer and forgets them.
    void stop();
    void set_hello(std::string hello, std::uint64_t now_us);
    [[nodiscard]] const std::string &hello() const noexcept { return hello_; }

    // 0, or a matching_error code.
    [[nodiscard]] std::uint32_t select_target(const Mac &peer, std::string data, std::uint64_t now_us);
    [[nodiscard]] std::uint32_t cancel_target(const Mac &peer, std::string data);
    [[nodiscard]] std::uint32_t send_data(const Mac &peer, std::string data, std::uint64_t now_us);
    [[nodiscard]] std::uint32_t abort_send(const Mac &peer);

    // One datagram from the object's port.
    void receive(const Mac &from, const std::string &packet, std::uint64_t now_us);
    // Hellos, keepalives, retransmissions and timeouts that are due.
    void tick(std::uint64_t now_us);
    [[nodiscard]] std::vector<MatchingNotice> take_notices();

    // Established peers, for the parent its children, for a child its parent.
    [[nodiscard]] std::vector<Mac> members() const;

private:
    enum class Link {
        Heard,       // a hello came from it, nothing more
        Asking,      // this side asked to join it
        Asked,       // it asked to join this side
        Established,
    };
    struct Peer {
        Link link{Link::Heard};
        MatchingMode mode{MatchingMode::P2P};
        std::uint64_t heard_us{};
        std::uint64_t since_us{};    // when the link took its current state
        std::uint64_t sent_us{};     // the last request or keepalive sent to it
        std::uint32_t attempts{};
        std::string request;         // what this side's request or accept carried, for sending again
        std::optional<std::uint32_t> sending;  // the sequence number of data waiting for an ack
        std::string send_buffer;
        std::uint64_t data_sent_us{};
        std::uint32_t data_attempts{};
        std::uint32_t next_sequence{1u};
        std::uint32_t last_received{};  // sequence of the last DATA delivered, against duplicates
    };

    [[nodiscard]] bool advertising() const;
    [[nodiscard]] std::size_t established_count() const;
    [[nodiscard]] bool hears_hellos_from(MatchingMode mode) const;
    void notice(MatchingEvent event, const Mac &peer, std::string data = {});
    void send(const Mac &to, char type, const std::string &body);
    void send_hello(std::uint64_t now_us);
    void forget(const Mac &peer);

    Mac self_;
    MatchingConfig config_;
    Send send_;
    bool running_{};
    std::string hello_;
    std::uint64_t hello_sent_us_{};
    std::map<Mac, Peer> peers_;
    std::vector<MatchingNotice> notices_;
};

} // namespace portablekit::adhoc
