#include "state/save_state.hpp"

#include "profile.hpp"
#include "kernel/kernel.hpp"
#include "overlays.hpp"
#include "psprecomp/log_printf.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <memory>
#include <new>
#include <utility>
#include <fcntl.h>
#include <unistd.h>

namespace portablekit::save_state {
namespace {

// The file: kMagic, kFormat, the time, the picture (its size, then packed blocks), the parts (count; each its name, layout
// and bytes), the memory (each region's address and size, then a block for every 64 KiB: a word with how it is kept, then
// its bytes), and a CRC-32 of all before it.
constexpr std::array<char, 8> kMagic{'P', 'K', 'S', 'T', 'A', 'T', 'E', '\0'};
constexpr std::uint32_t kFormat = 1u;
constexpr std::size_t kBlock = 0x10000u;
constexpr std::uint32_t kZeros = 0u, kPlain = 0x80000000u;  // else: the packed size

struct Region {
    std::uint32_t address, size;
};

std::vector<Region> regions(psprecomp::GuestMemory &memory) {
    return {{0x00010000u, 0x4000u}, {0x04000000u, memory.vram_size()}, {psprecomp::GuestMemory::kPhysicalBase, memory.size()}};
}

struct Module {
    std::vector<Part> parts;
    std::string folder;
    Screen screen;
    Action action = Action::None;
    int slot = 0;
    bool just_loaded = false;
    int waited = 0;  // frames since it was asked for
};

Module &module() {
    static Module m;
    return m;
}

std::string path_of(int slot) { return module().folder + "/state" + std::to_string(slot + 1) + ".d12"; }

const std::array<std::uint32_t, 256> &crc_table() {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> made{};
        for (std::uint32_t i = 0; i < 256u; ++i) {
            std::uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) c = (c & 1u) != 0u ? 0xEDB88320u ^ (c >> 1u) : c >> 1u;
            made[i] = c;
        }
        return made;
    }();
    return table;
}

std::uint32_t crc(std::uint32_t so_far, const std::uint8_t *data, std::size_t size) {
    const auto &table = crc_table();
    for (std::size_t i = 0; i < size; ++i) so_far = table[(so_far ^ data[i]) & 0xFFu] ^ (so_far >> 8u);
    return so_far;
}

class Writer {
public:
    explicit Writer(const std::string &path) : file_(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666)) { buffer_.reserve(kRoom); }
    ~Writer() {
        if (file_ >= 0) (void)::close(file_);
    }
    Writer(const Writer &) = delete;
    Writer &operator=(const Writer &) = delete;
    void put(const void *data, std::size_t size) {
        const auto *from = static_cast<const std::uint8_t *>(data);
        while (size != 0u) {
            const std::size_t part = std::min(size, kRoom - buffer_.size());
            buffer_.insert(buffer_.end(), from, from + part);
            from += part;
            size -= part;
            if (buffer_.size() == kRoom) flush();
        }
    }
    void word(std::uint32_t value) { put(&value, sizeof value); }
    // The CRC, and whether everything reached the card.
    bool finish() {
        flush();
        const std::uint32_t sum = ~crc_;
        send(&sum, sizeof sum);
        ok_ = ok_ && ::close(std::exchange(file_, -1)) == 0;
        return ok_;
    }

private:
    static constexpr std::size_t kRoom = 0x40000u;
    void flush() {
        if (buffer_.empty()) return;
        crc_ = crc(crc_, buffer_.data(), buffer_.size());
        send(buffer_.data(), buffer_.size());
        buffer_.clear();
    }
    void send(const void *data, std::size_t size) {
        const auto *from = static_cast<const std::uint8_t *>(data);
        while (ok_ && size != 0u) {
            const auto wrote = file_ < 0 ? -1 : ::write(file_, from, size);
            ok_ = wrote > 0;
            if (!ok_) return;
            from += wrote;
            size -= static_cast<std::size_t>(wrote);
        }
    }
    int file_;
    std::vector<std::uint8_t> buffer_;
    std::uint32_t crc_ = ~0u;
    bool ok_ = true;
};

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> from) : from_(from) {}
    const std::uint8_t *take(std::size_t size) {
        if (size > from_.size() - at_) {
            ok_ = false;
            return nullptr;
        }
        const std::uint8_t *here = from_.data() + at_;
        at_ += size;
        return here;
    }
    template <typename T> std::remove_const_t<T> value() {
        std::remove_const_t<T> v{};
        if (const std::uint8_t *here = take(sizeof v); here != nullptr) std::memcpy(&v, here, sizeof v);
        return v;
    }
    [[nodiscard]] bool ok() const noexcept { return ok_; }

private:
    std::span<const std::uint8_t> from_;
    std::size_t at_ = 0u;
    bool ok_ = true;
};

bool all_zero(const std::uint8_t *data, std::size_t size) {
    return data[0] == 0u && std::memcmp(data, data + 1, size - 1u) == 0;
}

void put_blocks(Writer &out, const std::uint8_t *from, std::size_t size, std::vector<std::uint8_t> &scratch) {
    for (std::size_t at = 0; at < size; at += kBlock) {
        const std::size_t part = std::min(kBlock, size - at);
        if (all_zero(from + at, part)) {
            out.word(kZeros);
            continue;
        }
        const std::size_t packed = pack(from + at, part, scratch.data(), part - part / 16u);
        out.word(packed != 0u ? static_cast<std::uint32_t>(packed) : kPlain);
        if (packed != 0u) out.put(scratch.data(), packed);
        else out.put(from + at, part);
    }
}

bool take_blocks(Reader &in, std::uint8_t *to, std::size_t size) {
    for (std::size_t at = 0; at < size; at += kBlock) {
        const std::size_t part = std::min(kBlock, size - at);
        const std::uint32_t how = in.value<std::uint32_t>();
        if (!in.ok()) return false;
        if (how == kZeros) {
            std::memset(to + at, 0, part);
            continue;
        }
        const std::uint8_t *from = in.take(how == kPlain ? part : how);
        if (from == nullptr) return false;
        if (how == kPlain) std::memcpy(to + at, from, part);
        else if (!unpack(from, how, to + at, part)) return false;
    }
    return true;
}

// Reads a file, or as much of its start as `most`.
std::vector<std::uint8_t> read_file(const std::string &path, std::size_t most) {
    std::vector<std::uint8_t> data;
    struct File {
        int fd;
        ~File() {
            if (fd >= 0) (void)::close(fd);
        }
    } file{::open(path.c_str(), O_RDONLY)};
    if (file.fd < 0) return data;
    const auto size = ::lseek(file.fd, 0, SEEK_END);
    if (size <= 0 || ::lseek(file.fd, 0, SEEK_SET) != 0) return data;
    data.resize(static_cast<std::size_t>(std::min<std::uint64_t>(static_cast<std::uint64_t>(size), most)));
    std::size_t got = 0u;
    while (got < data.size()) {
        const auto read = ::read(file.fd, data.data() + got, data.size() - got);
        if (read <= 0) break;
        got += static_cast<std::size_t>(read);
    }
    data.resize(got);
    return data;
}

void settle() {
    for (const Part &part : module().parts)
        if (part.settle) part.settle();
}

double ms_since(std::chrono::steady_clock::time_point from) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

} // namespace

void add(Part part) { module().parts.push_back(std::move(part)); }
void set_folder(std::string folder) { module().folder = std::move(folder); }
void set_screen(Screen screen) { module().screen = std::move(screen); }

std::string busy() {
    for (const Part &part : module().parts)
        if (part.busy)
            if (std::string why = part.busy(); !why.empty()) return why;
    return {};
}

void ask(Action action, int slot) {
    Module &m = module();
    m.action = action;
    m.slot = slot;
    m.waited = 0;
}

bool just_loaded() noexcept { return module().just_loaded; }
void frame_shown() noexcept { module().just_loaded = false; }
bool asked() noexcept { return module().action != Action::None; }

bool erase(int slot) { return std::remove(path_of(slot).c_str()) == 0; }

Info info(int slot) {
    Info made;
    const std::vector<std::uint8_t> head = read_file(path_of(slot), 0x40000u);
    Reader in(head);
    if (in.value<decltype(kMagic)>() != kMagic || !in.ok()) return made;
    made.exists = true;
    made.usable = in.value<std::uint32_t>() == kFormat;
    if (!made.usable) return made;
    made.when = in.value<std::int64_t>();
    const std::uint32_t pixels = in.value<std::uint32_t>();
    if (pixels == static_cast<std::uint32_t>(kPictureWidth * kPictureHeight)) {
        made.picture.resize(pixels);
        if (!take_blocks(in, reinterpret_cast<std::uint8_t *>(made.picture.data()), pixels * 4u)) made.picture.clear();
        if (made.picture.empty()) return made;
    }
    // The parts it holds, against this build's: their names and layouts.
    const std::uint32_t parts = in.value<std::uint32_t>();
    made.usable = in.ok() && parts == module().parts.size();
    for (std::uint32_t i = 0; made.usable && i < parts; ++i) {
        const std::uint32_t name = in.value<std::uint32_t>(), layout = in.value<std::uint32_t>(), size = in.value<std::uint32_t>();
        if (!in.ok()) break;  // (beyond the start of the file: the load looks at the rest)
        made.usable = name == crc(~0u, reinterpret_cast<const std::uint8_t *>(module().parts[i].name), std::strlen(module().parts[i].name)) &&
                      layout == module().parts[i].layout;
        if (in.take(size) == nullptr) break;
    }
    return made;
}

std::string save(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, const std::string &path) {
    Module &m = module();
    const auto started = std::chrono::steady_clock::now();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    const std::string unfinished = path + ".new";
    {
        std::vector<std::uint8_t> scratch(kBlock);
        Writer out(unfinished);
        out.put(kMagic.data(), kMagic.size());
        out.word(kFormat);
        const std::int64_t now = std::time(nullptr);
        out.put(&now, sizeof now);
        const std::vector<std::uint32_t> picture = m.screen.picture ? m.screen.picture() : std::vector<std::uint32_t>{};
        out.word(static_cast<std::uint32_t>(picture.size()));
        put_blocks(out, reinterpret_cast<const std::uint8_t *>(picture.data()), picture.size() * 4u, scratch);
        if (m.screen.working) m.screen.working("Saving...");
        out.word(static_cast<std::uint32_t>(m.parts.size()));
        kernel().set_state_context(&ctx);
        for (const Part &part : m.parts) {
            Archive archive;
            part.run(archive);
            const std::vector<std::uint8_t> &bytes = archive.written();
            out.word(crc(~0u, reinterpret_cast<const std::uint8_t *>(part.name), std::strlen(part.name)));
            out.word(part.layout);
            out.word(static_cast<std::uint32_t>(bytes.size()));
            out.put(bytes.data(), bytes.size());
        }
        kernel().set_state_context(nullptr);
        const std::vector<Region> all = regions(rt.memory());
        out.word(static_cast<std::uint32_t>(all.size()));
        for (const Region &region : all) {
            out.word(region.address);
            out.word(region.size);
            put_blocks(out, rt.memory().raw_pointer(region.address, region.size), region.size, scratch);
        }
        if (!out.finish()) {
            std::remove(unfinished.c_str());
            return "The state could not be written: is there room on the memory card?";
        }
    }
    std::remove(path.c_str());
    if (std::rename(unfinished.c_str(), path.c_str()) != 0) return "The state could not be written.";
    ::portablekit::log_printf("[state] saved to %s in %.0f ms (%llu KiB)\n", path.c_str(), ms_since(started),
                              static_cast<unsigned long long>(std::filesystem::file_size(path, ec) >> 10u));
    return {};
}

std::string load(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, const std::string &path, bool &broken) {
    Module &m = module();
    broken = false;
    const auto started = std::chrono::steady_clock::now();
    std::vector<std::uint8_t> file;
    try {
        file = read_file(path, SIZE_MAX);
    } catch (const std::bad_alloc &) {
        return "There is not enough memory to load the state.";
    }
    // Everything that can be wrong with the file is found before the game is touched.
    std::uint32_t sum = 0u;
    if (file.size() < kMagic.size() + 8u) return "There is no state here.";
    std::memcpy(&sum, file.data() + file.size() - 4u, 4u);
    if (~crc(~0u, file.data(), file.size() - 4u) != sum) return "The state is damaged.";
    const double read_ms = ms_since(started);
    Reader in(std::span<const std::uint8_t>(file).first(file.size() - 4u));
    if (in.value<decltype(kMagic)>() != kMagic || in.value<std::uint32_t>() != kFormat)
        return "The state is from another version of the port.";
    (void)in.value<std::int64_t>();
    std::vector<std::uint32_t> picture(in.value<std::uint32_t>() & 0xFFFFFu);
    if (!take_blocks(in, reinterpret_cast<std::uint8_t *>(picture.data()), picture.size() * 4u)) return "The state is damaged.";
    std::vector<std::span<const std::uint8_t>> bytes;
    if (in.value<std::uint32_t>() != m.parts.size()) return "The state is from another version of the port.";
    for (const Part &part : m.parts) {
        const std::uint32_t name = in.value<std::uint32_t>(), layout = in.value<std::uint32_t>(), size = in.value<std::uint32_t>();
        const std::uint8_t *here = in.take(size);
        if (here == nullptr) return "The state is damaged.";
        if (name != crc(~0u, reinterpret_cast<const std::uint8_t *>(part.name), std::strlen(part.name)) || layout != part.layout)
            return "The state is from another version of the port.";
        bytes.emplace_back(here, size);
    }
    const std::vector<Region> all = regions(rt.memory());
    if (in.value<std::uint32_t>() != all.size()) return "The state is from another version of the port.";

    broken = true;  // from here until all of it is in
    for (const Region &region : all) {
        const std::uint32_t address = in.value<std::uint32_t>(), size = in.value<std::uint32_t>();
        if (address != region.address || size != region.size ||
            !take_blocks(in, rt.memory().raw_pointer(region.address, region.size), region.size))
            return "The state could not be loaded.";
    }
    bool read_back = true;
    kernel().set_state_context(&ctx);
    for (std::size_t i = 0; i < m.parts.size(); ++i) {
        Archive archive(bytes[i]);
        m.parts[i].run(archive);
        if (!archive.ok()) {
            ::portablekit::log_printf("[state] the part \"%s\" did not read back\n", m.parts[i].name);
            read_back = false;
        }
    }
    kernel().set_state_context(nullptr);
    if (!read_back) return "The state could not be loaded.";
    broken = false;
    m.just_loaded = true;
    revalidate_overlays(rt);
    forget_unmatched_overlays();
    ::portablekit::log_printf("[state] loaded from %s in %.0f ms (%.0f reading %llu KiB)\n", path.c_str(), ms_since(started), read_ms,
                              static_cast<unsigned long long>(file.size() >> 10u));
    return {};
}

bool at_frame(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    Module &m = module();
    // The picture on the screen is the game's again two frames after the menu closed.
    if (++m.waited < 3) return false;
    settle();
    if (const std::string why = busy(); !why.empty()) {
        if (m.waited < 90) return false;
        ::portablekit::log_printf("[state] given up: %s\n", why.c_str());
        m.action = Action::None;
        if (m.screen.failed) m.screen.failed(why);
        return false;
    }
    const Action action = std::exchange(m.action, Action::None);
    std::string failed;
    bool broken = false;
    try {
        if (action == Action::Save) {
            psprecomp::AllegrexContext after = ctx;
            failed = save(rt, after, path_of(m.slot));
        } else {
            if (m.screen.working) m.screen.working("Loading...");
            failed = load(rt, ctx, path_of(m.slot), broken);
        }
    } catch (const std::bad_alloc &) {
        kernel().set_state_context(nullptr);
        failed = "There is not enough memory for it.";
    }
    if (m.screen.working) m.screen.working("");
    if (!failed.empty()) {
        ::portablekit::log_printf("[state] failed: %s\n", failed.c_str());
        if (m.screen.failed) m.screen.failed(failed);
        if (broken) rt.stop("a state failed half way: " + failed);
        return broken;
    }
    return action == Action::Load;
}

#if !defined(__vita__)
void test_frame(psprecomp::Runtime &rt) {
    struct Step {
        unsigned from = 0u, to = 0u;
        std::string what;
    };
    static const std::vector<Step> steps = [] {
        std::vector<Step> read;
        if (const char *folder = env("STATES"); folder != nullptr) set_folder(folder);
        const char *text = env("STATE_TEST");
        while (text != nullptr && *text != '\0') {
            Step step;
            char *end = nullptr;
            step.from = step.to = static_cast<unsigned>(std::strtoul(text, &end, 10));
            if (*end == '-') step.to = static_cast<unsigned>(std::strtoul(end + 1, &end, 10));
            const char *comma = std::strchr(end, ',');
            step.what = comma != nullptr ? std::string(end + 1, static_cast<std::size_t>(comma - end - 1)) : std::string(end + 1);
            text = comma != nullptr ? comma + 1 : nullptr;
            read.push_back(step);
        }
        return read;
    }();
    static unsigned frame = 0u;
    ++frame;
    for (const Step &step : steps) {
        if (frame < step.from || frame > step.to) continue;
        if (step.what.starts_with("save")) ask(Action::Save, step.what.back() - '0');
        else if (step.what.starts_with("load")) ask(Action::Load, step.what.back() - '0');
        else if (step.what == "sum") {
            std::uint32_t sums[3]{};
            const std::vector<Region> all = regions(rt.memory());
            for (std::size_t i = 0; i < all.size(); ++i) {
                const std::uint8_t *data = rt.memory().raw_pointer(all[i].address, all[i].size);
                std::uint64_t h = 1u, v = 0u;
                for (std::size_t at = 0; at < all[i].size; at += 8u) {
                    std::memcpy(&v, data + at, 8u);
                    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
                    h ^= h >> 29u;
                }
                sums[i] = static_cast<std::uint32_t>(h >> 32u);
            }
            ::portablekit::log_printf("[state-test] frame %u clock %llu: %08X %08X %08X\n", frame,
                                      static_cast<unsigned long long>(kernel().now_us()), sums[0], sums[1], sums[2]);
        } else if (step.what.starts_with("dump")) {
            const std::string path = module().folder + "/" + step.what + ".ram";
            if (std::FILE *file = std::fopen(path.c_str(), "wb"); file != nullptr) {
                std::fwrite(rt.memory().raw_pointer(psprecomp::GuestMemory::kPhysicalBase, rt.memory().size()), 1u, rt.memory().size(), file);
                std::fclose(file);
            }
        }
    }
}
#endif

// ---- Packing ---------------------------------------------------------------------------------------------------------
//
// A block is runs of plain bytes and copies of what came before: a byte with both lengths (four bits each; 15 goes on in
// further bytes until one is not 255), the plain bytes, then two bytes for how far back the copy starts. Copies are at least
// four bytes. The last run has no copy after it.

namespace {
constexpr std::size_t kLeast = 4u;

inline std::uint32_t load4(const std::uint8_t *p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4u);
    return v;
}

std::uint8_t *put_length(std::uint8_t *to, std::size_t rest) {
    for (; rest >= 255u; rest -= 255u) *to++ = 255u;
    *to++ = static_cast<std::uint8_t>(rest);
    return to;
}
} // namespace

std::size_t pack(const std::uint8_t *from, std::size_t size, std::uint8_t *to, std::size_t room) {
    static std::array<std::uint16_t, 4096> seen;  // where each hash was last, from the block's start
    seen.fill(0u);
    std::size_t at = 0u, plain = 0u;
    std::uint8_t *out = to;
    const auto emit = [&](std::size_t length, std::size_t distance) {
        const std::size_t run = at - plain, copy = length != 0u ? length - kLeast : 0u;
        if (static_cast<std::size_t>(out - to) + run + run / 255u + copy / 255u + 8u > room) return false;
        *out++ = static_cast<std::uint8_t>(std::min<std::size_t>(run, 15u) << 4u | std::min<std::size_t>(copy, 15u));
        if (run >= 15u) out = put_length(out, run - 15u);
        std::memcpy(out, from + plain, run);
        out += run;
        if (length == 0u) return true;
        *out++ = static_cast<std::uint8_t>(distance);
        *out++ = static_cast<std::uint8_t>(distance >> 8u);
        if (copy >= 15u) out = put_length(out, copy - 15u);
        return true;
    };
    std::size_t misses = 0u;
    while (at + 12u <= size) {
        const std::uint32_t word = load4(from + at);
        std::uint16_t &slot = seen[(word * 2654435761u) >> 20u];
        const std::size_t before = slot;
        slot = static_cast<std::uint16_t>(at);
        if (before >= at || load4(from + before) != word) {
            at += 1u + (misses++ >> 5u);  // faster through what does not repeat
            continue;
        }
        misses = 0u;
        std::size_t length = kLeast;
        while (at + length < size && from[before + length] == from[at + length]) ++length;
        if (!emit(length, at - before)) return 0u;
        at += length;
        plain = at;
    }
    at = size;
    if (!emit(0u, 0u)) return 0u;
    return static_cast<std::size_t>(out - to);
}

bool unpack(const std::uint8_t *from, std::size_t packed, std::uint8_t *to, std::size_t size) {
    const std::uint8_t *const end = from + packed;
    std::size_t at = 0u;
    const auto longer = [&](std::size_t &length) {
        for (std::uint8_t more = 255u; more == 255u;) {
            if (from == end) return false;
            more = *from++;
            length += more;
        }
        return true;
    };
    while (from != end) {
        const std::uint8_t lengths = *from++;
        std::size_t run = lengths >> 4u;
        if (run == 15u && !longer(run)) return false;
        if (run > static_cast<std::size_t>(end - from) || run > size - at) return false;
        std::memcpy(to + at, from, run);
        from += run;
        at += run;
        if (from == end) break;
        if (end - from < 2) return false;
        const std::size_t distance = from[0] | static_cast<std::size_t>(from[1]) << 8u;
        from += 2;
        std::size_t length = lengths & 15u;
        if (length == 15u && !longer(length)) return false;
        length += kLeast;
        if (distance == 0u || distance > at || length > size - at) return false;
        if (distance >= length) std::memcpy(to + at, to + at - distance, length);
        else for (std::size_t i = 0; i < length; ++i) to[at + i] = to[at - distance + i];
        at += length;
    }
    return at == size;
}

} // namespace portablekit::save_state
