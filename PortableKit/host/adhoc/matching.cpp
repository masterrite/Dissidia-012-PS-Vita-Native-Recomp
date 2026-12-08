#include "adhoc/matching.hpp"

#include <utility>

namespace portablekit::adhoc {
namespace {

// Every packet: "PM", a type, the sender's mode, then the body.
constexpr char kMagic0 = 'P';
constexpr char kMagic1 = 'M';
constexpr std::size_t kHeaderSize = 4u;

constexpr char kHello = 'H';
constexpr char kRequest = 'R';
constexpr char kAccept = 'A';
constexpr char kCancel = 'X';
constexpr char kBye = 'B';
constexpr char kKeepalive = 'K';
constexpr char kData = 'D';     // u32 sequence, then the payload
constexpr char kDataAck = 'd';  // u32 sequence

std::string u32_bytes(std::uint32_t value) {
    std::string bytes(4u, '\0');
    for (std::size_t i = 0; i < 4u; ++i) bytes[i] = static_cast<char>((value >> (8u * i)) & 0xFFu);
    return bytes;
}

std::uint32_t read_u32(const std::string &bytes, std::size_t offset) {
    std::uint32_t value = 0u;
    for (std::size_t i = 0; i < 4u; ++i)
        value |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[offset + i])) << (8u * i);
    return value;
}

} // namespace

const char *matching_event_name(MatchingEvent event) {
    switch (event) {
    case MatchingEvent::Hello: return "HELLO";
    case MatchingEvent::Request: return "REQUEST";
    case MatchingEvent::Leave: return "LEAVE";
    case MatchingEvent::Deny: return "DENY";
    case MatchingEvent::Cancel: return "CANCEL";
    case MatchingEvent::Accept: return "ACCEPT";
    case MatchingEvent::Established: return "ESTABLISHED";
    case MatchingEvent::Timeout: return "TIMEOUT";
    case MatchingEvent::Error: return "ERROR";
    case MatchingEvent::Bye: return "BYE";
    case MatchingEvent::Data: return "DATA";
    case MatchingEvent::DataAck: return "DATA_ACK";
    case MatchingEvent::DataTimeout: return "DATA_TIMEOUT";
    }
    return "?";
}

Matching::Matching(const Mac &self, const MatchingConfig &config, Send send)
    : self_(self), config_(config), send_(std::move(send)) {}

void Matching::start(std::string hello, std::uint64_t now_us) {
    running_ = true;
    hello_ = std::move(hello);
    peers_.clear();
    if (advertising()) send_hello(now_us);
}

void Matching::stop() {
    if (running_) send(kBroadcastMac, kBye, {});
    running_ = false;
    peers_.clear();
}

void Matching::set_hello(std::string hello, std::uint64_t now_us) {
    hello_ = std::move(hello);
    if (advertising()) send_hello(now_us);
}

std::uint32_t Matching::select_target(const Mac &peer, std::string data, std::uint64_t now_us) {
    if (!running_) return matching_error::kNotRunning;
    if (peer == self_ || peer == kBroadcastMac) return matching_error::kInvalidArg;
    const auto found = peers_.find(peer);
    if (found != peers_.end() && found->second.link == Link::Asked) {
        // Accepting a peer that asked.
        if (config_.mode == MatchingMode::P2P && established_count() != 0u) return matching_error::kAlreadyEstablished;
        if (config_.mode == MatchingMode::Parent && established_count() + 1u >= config_.max_peers)
            return matching_error::kExceedMaxPeers;
        Peer &entry = found->second;
        entry.link = Link::Established;
        entry.since_us = now_us;
        entry.sent_us = now_us;
        entry.attempts = 0u;
        entry.request = std::move(data);
        send(peer, kAccept, entry.request);
        notice(MatchingEvent::Established, peer);
        return 0u;
    }
    if (found != peers_.end()) {
        switch (found->second.link) {
        case Link::Asking: return matching_error::kRequestInProgress;
        case Link::Established: return matching_error::kAlreadyEstablished;
        default: break;
        }
    }
    // Asking to join: a parent never asks, and a child or P2P peer joins one.
    if (config_.mode == MatchingMode::Parent) return matching_error::kTargetNotReady;
    if (found == peers_.end()) return matching_error::kUnknownTarget;
    if (established_count() != 0u) return matching_error::kAlreadyEstablished;
    for (const auto &[mac, other] : peers_)
        if (other.link == Link::Asking) return matching_error::kRequestInProgress;
    Peer &entry = found->second;
    entry.link = Link::Asking;
    entry.since_us = now_us;
    entry.sent_us = now_us;
    entry.attempts = 0u;
    entry.request = std::move(data);
    send(peer, kRequest, entry.request);
    return 0u;
}

std::uint32_t Matching::cancel_target(const Mac &peer, std::string data) {
    if (!running_) return matching_error::kNotRunning;
    const auto found = peers_.find(peer);
    if (found == peers_.end() || found->second.link == Link::Heard) return matching_error::kUnknownTarget;
    send(peer, kCancel, data);
    Peer &entry = found->second;
    entry.link = Link::Heard;
    entry.request.clear();
    entry.sending.reset();
    return 0u;
}

std::uint32_t Matching::send_data(const Mac &peer, std::string data, std::uint64_t now_us) {
    if (!running_) return matching_error::kNotRunning;
    if (data.empty()) return matching_error::kInvalidDataLen;
    const auto found = peers_.find(peer);
    if (found == peers_.end() || found->second.link != Link::Established) return matching_error::kNotEstablished;
    Peer &entry = found->second;
    if (entry.sending) return matching_error::kDataBusy;
    entry.sending = entry.next_sequence++;
    entry.send_buffer = u32_bytes(*entry.sending) + data;
    entry.data_sent_us = now_us;
    entry.data_attempts = 0u;
    send(peer, kData, entry.send_buffer);
    return 0u;
}

std::uint32_t Matching::abort_send(const Mac &peer) {
    const auto found = peers_.find(peer);
    if (found == peers_.end()) return matching_error::kUnknownTarget;
    found->second.sending.reset();
    return 0u;
}

void Matching::receive(const Mac &from, const std::string &packet, std::uint64_t now_us) {
    if (!running_ || from == self_ || packet.size() < kHeaderSize || packet[0] != kMagic0 || packet[1] != kMagic1)
        return;
    const char type = packet[2];
    const auto mode = static_cast<MatchingMode>(static_cast<std::uint8_t>(packet[3]));
    std::string body = packet.substr(kHeaderSize);
    auto found = peers_.find(from);
    if (found != peers_.end()) found->second.heard_us = now_us;

    switch (type) {
    case kHello: {
        if (found == peers_.end()) {
            if (!hears_hellos_from(mode)) return;
            Peer entry;
            entry.mode = mode;
            entry.heard_us = now_us;
            entry.since_us = now_us;
            found = peers_.emplace(from, entry).first;
        }
        found->second.mode = mode;
        if (hears_hellos_from(mode)) notice(MatchingEvent::Hello, from, std::move(body));
        return;
    }
    case kRequest: {
        const bool fits = (config_.mode == MatchingMode::P2P && mode == MatchingMode::P2P) ||
                          (config_.mode == MatchingMode::Parent && mode == MatchingMode::Child);
        if (!fits) return;
        if (found != peers_.end()) {
            const Link link = found->second.link;
            if (link == Link::Asked) return;  // a resend
            if (link == Link::Established) {
                send(from, kAccept, found->second.request);  // the accept was lost
                return;
            }
        }
        const bool full = config_.mode == MatchingMode::P2P ? established_count() != 0u
                                                            : established_count() + 1u >= config_.max_peers;
        if (full) {
            send(from, kCancel, {});
            return;
        }
        if (found == peers_.end()) {
            Peer entry;
            entry.mode = mode;
            entry.heard_us = now_us;
            found = peers_.emplace(from, entry).first;
        }
        found->second.link = Link::Asked;
        found->second.since_us = now_us;
        notice(MatchingEvent::Request, from, std::move(body));
        return;
    }
    case kAccept: {
        if (found == peers_.end()) return;
        Peer &entry = found->second;
        if (entry.link != Link::Asking) return;
        entry.link = Link::Established;
        entry.since_us = now_us;
        entry.sent_us = now_us;
        entry.request.clear();
        notice(MatchingEvent::Accept, from, std::move(body));
        notice(MatchingEvent::Established, from);
        return;
    }
    case kCancel: {
        if (found == peers_.end()) return;
        Peer &entry = found->second;
        MatchingEvent event{};
        switch (entry.link) {
        case Link::Asking: event = MatchingEvent::Deny; break;
        case Link::Asked: event = MatchingEvent::Cancel; break;
        case Link::Established: event = MatchingEvent::Leave; break;
        case Link::Heard: return;
        }
        entry.link = Link::Heard;
        entry.request.clear();
        entry.sending.reset();
        notice(event, from, std::move(body));
        return;
    }
    case kBye: {
        if (found == peers_.end()) return;
        peers_.erase(found);
        notice(MatchingEvent::Bye, from);
        return;
    }
    case kKeepalive: return;
    case kData: {
        if (body.size() < 4u) return;
        const std::uint32_t sequence = read_u32(body, 0u);
        send(from, kDataAck, u32_bytes(sequence));
        if (found == peers_.end() || found->second.link != Link::Established) return;
        if (sequence == found->second.last_received) return;  // a resend whose ack was lost
        found->second.last_received = sequence;
        notice(MatchingEvent::Data, from, body.substr(4u));
        return;
    }
    case kDataAck: {
        if (body.size() < 4u || found == peers_.end()) return;
        Peer &entry = found->second;
        if (!entry.sending || *entry.sending != read_u32(body, 0u)) return;
        entry.sending.reset();
        entry.send_buffer.clear();
        notice(MatchingEvent::DataAck, from);
        return;
    }
    default: return;
    }
}

void Matching::tick(std::uint64_t now_us) {
    if (!running_) return;
    if (advertising() && now_us - hello_sent_us_ >= config_.hello_us) send_hello(now_us);
    const std::uint64_t quiet_limit = config_.keepalive_us * 3u;
    std::vector<Mac> gone;
    for (auto &[mac, entry] : peers_) {
        switch (entry.link) {
        case Link::Heard:
            if (now_us - entry.heard_us > config_.hello_us * 3u) gone.push_back(mac);
            break;
        case Link::Asking:
            if (now_us - entry.sent_us < config_.retransmit_us) break;
            if (entry.attempts >= config_.retries) {
                entry.link = Link::Heard;
                entry.request.clear();
                notice(MatchingEvent::Timeout, mac);
                break;
            }
            ++entry.attempts;
            entry.sent_us = now_us;
            send(mac, kRequest, entry.request);
            break;
        case Link::Asked: break;
        case Link::Established:
            if (now_us - entry.heard_us > quiet_limit) {
                entry.link = Link::Heard;
                entry.sending.reset();
                notice(MatchingEvent::Timeout, mac);
                break;
            }
            if (now_us - entry.sent_us >= config_.keepalive_us) {
                entry.sent_us = now_us;
                send(mac, kKeepalive, {});
            }
            break;
        }
        if (entry.sending && now_us - entry.data_sent_us >= config_.retransmit_us) {
            if (entry.data_attempts >= config_.retries) {
                entry.sending.reset();
                entry.send_buffer.clear();
                notice(MatchingEvent::DataTimeout, mac);
            } else {
                ++entry.data_attempts;
                entry.data_sent_us = now_us;
                send(mac, kData, entry.send_buffer);
            }
        }
    }
    for (const Mac &mac : gone) peers_.erase(mac);
}

std::vector<MatchingNotice> Matching::take_notices() { return std::exchange(notices_, {}); }

std::vector<Mac> Matching::members() const {
    std::vector<Mac> list;
    for (const auto &[mac, entry] : peers_)
        if (entry.link == Link::Established) list.push_back(mac);
    return list;
}

bool Matching::advertising() const {
    if (!running_) return false;
    switch (config_.mode) {
    case MatchingMode::Parent: return established_count() + 1u < config_.max_peers;
    case MatchingMode::Child: return false;
    case MatchingMode::P2P: return established_count() == 0u;
    }
    return false;
}

std::size_t Matching::established_count() const {
    std::size_t count = 0u;
    for (const auto &[mac, entry] : peers_)
        if (entry.link == Link::Established) ++count;
    return count;
}

bool Matching::hears_hellos_from(MatchingMode mode) const {
    if (!running_ || established_count() != 0u) return false;
    if (config_.mode == MatchingMode::P2P) return mode == MatchingMode::P2P;
    if (config_.mode == MatchingMode::Child) return mode == MatchingMode::Parent;
    return false;
}

void Matching::notice(MatchingEvent event, const Mac &peer, std::string data) {
    notices_.push_back(MatchingNotice{event, peer, std::move(data)});
}

void Matching::send(const Mac &to, char type, const std::string &body) {
    std::string packet;
    packet.reserve(kHeaderSize + body.size());
    packet.push_back(kMagic0);
    packet.push_back(kMagic1);
    packet.push_back(type);
    packet.push_back(static_cast<char>(static_cast<std::uint8_t>(config_.mode)));
    packet += body;
    send_(to, packet);
}

void Matching::send_hello(std::uint64_t now_us) {
    hello_sent_us_ = now_us;
    send(kBroadcastMac, kHello, hello_);
}

} // namespace portablekit::adhoc
