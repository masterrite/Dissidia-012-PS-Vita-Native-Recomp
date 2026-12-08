#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <fstream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace portablekit {

// Read-only ISO9660 view of a PSP UMD image. Paths are case-insensitive and
// use '/' separators relative to the image root (e.g. "PSP_GAME/USRDIR/DATA.BIN").
// Listings keep each name as the disc spells it: a game may hash the names
// it reads from a directory (God of War does) and look them up by its own
// mixed-case paths.
class IsoImage {
public:
    static constexpr std::uint32_t kSectorSize = 2048u;

    struct Entry {
        std::uint32_t lba{};
        std::uint32_t size{};
        bool directory{};
        std::string name;  // the last component, as on the disc
    };

    explicit IsoImage(const std::filesystem::path &path);
    ~IsoImage();
    IsoImage(const IsoImage &) = delete;
    IsoImage &operator=(const IsoImage &) = delete;

    [[nodiscard]] std::optional<Entry> find(std::string path) const;
    [[nodiscard]] std::uint64_t size_bytes() const noexcept { return size_bytes_; }
    // Reads up to output.size() bytes at an absolute image offset.
    std::size_t read(std::uint64_t offset, std::span<std::uint8_t> output);
    // Reads, bytes and microseconds spent in read() since the last call.
    struct ReadStats {
        std::uint64_t reads{}, bytes{}, microseconds{};
    };
    static ReadStats take_read_stats();
    [[nodiscard]] std::vector<std::string> list(std::string directory) const;

    // Reads the whole image once on a thread of its own, at the system's
    // background I/O priority where there is one (Windows), and throws the
    // bytes away: what it leaves is the image in the system's file cache, so
    // that the game's own reads later come from memory and not from a cold
    // drive. A game reads synchronously from its main loop at times (the
    // first block of a battle's music as the battle starts); from a hard
    // drive with a cold cache such a read stalls a frame. Not started for an
    // image larger than half the machine's memory, which the cache could not
    // keep. Stopped when the image is closed.
    void read_through_in_background();

private:
    void scan_directory(std::uint32_t lba, std::uint32_t size, const std::string &prefix, int depth);
    [[nodiscard]] static std::string normalize(std::string path);

    std::filesystem::path path_;
    std::ifstream file_;
#if defined(__vita__)
    int vita_file_{-1};  // the same file, read directly: no stream buffer in between
    // More descriptors on the file, each left where its last read ended (read()).
    struct VitaHandle {
        int fd{-1};
        std::uint64_t position{};
        std::uint64_t used{};
        bool busy{};
    };
    // Whole large reads kept in memory: the game reads the same files again
    // and again (the menu's and the battle's code at every switch), and the
    // card gives some 8 MB a second.
    struct VitaCached {
        std::uint64_t offset{};
        std::uint64_t used{};
        std::vector<std::uint8_t> data;
    };
    std::vector<VitaCached> vita_cache_;
    std::size_t vita_cache_bytes_{};
    VitaHandle vita_pool_[6]{};
    std::uint64_t vita_tick_{};
    std::mutex vita_pool_lock_;
    std::condition_variable vita_pool_free_;  // a descriptor stopped being busy
    std::mutex vita_read_lock_;  // held across one seek, and across each 1 MiB piece of a read
#endif
    std::uint64_t size_bytes_{};
    std::map<std::string, Entry> entries_;
    std::thread reader_;
    std::atomic<bool> stop_{false};
};

} // namespace portablekit
