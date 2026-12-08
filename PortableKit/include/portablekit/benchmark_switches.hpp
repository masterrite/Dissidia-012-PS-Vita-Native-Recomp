#pragma once

#include <atomic>
#include <cstdlib>
#include <cstring>

namespace portablekit::bench {

// The main corpus and the renderer live in the same Vita executable.
// Constant-initialized globals (no thread-safe static guard: generated code
// checks some of them in hot loops, where each guard check was a call and a
// memory barrier on ARM), set from the environment by load_from_env() once
// the platform has imported env.txt.
class Switch {
public:
    // `needs_hook`: the switch only acts through a call the generated code
    // makes (a PSPRECOMP_HOOKS_FILE hook, vita/perf/hooks.txt), whose
    // start-up statement calls mark_installed(). Without it the switch stays
    // off, so the menu and the [bench-config] line cannot claim it is on.
    constexpr Switch(const char *name, bool needs_hook) : name_(name), needs_hook_(needs_hook) {}
    void load() {
        const char *value = std::getenv(name_);
        state_.store(value && std::strcmp(value, "1") == 0 && available(), std::memory_order_relaxed);
    }
    unsigned state() const { return state_.load(std::memory_order_relaxed); }
    bool on() const { return (state() & 1u) != 0; }
    // One menu writer. The generation also distinguishes off/on cycles
    // between samples from one continuous profiling session.
    void set(bool value) {
        if (value && !available()) return;
        if (on() != value) state_.fetch_add(1u, std::memory_order_relaxed);
    }
    // Generated code's start-up statements (static initialisers, before main).
    void mark_installed() { installed_.store(true, std::memory_order_relaxed); }
    bool available() const { return !needs_hook_ || installed_.load(std::memory_order_relaxed); }
private:
    const char *name_;
    bool needs_hook_;
    std::atomic<unsigned> state_{0};
    std::atomic<bool> installed_{false};
};

inline Switch g_angle{"D012_NATIVE_ANGLE", true};
inline Switch g_geometry{"D012_BORROW_GEOMETRY", false};
inline Switch g_map_low{"D012_NATIVE_MAP_LOW", true};
inline Switch g_profile{"D012_PATH_PROFILE", true};
inline Switch &angle() { return g_angle; }
inline Switch &geometry() { return g_geometry; }
inline Switch &map_low() { return g_map_low; }
inline Switch &profile() { return g_profile; }
// After env.txt is imported (vita_platform.cpp).
inline void load_from_env() {
    g_angle.load();
    g_geometry.load();
    g_map_low.load();
    g_profile.load();
}

} // namespace portablekit::bench
