// Hosting an ad hoc session from the game: the built-in server, announced on
// the local network, with this instance's own client connected to it over
// the loopback address.
#include "../profile.hpp"
#include "adhoc/client.hpp"
#include "adhoc/discovery.hpp"
#include "adhoc/port_mapping.hpp"
#include "adhoc/server.hpp"
#include "adhoc/session.hpp"
#include "settings/settings.hpp"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <vector>

namespace portablekit {
namespace {

// The product code other players see in the announcement. Players of the
// game's PSP release log in with the same one.

constexpr std::size_t kRecentAddresses = 5u;

struct HostState {
    std::mutex mutex;
    adhoc::Server server;
    std::string error;
    std::uint16_t port{};
    std::vector<adhoc::ForwardedPort> also;  // the game's own ports to forward
};

// Never destroyed: the discovery thread asks the server for its player count
// until the process ends, and a server still running at exit simply ends
// with it, which its players see as a lost connection.
HostState &host() {
    static HostState *state = new HostState;
    return *state;
}

void remember(const std::string &address) {
    settings::Settings &s = settings::current();
    auto &recent = s.adhoc_recent;
    recent.erase(std::remove(recent.begin(), recent.end(), address), recent.end());
    recent.insert(recent.begin(), address);
    if (recent.size() > kRecentAddresses) recent.resize(kRecentAddresses);
}

// The server's two ports and the game's own, asked of the router, unless the
// setting or <PREFIX>_NO_ROUTER_PORTS turns that off.
void open_router_ports(std::uint16_t adhocctl_port, const std::vector<adhoc::ForwardedPort> &also) {
    const char *off = std::getenv(portablekit::env_name("NO_ROUTER_PORTS").c_str());
    if (!settings::current().adhoc_router_ports || (off != nullptr && *off != '\0' && *off != '0')) return;
    std::vector<adhoc::ForwardedPort> ports = {{false, adhocctl_port}, {false, adhoc::relay_port_for(adhocctl_port)}};
    for (const adhoc::ForwardedPort &port : also)
        if (std::find(ports.begin(), ports.end(), port) == ports.end()) ports.push_back(port);
    adhoc::PortMapper::get().start(ports);
}

} // namespace

void adhoc_host_forward_also(adhoc::ForwardedPort port) {
    HostState &state = host();
    std::lock_guard lock(state.mutex);
    if (std::find(state.also.begin(), state.also.end(), port) == state.also.end()) state.also.push_back(port);
}

adhoc::RouterStatus adhoc_router_status() { return adhoc::PortMapper::get().status(); }

std::string adhoc_server_address() {
    if (adhoc_hosting()) {
        const std::uint16_t port = host().port;
        return port == adhoc::kAdhocctlPort ? std::string("127.0.0.1") : "127.0.0.1:" + std::to_string(port);
    }
    return settings::current().adhoc_server;
}

bool adhoc_host_start() {
    HostState &state = host();
    std::vector<adhoc::ForwardedPort> also;
    std::uint16_t port = 0;
    {
        std::lock_guard lock(state.mutex);
        if (state.server.running()) return true;
        adhoc::ServerConfig config;
        config.adhocctl_port = static_cast<std::uint16_t>(settings::current().adhoc_host_port);
        if (!state.server.start(config)) {
            state.error = state.server.status().error;
            return false;
        }
        state.error.clear();
        state.port = config.adhocctl_port;
        port = state.port;
        also = state.also;
        adhoc::Server *server = &state.server;
        adhoc::Discovery::get().start_announcing(config.adhocctl_port, [server] {
            adhoc::Announcement info;
            info.name = adhoc_player_name();
            info.product = portablekit::game().adhoc_product_code;
            info.players = static_cast<unsigned>(server->status().players.size());
            return info;
        });
    }
    settings::Settings &s = settings::current();
    if (!s.adhoc && settings::overridden_by("network.adhoc").empty()) {
        s.adhoc = true;
        settings::save();
    }
    adhoc::Client::log("[adhoc] hosting a session", true);
    open_router_ports(port, also);
    adhoc_apply_settings(true);
    return true;
}

void adhoc_host_stop() {
    HostState &state = host();
    {
        std::lock_guard lock(state.mutex);
        if (!state.server.running()) return;
        adhoc::Discovery::get().stop_announcing();
        state.server.stop();
        state.port = 0u;
    }
    adhoc::PortMapper::get().stop();
    adhoc::Client::log("[adhoc] stopped hosting", true);
    adhoc_apply_settings(true);
}

bool adhoc_hosting() { return host().server.running(); }

std::string adhoc_host_error() {
    std::lock_guard lock(host().mutex);
    return host().error;
}

adhoc::ServerStatus adhoc_host_status() { return host().server.status(); }

void adhoc_shutdown() noexcept {
    try {
        adhoc::PortMapper::get().stop();
    } catch (...) {
    }
    try {
        HostState &state = host();
        std::lock_guard lock(state.mutex);
        adhoc::Discovery::get().shutdown();
        state.server.stop();
        state.port = 0u;
    } catch (...) {
    }
    adhoc::Discovery::get().shutdown();
    adhoc::Client::get().shutdown();
}

void adhoc_remember(const std::string &address) {
    if (!address.empty()) remember(address);
}

void adhoc_join(const std::string &address) {
    if (address.empty()) return;
    if (adhoc_hosting()) {
        HostState &state = host();
        std::lock_guard lock(state.mutex);
        adhoc::Discovery::get().stop_announcing();
        state.server.stop();
        state.port = 0u;
        adhoc::PortMapper::get().stop();
    }
    settings::Settings &s = settings::current();
    if (settings::overridden_by("network.server").empty()) s.adhoc_server = address;
    if (settings::overridden_by("network.adhoc").empty()) s.adhoc = true;
    remember(address);
    settings::save();
    adhoc::Client::log("[adhoc] joining the session at " + address, true);
    adhoc_apply_settings(true);
}

} // namespace portablekit
