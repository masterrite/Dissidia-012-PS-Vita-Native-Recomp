#pragma once

#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace psprecomp {
class Runtime;
class GuestMemory;
struct AllegrexContext;
} // namespace psprecomp

// Save states: the game's memory and what the host keeps for it (the kernel's objects, open files, music and voices),
// written to the card between two frames and put back in this run or a later one.
//
// Nothing of the game lives on the host's stack when it shows a frame, so a state is taken and loaded there
// (sceDisplaySetFrameBuf). Each module that keeps something for the game adds a Part. What cannot be put back (a film, a
// dialog, an online session, a wait only the host can end) makes the module busy: the state waits a moment for it, then
// says why not.
namespace portablekit::save_state {

// Reads or writes the same fields in the same order: one function a part for both.
class Archive {
public:
    Archive() = default;  // writes
    explicit Archive(std::span<const std::uint8_t> from) : from_(from), reading_(true) {}
    [[nodiscard]] bool reading() const noexcept { return reading_; }
    [[nodiscard]] bool ok() const noexcept { return ok_ && (!reading_ || at_ == from_.size()); }
    [[nodiscard]] std::vector<std::uint8_t> &written() noexcept { return to_; }

    void bytes(void *data, std::size_t size) {
        if (!reading_) {
            const auto *from = static_cast<const std::uint8_t *>(data);
            to_.insert(to_.end(), from, from + size);
        } else if (size <= from_.size() - at_ && ok_) {
            std::memcpy(data, from_.data() + at_, size);
            at_ += size;
        } else {
            std::memset(data, 0, size);
            ok_ = false;
        }
    }
    // Reading, something is left: for a field that not every state has, last in its part.
    [[nodiscard]] bool more() const noexcept { return reading_ && ok_ && at_ < from_.size(); }
    template <typename... T> void operator()(T &...values) { (field(values), ...); }
    // A container's size; when reading, 0 for one the rest could not hold.
    std::uint32_t count(std::size_t size) {
        std::uint32_t n = static_cast<std::uint32_t>(size);
        field(n);
        if (reading_ && n > from_.size() - at_) {
            ok_ = false;
            n = 0u;
        }
        return n;
    }
    // A map with an element function: element(value).
    template <typename Map, typename Element> void map(Map &map, Element element) {
        std::uint32_t n = count(map.size());
        if (!reading_) {
            for (auto &[key, value] : map) {
                auto k = key;
                field(k);
                element(value);
            }
            return;
        }
        map.clear();
        for (; n != 0u && ok_; --n) {
            typename Map::key_type key{};
            field(key);
            element(map[key]);
        }
    }

private:
    template <typename T> void field(T &value) {
        static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>);
        bytes(&value, sizeof value);
    }
    void field(std::string &text) {
        text.resize(count(text.size()));
        bytes(text.data(), text.size());
    }
    template <typename T> void field(std::vector<T> &list) {
        list.resize(count(list.size()));
        for (T &item : list) field(item);
    }
    void field(std::vector<std::uint8_t> &list) {
        list.resize(count(list.size()));
        bytes(list.data(), list.size());
    }
    template <typename T> void field(std::deque<T> &list) {
        list.resize(count(list.size()));
        for (T &item : list) field(item);
    }
    template <typename T> void field(std::optional<T> &value) {
        bool has = value.has_value();
        field(has);
        if (reading_) value = has ? std::optional<T>(T{}) : std::nullopt;
        if (has) field(*value);
    }
    template <typename K, typename V> void field(std::map<K, V> &all) {
        map(all, [this](V &value) { field(value); });
    }

    std::vector<std::uint8_t> to_;
    std::span<const std::uint8_t> from_;
    std::size_t at_ = 0u;
    bool reading_ = false, ok_ = true;
};

struct Part {
    const char *name;
    std::uint32_t layout;  // to be changed with what `run` stores: a state with another one is refused
    std::function<void(Archive &)> run;
    std::function<std::string()> busy{};  // why not now, in words for the player; empty when it can
    std::function<void()> settle{};       // before either: what runs beside the game ends (reads, mixing)
};
// Parts run in the order they were added.
void add(Part part);

inline constexpr int kSlots = 4;
inline constexpr int kPictureWidth = 288, kPictureHeight = 160;
struct Info {
    bool exists{};
    bool usable{};  // this build can load it
    std::int64_t when{};  // seconds since 1970
    std::vector<std::uint32_t> picture;  // kPictureWidth x kPictureHeight, or empty
};
void set_folder(std::string folder);
[[nodiscard]] Info info(int slot);
bool erase(int slot);

// Why neither can be done now; empty when they can.
[[nodiscard]] std::string busy();
// Asks for a state to be saved or loaded at one of the next frames.
enum class Action { None, Save, Load };
void ask(Action action, int slot);
[[nodiscard]] bool asked() noexcept;

// What the platform shows: the picture for a state, "one moment" while it works (empty text: over), and why it failed.
struct Screen {
    std::function<std::vector<std::uint32_t>()> picture;
    std::function<void(const std::string &)> working;
    std::function<void(const std::string &)> failed;
};
void set_screen(Screen screen);

// Between two frames, `ctx` being the game's thread as it goes on after this one. True: a state was loaded, and `ctx` and
// the kernel are where it was taken.
bool at_frame(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx);

// Whether a state was loaded at the last frame: this one is its first.
[[nodiscard]] bool just_loaded() noexcept;
void frame_shown() noexcept;

// The two halves of at_frame on their own: an empty text is success. A load that fails before it changed anything says
// why; `broken` is set when it failed half way.
[[nodiscard]] std::string save(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, const std::string &path);
[[nodiscard]] std::string load(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, const std::string &path, bool &broken);

#if !defined(__vita__)
// Tests: <prefix>_STATE_TEST is a list of what to do at which frame ("2000:save0,2600:load0"; frames count from the
// program's start), "from-to:sum" printing the memory's checksums; the states are in <prefix>_STATES.
void test_frame(psprecomp::Runtime &rt);
#endif

// One block of at most 64 KiB, packed (LZ with 16-bit distances). pack returns the size, 0 when it does not get smaller
// than `room`; unpack says whether exactly `size` bytes came out.
std::size_t pack(const std::uint8_t *from, std::size_t size, std::uint8_t *to, std::size_t room);
bool unpack(const std::uint8_t *from, std::size_t packed, std::uint8_t *to, std::size_t size);

} // namespace portablekit::save_state
