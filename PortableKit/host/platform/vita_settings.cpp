// PS Vita: settings kept on the card (vita_settings.hpp). The file is plain
// text, one `key = on` or `key = off` a line, or `key = text` for a text value.

#if defined(__vita__)

#include "platform/vita_settings.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>

namespace portablekit::vita::settings {
namespace {

struct Registry {
    std::mutex lock;
    std::vector<Toggle> toggles;
    std::map<std::string, bool> stored;  // what the file said, by key
    std::map<std::string, std::string> texts;  // its text values (see text())
    std::string path;
    bool loaded = false;
};

Registry &registry() {
    static Registry *r = new Registry;  // never destroyed: toggles may be added from static initialisers
    return *r;
}

std::string trim(const std::string &s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1u);
}

} // namespace

void add(Toggle toggle) {
    Registry &r = registry();
    std::function<void(bool)> apply;
    bool value = false;
    {
        std::lock_guard guard(r.lock);
        if (r.loaded && toggle.saved) {
            if (const auto found = r.stored.find(toggle.key); found != r.stored.end()) {
                apply = toggle.set;
                value = found->second;
            }
        }
        const auto same = std::find_if(r.toggles.begin(), r.toggles.end(),
                                       [&toggle](const Toggle &t) { return t.key == toggle.key; });
        if (same != r.toggles.end()) *same = std::move(toggle);
        else r.toggles.push_back(std::move(toggle));
    }
    if (apply) apply(value);
}

void load(const std::string &path) {
    Registry &r = registry();
    std::vector<std::pair<std::function<void(bool)>, bool>> apply;
    {
        std::lock_guard guard(r.lock);
        r.path = path;
        r.loaded = true;
        r.stored.clear();
        r.texts.clear();
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line)) {
            const auto equals = line.find('=');
            if (line.empty() || line[0] == '#' || equals == std::string::npos) continue;
            const std::string key = trim(line.substr(0, equals)), value = trim(line.substr(equals + 1u));
            if (value == "on") r.stored[key] = true;
            else if (value == "off") r.stored[key] = false;
            else if (!key.empty() && !value.empty()) r.texts[key] = value;
        }
        for (const Toggle &t : r.toggles) {
            if (!t.saved) continue;
            if (const auto found = r.stored.find(t.key); found != r.stored.end()) apply.emplace_back(t.set, found->second);
        }
        std::cout << "[settings] " << r.stored.size() << " setting(s) read from " << path << std::endl;
    }
    for (auto &[set, value] : apply) set(value);
    // A key no toggle has any more (a setting since removed) leaves the file.
    bool stale = false;
    {
        std::lock_guard guard(r.lock);
        for (const auto &[key, value] : r.stored) {
            (void)value;
            stale = stale || std::none_of(r.toggles.begin(), r.toggles.end(), [&key](const Toggle &t) { return t.key == key; });
        }
    }
    if (stale) {
        std::cout << "[settings] settings that no longer exist taken out of " << path << std::endl;
        save();
    }
}

void save() {
    Registry &r = registry();
    std::vector<Toggle> toggles;
    std::map<std::string, std::string> texts;
    std::string path;
    {
        std::lock_guard guard(r.lock);
        if (r.path.empty()) return;
        toggles = r.toggles;
        texts = r.texts;
        path = r.path;
    }
    std::string text = "# Settings from the Settings page (hold SELECT in the game). on or off.\n";
    std::map<std::string, bool> now;
    for (const Toggle &t : toggles) {
        if (!t.saved) continue;
        const bool on = t.get();
        now[t.key] = on;
        text += t.key + " = " + (on ? "on" : "off") + "\n";
    }
    for (const auto &[key, value] : texts) text += key + " = " + value + "\n";
    // Written beside, then moved over: a full card never leaves half a file.
    const std::string temporary = path + ".new";
    if (std::FILE *file = std::fopen(temporary.c_str(), "wb")) {
        const bool written = std::fwrite(text.data(), 1u, text.size(), file) == text.size();
        std::fclose(file);
        std::remove(path.c_str());
        if (written && std::rename(temporary.c_str(), path.c_str()) == 0) {
            std::lock_guard guard(r.lock);
            r.stored = now;
            return;
        }
    }
    std::cout << "[settings] could not write " << path << std::endl;
}

std::vector<Toggle> toggles() {
    Registry &r = registry();
    std::lock_guard guard(r.lock);
    return r.toggles;
}

bool set(const std::string &key, bool on) {
    std::function<void(bool)> apply;
    bool saved = false;
    {
        Registry &r = registry();
        std::lock_guard guard(r.lock);
        const auto found = std::find_if(r.toggles.begin(), r.toggles.end(), [&key](const Toggle &t) { return t.key == key; });
        if (found == r.toggles.end()) return false;
        apply = found->set;
        saved = found->saved;
    }
    apply(on);
    std::cout << "[settings] " << key << " " << (on ? "on" : "off") << std::endl;
    if (saved) save();
    return true;
}

std::string text(const std::string &key) {
    Registry &r = registry();
    std::lock_guard guard(r.lock);
    const auto found = r.texts.find(key);
    return found == r.texts.end() ? std::string() : found->second;
}

void set_text(const std::string &key, const std::string &value) {
    {
        Registry &r = registry();
        std::lock_guard guard(r.lock);
        const auto found = r.texts.find(key);
        if (found == r.texts.end() ? value.empty() : found->second == value) return;
        if (value.empty()) r.texts.erase(key);
        else r.texts[key] = value;
    }
    save();
}

} // namespace portablekit::vita::settings

#endif
