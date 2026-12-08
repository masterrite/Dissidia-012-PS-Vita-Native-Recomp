#include "iso_image.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <iostream>
#include <mutex>
#include <cstring>
#if defined(__vita__)
#include <psp2/io/fcntl.h>
#endif

#include <unistd.h>

namespace portablekit {
namespace {

// The machine's memory in bytes, 0 when unknown.
std::uint64_t physical_memory() {
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page = sysconf(_SC_PAGESIZE);
    return pages > 0 && page > 0 ? static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(page) : 0u;
}

std::uint32_t read_le32(const std::vector<std::uint8_t> &data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) | (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16u) | (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

} // namespace

IsoImage::IsoImage(const std::filesystem::path &path) : path_(path), file_(path, std::ios::binary) {
    if (!file_) throw psprecomp::Error("Cannot open disc image: " + path.string());
#if defined(__vita__)
    vita_file_ = sceIoOpen(path.string().c_str(), SCE_O_RDONLY, 0);
#endif
    size_bytes_ = std::filesystem::file_size(path);
    std::vector<std::uint8_t> primary(kSectorSize);
    if (read(16u * kSectorSize, primary) != primary.size() || primary[1] != 'C' || primary[2] != 'D' ||
        primary[3] != '0' || primary[4] != '0' || primary[5] != '1')
        throw psprecomp::Error("Not an ISO9660 image: " + path.string());
    const std::uint32_t root_lba = read_le32(primary, 156u + 2u);
    const std::uint32_t root_size = read_le32(primary, 156u + 10u);
    entries_[""] = Entry{root_lba, root_size, true};
    scan_directory(root_lba, root_size, "", 0);
}

IsoImage::~IsoImage() {
    stop_ = true;
    if (reader_.joinable()) reader_.join();
#if defined(__vita__)
    for (int i = 1; i < 6; ++i)
        if (vita_pool_[i].fd >= 0) sceIoClose(vita_pool_[i].fd);
    if (vita_file_ >= 0) sceIoClose(vita_file_);
#endif
}

void IsoImage::read_through_in_background() {
#if defined(__vita__)
    // Reading the image through only warms a PC's file cache; the Vita has
    // no such cache to fill and far less memory than the image.
    return;
#endif
    if (reader_.joinable() || size_bytes_ == 0u) return;
    const std::uint64_t memory = physical_memory();
    if (memory != 0u && size_bytes_ > memory / 2u) {
        std::cout << "[io] the disc image (" << (size_bytes_ >> 20u) << " MiB) is not read through: more than half "
                  << "of this machine's memory\n";
        return;
    }
    std::cout << "[io] reading the disc image through in the background (" << (size_bytes_ >> 20u)
              << " MiB), so that later reads come from memory\n";
    reader_ = std::thread([this] {
        const auto started = std::chrono::steady_clock::now();
        std::ifstream in(path_, std::ios::binary);
        std::vector<char> chunk(1u << 20u);
        std::uint64_t done = 0u;
        while (in && !stop_ && done < size_bytes_) {
            in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            if (in.gcount() <= 0) break;
            done += static_cast<std::uint64_t>(in.gcount());
        }
        if (stop_) return;
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        std::cout << "[io] disc image read through: " << (done >> 20u) << " MiB in " << seconds << " s\n"
                  << std::flush;
    });
}

std::string IsoImage::normalize(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    std::string result;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '/' && (result.empty() || result.back() == '/')) continue;
        result.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(path[i]))));
    }
    while (!result.empty() && result.back() == '/') result.pop_back();
    return result;
}

void IsoImage::scan_directory(std::uint32_t lba, std::uint32_t size, const std::string &prefix, int depth) {
    if (depth > 16) return;
    std::vector<std::uint8_t> data(size);
    if (read(static_cast<std::uint64_t>(lba) * kSectorSize, data) != data.size()) return;
    std::size_t offset = 0u;
    while (offset < data.size()) {
        const std::uint8_t length = data[offset];
        if (length == 0u) {
            offset = (offset / kSectorSize + 1u) * kSectorSize;
            continue;
        }
        if (offset + length > data.size() || length < 34u) break;
        const std::uint8_t name_length = data[offset + 32u];
        const std::uint32_t entry_lba = read_le32(data, offset + 2u);
        const std::uint32_t entry_size = read_le32(data, offset + 10u);
        const bool directory = (data[offset + 25u] & 2u) != 0u;
        std::string name(reinterpret_cast<const char *>(data.data() + offset + 33u), name_length);
        offset += length;
        if (name_length == 1u && (name[0] == '\0' || name[0] == '\1')) continue;
        if (const auto version = name.find(';'); version != std::string::npos) name.resize(version);
        const std::string full = normalize(prefix.empty() ? name : prefix + "/" + name);
        entries_[full] = Entry{entry_lba, entry_size, directory, name};
        if (directory) scan_directory(entry_lba, entry_size, full, depth + 1);
    }
}

std::optional<IsoImage::Entry> IsoImage::find(std::string path) const {
    const auto found = entries_.find(normalize(std::move(path)));
    if (found == entries_.end()) return std::nullopt;
    return found->second;
}

namespace {
IsoImage::ReadStats g_read_stats;
// Reads come from the game's thread and the Vita's disc reader; the stats are
// taken from another. One lock for all of them.
std::mutex g_read_stats_lock;
}

IsoImage::ReadStats IsoImage::take_read_stats() {
    std::lock_guard guard(g_read_stats_lock);
    const ReadStats taken = g_read_stats;
    g_read_stats = ReadStats{};
    return taken;
}

std::size_t IsoImage::read(std::uint64_t offset, std::span<std::uint8_t> output) {
    if (offset >= size_bytes_) return 0u;
    const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(output.size(), size_bytes_ - offset));
    const auto start = std::chrono::steady_clock::now();
    std::size_t got = 0u;
#if defined(__vita__)
    if (vita_file_ >= 0) {
        // The memory card's file system finds a place in a file by walking
        // the file's chain of clusters, from where the descriptor is when the
        // place is ahead of it and from the file's start otherwise: a read far
        // into the image through one descriptor cost some 200 ms before its
        // first byte (3 MB of battle data took 4.5 s). So several descriptors
        // stay open, each where its last read ended, and a read takes the one
        // that is nearest before its place: reading on through a file, as the
        // game does, then walks nothing at all.
        using Handle = VitaHandle;
        std::mutex &pool_lock = vita_pool_lock_;
        auto &pool = vita_pool_;
        std::uint64_t &tick = vita_tick_;
        // 8 MiB of the port's heap at most (32 MiB, in pieces freed and taken on
        // every load, helped fill and break up the heap).
        constexpr std::size_t kCacheMin = 256u << 10u, kCacheMax = 2u << 20u, kCacheBudget = 8u << 20u;
        const bool cacheable = count >= kCacheMin && count <= kCacheMax;
        if (cacheable) {
            std::lock_guard guard(pool_lock);
            for (VitaCached &c : vita_cache_) {
                if (c.offset != offset || c.data.size() != count) continue;
                c.used = ++tick;
                std::memcpy(output.data(), c.data.data(), count);
                return count;
            }
        }
        Handle *handle = nullptr;
        {
            std::unique_lock guard(pool_lock);
            if (pool[0].fd < 0) {
                pool[0].fd = vita_file_;
                for (int i = 1; i < 6; ++i) pool[i].fd = sceIoOpen(path_.string().c_str(), SCE_O_RDONLY, 0);
            }
            // pool[0] is always open here, so a free descriptor comes: wait
            // for it rather than answer 0 bytes (which the game takes for a
            // failed read) when the extra descriptors could not be opened and
            // the other reader has the one there is.
            for (;;) {
                Handle *oldest = nullptr;
                for (Handle &h : pool) {
                    if (h.fd < 0 || h.busy) continue;
                    if (h.position <= offset && (handle == nullptr || h.position > handle->position)) handle = &h;
                    if (oldest == nullptr || h.used < oldest->used) oldest = &h;
                }
                // Nearest before the place; with none before it, the one unused longest.
                if (handle == nullptr) handle = oldest;
                if (handle != nullptr) break;
                vita_pool_free_.wait(guard);
            }
            handle->busy = true;
            handle->used = ++tick;
        }
        if (handle != nullptr) {
            // One read on the card at a time: the game thread's reads and the
            // fourth core's async reads overlapping on different descriptors
            // brought loading down to about 1 MB/s. The lock is taken for each
            // 1 MiB piece, not for the whole read: held across a whole large
            // read on the disc reader, it stopped the game thread's next small
            // read (and so every guest thread) for as long as the large one
            // took. Each descriptor keeps its own place, so a small read
            // between two pieces costs this read no seek.
            const auto seek_start = std::chrono::steady_clock::now();
            const std::uint64_t from = handle->position;
            bool placed = true;
            if (handle->position != offset) {
                std::lock_guard one_at_a_time(vita_read_lock_);
                placed = sceIoLseek(handle->fd, static_cast<SceOff>(offset), SCE_SEEK_SET) >= 0;
            }
            // In pieces of at most 1 MiB, straight into the game's buffer.
            while (placed && got < count) {
                const std::size_t piece = std::min<std::size_t>(count - got, 1u << 20u);
                int n;
                {
                    std::lock_guard one_at_a_time(vita_read_lock_);
                    n = sceIoRead(handle->fd, output.data() + got, static_cast<SceSize>(piece));
                }
                if (n <= 0) break;
                got += static_cast<std::size_t>(n);
            }
            const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - seek_start).count();
            if (ms > 150.0) {
                static int reported = 0;
                if (reported++ < 40)
                    std::cout << "[io] slow disc read: " << (count >> 10u) << " KiB at " << (offset >> 20u) << " MiB took "
                              << static_cast<int>(ms) << " ms (descriptor was at " << (from >> 20u) << " MiB)" << std::endl;
            }
            std::lock_guard guard(pool_lock);
            // A failed seek leaves the descriptor somewhere unknown: the next
            // read through it seeks.
            handle->position = placed ? offset + got : ~std::uint64_t{0};
            handle->busy = false;
            vita_pool_free_.notify_one();
            if (cacheable && got == count) {
                while (!vita_cache_.empty() && vita_cache_bytes_ + count > kCacheBudget) {
                    auto oldest = std::min_element(vita_cache_.begin(), vita_cache_.end(),
                                                   [](const VitaCached &a, const VitaCached &b) { return a.used < b.used; });
                    vita_cache_bytes_ -= oldest->data.size();
                    vita_cache_.erase(oldest);
                }
                VitaCached entry;
                entry.offset = offset;
                entry.used = ++tick;
                entry.data.assign(output.data(), output.data() + count);
                vita_cache_bytes_ += count;
                vita_cache_.push_back(std::move(entry));
            }
        }
    } else
#endif
    {
        file_.clear();
        file_.seekg(static_cast<std::streamoff>(offset));
        file_.read(reinterpret_cast<char *>(output.data()), static_cast<std::streamsize>(count));
        got = static_cast<std::size_t>(file_.gcount());
    }
    std::lock_guard stats_guard(g_read_stats_lock);
    ++g_read_stats.reads;
    g_read_stats.bytes += count;
    g_read_stats.microseconds += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
    return got;
}

std::vector<std::string> IsoImage::list(std::string directory) const {
    const std::string prefix = normalize(std::move(directory));
    std::vector<std::string> names;
    for (const auto &[path, entry] : entries_) {
        if (path.empty() || path.size() <= prefix.size()) continue;
        if (!prefix.empty() && (path.compare(0, prefix.size(), prefix) != 0 || path[prefix.size()] != '/')) continue;
        const std::string rest = prefix.empty() ? path : path.substr(prefix.size() + 1u);
        if (rest.find('/') == std::string::npos) names.push_back(entry.name.empty() ? rest : entry.name);
    }
    return names;
}

} // namespace portablekit
