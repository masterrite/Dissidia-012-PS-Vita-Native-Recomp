// AvcDecoder on the PS Vita's hardware H.264 decoder (sceAvcdec, SceVideodec).
// Included by avc_decoder.cpp inside namespace portablekit::movie. Written from
// the VitaSDK header (psp2/videodec.h) and the H.264 specification.
//
// What the hardware needs, and how it is met here:
// - The library is set up once for the largest picture any decoder will
//   decode (sceVideodecInitLibrary); a decoder is then made for one stream
//   size. Both sizes come from the stream's SPS (avc_sps.hpp), read from the
//   first access unit, so nothing is set up before a movie plays.
// - The decoder's frame memory, the stream bytes it reads and the picture it
//   writes must be physically contiguous: one memory block for the frames,
//   one for the stream bytes and the picture, both uncached (the CPU only
//   copies into and out of them).
// - One stream at a time (numOfStreams must be 1). A second decoder that
//   tries to start while another holds the hardware gets no pictures and says
//   so in the log.
//
// Environment switches (with the game's prefix, as every other switch):
//   AVCDEC_OFF          no hardware decoding: movies are skipped, as before
//   AVCDEC_SWAP_CHROMA  Cb and Cr the other way round, if colours come out wrong
//   AVCDEC_TRACE        one log line per decoded picture
//   AVCDEC_CPU_CSC      RGBA asked for: planes from the decoder, converted by
//                       the caller on the CPU as before (if the hardware's
//                       colours are off)
//   AVCDEC_SWAP_RB      RGBA from the decoder with red and blue the other way

namespace vita_avc {

constexpr std::uint32_t align_up(std::uint32_t value, std::uint32_t to) { return (value + to - 1u) & ~(to - 1u); }

bool avcdec_trace() {
    static const bool on = portablekit::env("AVCDEC_TRACE") != nullptr;
    return on;
}

void avcdec_log(const std::string &line) {
    static unsigned said = 0u;
    if (said++ < 40u) std::cout << "[avcdec] " << line << std::endl;
}

std::string hex_code(int code) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", static_cast<unsigned>(code));
    return text;
}

// A physically contiguous, uncached block of the program's memory.
struct PhysBlock {
    SceUID id{-1};
    std::uint8_t *base{};
    std::size_t size{};

    bool reserve(const char *name, std::size_t bytes) {
        if (id >= 0 && size >= bytes) return true;
        release();
        // Physically contiguous blocks are given in whole megabytes.
        const std::size_t rounded = (bytes + 0xFFFFFu) & ~std::size_t{0xFFFFFu};
        const SceUID block = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW,
                                                    static_cast<SceSize>(rounded), nullptr);
        if (block < 0) {
            avcdec_log(std::string("cannot get ") + std::to_string(rounded >> 10) + " KiB of contiguous memory for " +
                       name + " (" + hex_code(block) + ")");
            return false;
        }
        void *address = nullptr;
        if (sceKernelGetMemBlockBase(block, &address) < 0 || address == nullptr) {
            sceKernelFreeMemBlock(block);
            return false;
        }
        id = block;
        base = static_cast<std::uint8_t *>(address);
        size = rounded;
        return true;
    }
    void release() {
        if (id >= 0) sceKernelFreeMemBlock(id);
        id = -1;
        base = nullptr;
        size = 0u;
    }
};

// sceVideodecInitLibrary is once per process, for a largest size; it is
// set up again (larger) only while no decoder is alive, and let go when the
// last one goes.
struct VideodecLibrary {
    bool ready{};
    std::uint32_t width{}, height{}, refs{};
    unsigned users{};

    bool acquire(std::uint32_t w, std::uint32_t h, std::uint32_t r) {
        if (ready && (w > width || h > height || r > refs)) {
            if (users != 0u) {
                avcdec_log("a " + std::to_string(w) + "x" + std::to_string(h) +
                           " stream while a smaller one holds the decoder: no pictures for it");
                return false;
            }
            sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
            ready = false;
        }
        if (!ready) {
            SceVideodecQueryInitInfoHwAvcdec init{};
            init.size = sizeof init;
            init.horizontal = w;
            init.vertical = h;
            init.numOfRefFrames = r;
            init.numOfStreams = 1u;
            const int result = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
            if (result < 0) {
                avcdec_log("sceVideodecInitLibrary(" + std::to_string(w) + "x" + std::to_string(h) + ", " +
                           std::to_string(r) + " refs) failed: " + hex_code(result));
                return false;
            }
            ready = true;
            width = w;
            height = h;
            refs = r;
        }
        ++users;
        return true;
    }
    void release() {
        if (users == 0u) return;
        if (--users == 0u && ready) {
            sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
            ready = false;
        }
    }
};

VideodecLibrary &videodec_library() {
    static VideodecLibrary library;
    return library;
}

} // namespace vita_avc

using namespace vita_avc;

struct AvcDecoder::Impl {
    bool opened{};
    bool draining{};
    bool live{};  // a hardware decoder exists
    SceAvcdecCtrl control{};
    std::optional<SpsInfo> sps;  // the stream's, kept across reset() for the next start
    std::uint32_t coded_width{}, coded_height{}, refs{};
    PhysBlock frames;  // the decoder's own frame memory
    PhysBlock io;      // stream bytes, then the picture
    std::size_t es_capacity{};
    std::uint32_t timestamp{};
    std::uint32_t failures{};
    bool want_rgba{};
    std::uint32_t drained{};  // pictures given up since the stream ended

    ~Impl() { close(); }

    void stop_decoder() {
        if (!live) return;
        sceAvcdecDeleteDecoder(&control);
        control = SceAvcdecCtrl{};
        live = false;
        videodec_library().release();
    }

    void close() {
        stop_decoder();
        frames.release();
        io.release();
        es_capacity = 0u;
        sps.reset();
        opened = false;
        draining = false;
        drained = 0u;
    }

    // Room for either kind of picture: planes, or RGBA (the larger).
    std::size_t picture_bytes() const {
        const std::size_t pitch = coded_width;
        return std::max(pitch * coded_height + 2u * (pitch / 2u) * (coded_height / 2u), pitch * coded_height * 4u);
    }

    // The stream bytes go at the start of `io`, the picture after them.
    bool make_room(std::size_t unit_bytes) {
        const std::size_t es = std::max<std::size_t>(256u << 10u, align_up(static_cast<std::uint32_t>(unit_bytes), 4096u));
        if (io.id >= 0 && es <= es_capacity && es_capacity + picture_bytes() <= io.size) return true;
        if (!io.reserve("avcdec io", es + picture_bytes())) return false;
        // Whatever the block's whole-megabyte size leaves over goes to the
        // stream bytes, so that larger units fit without a new block.
        es_capacity = io.size - align_up(static_cast<std::uint32_t>(picture_bytes()), 4096u);
        return true;
    }

    bool start_decoder() {
        if (live) return true;
        if (!sps) return false;
        coded_width = align_up(sps->width, 16u);
        coded_height = align_up(sps->height, 16u);
        refs = std::clamp<std::uint32_t>(sps->ref_frames + 1u, 2u, 16u);
        if (!videodec_library().acquire(coded_width, coded_height, refs)) return false;
        SceAvcdecQueryDecoderInfo query{};
        query.horizontal = coded_width;
        query.vertical = coded_height;
        query.numOfRefFrames = refs;
        SceAvcdecDecoderInfo memory{};
        int result = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &query, &memory);
        if (result < 0 || memory.frameMemSize == 0u || !frames.reserve("avcdec frames", memory.frameMemSize)) {
            if (result < 0) avcdec_log("sceAvcdecQueryDecoderMemSize failed: " + hex_code(result));
            videodec_library().release();
            return false;
        }
        control = SceAvcdecCtrl{};
        control.frameBuf.pBuf = frames.base;
        control.frameBuf.size = static_cast<std::uint32_t>(frames.size);
        result = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &control, &query);
        if (result < 0) {
            avcdec_log("sceAvcdecCreateDecoder failed: " + hex_code(result));
            control = SceAvcdecCtrl{};
            videodec_library().release();
            return false;
        }
        live = true;
        avcdec_log("decoder for " + std::to_string(sps->width) + "x" + std::to_string(sps->height) + " (" +
                   std::to_string(refs) + " reference frames, " + std::to_string(frames.size >> 10) +
                   " KiB of frame memory)");
        return true;
    }

    // Copies the hardware's picture into `picture`, cropped to what the SPS
    // shows, as tightly packed planes.
    void take(const SceAvcdecPicture &decoded, Picture &picture) {
        const SceAvcdecFrame &frame = decoded.frame;
        if (frame.pixelType == SCE_AVCDEC_PIXELFORMAT_RGBA8888) {
            take_rgba(decoded, picture);
            return;
        }
        picture.rgba.clear();
        const std::uint32_t pitch = frame.framePitch != 0u ? frame.framePitch : coded_width;
        const std::uint32_t rows = frame.frameHeight != 0u ? frame.frameHeight : coded_height;
        const std::uint32_t left = std::min(sps->crop_left, sps->width), top = std::min(sps->crop_top, sps->height);
        const std::uint32_t visible_w = sps->width - left - std::min(sps->crop_right, sps->width - left);
        const std::uint32_t visible_h = sps->height - top - std::min(sps->crop_bottom, sps->height - top);
        picture.width = std::min(visible_w, pitch);
        picture.height = std::min(visible_h, rows);
        picture.full_range = sps->full_range || decoded.info.videoFullRangeFlag != 0u;
        const auto *luma = static_cast<const std::uint8_t *>(frame.pPicture[0]);
        const auto *chroma = frame.pPicture[1] != nullptr ? static_cast<const std::uint8_t *>(frame.pPicture[1])
                                                          : luma + static_cast<std::size_t>(pitch) * rows;
        const std::uint32_t chroma_pitch = pitch / 2u;
        const std::uint8_t *cb = chroma;
        const std::uint8_t *cr = chroma + static_cast<std::size_t>(chroma_pitch) * (rows / 2u);
        static const bool swap = portablekit::env("AVCDEC_SWAP_CHROMA") != nullptr;
        if (swap) std::swap(cb, cr);
        const auto copy_plane = [](const std::uint8_t *from, std::uint32_t from_pitch, std::uint32_t x, std::uint32_t y,
                                   std::uint32_t w, std::uint32_t h, std::vector<std::uint8_t> &out) {
            out.resize(static_cast<std::size_t>(w) * h);
            for (std::uint32_t row = 0; row < h; ++row)
                std::memcpy(out.data() + static_cast<std::size_t>(row) * w,
                            from + static_cast<std::size_t>(y + row) * from_pitch + x, w);
        };
        const std::uint32_t chroma_w = (picture.width + 1u) / 2u, chroma_h = (picture.height + 1u) / 2u;
        copy_plane(luma, pitch, left, top, picture.width, picture.height, picture.y);
        copy_plane(cb, chroma_pitch, left / 2u, top / 2u, chroma_w, chroma_h, picture.cb);
        copy_plane(cr, chroma_pitch, left / 2u, top / 2u, chroma_w, chroma_h, picture.cr);
        if (avcdec_trace())
            std::cout << "[avcdec] picture " << picture.width << "x" << picture.height << " pitch " << pitch
                      << " type " << frame.pixelType << (picture.full_range ? " full range" : "") << std::endl;
    }

    // The hardware's RGBA picture, cropped as the SPS says: one copy a row
    // out of the (uncached) output memory, nothing done a texel.
    void take_rgba(const SceAvcdecPicture &decoded, Picture &picture) {
        const SceAvcdecFrame &frame = decoded.frame;
        const std::uint32_t pitch = frame.framePitch != 0u ? frame.framePitch : coded_width;
        const std::uint32_t rows = frame.frameHeight != 0u ? frame.frameHeight : coded_height;
        const std::uint32_t left = std::min(sps->crop_left, sps->width), top = std::min(sps->crop_top, sps->height);
        const std::uint32_t visible_w = sps->width - left - std::min(sps->crop_right, sps->width - left);
        const std::uint32_t visible_h = sps->height - top - std::min(sps->crop_bottom, sps->height - top);
        picture.width = std::min(visible_w, pitch > left ? pitch - left : 0u);
        picture.height = std::min(visible_h, rows > top ? rows - top : 0u);
        picture.full_range = true;  // (the hardware has expanded it)
        picture.y.clear();
        picture.cb.clear();
        picture.cr.clear();
        picture.rgba.resize(static_cast<std::size_t>(picture.width) * picture.height);
        const auto *from = static_cast<const std::uint32_t *>(frame.pPicture[0]);
        for (std::uint32_t row = 0; row < picture.height; ++row)
            std::memcpy(picture.rgba.data() + static_cast<std::size_t>(row) * picture.width,
                        from + static_cast<std::size_t>(top + row) * pitch + left,
                        static_cast<std::size_t>(picture.width) * 4u);
        static const bool swap = portablekit::env("AVCDEC_SWAP_RB") != nullptr;
        if (swap)
            for (std::uint32_t &texel : picture.rgba)
                texel = (texel & 0xFF00FF00u) | ((texel & 0xFFu) << 16u) | ((texel >> 16u) & 0xFFu);
        if (avcdec_trace())
            std::cout << "[avcdec] RGBA picture " << picture.width << "x" << picture.height << " pitch " << pitch
                      << std::endl;
    }

    // Hands one unit to the hardware; true with a picture in `picture`.
    bool run(std::span<const std::uint8_t> unit, Picture &picture) {
        if (!make_room(unit.size())) return false;
        std::memcpy(io.base, unit.data(), unit.size());
        std::uint8_t *const out = io.base + es_capacity;

        SceAvcdecAu au{};
        au.pts.upper = 0u;
        au.pts.lower = timestamp;
        au.dts = au.pts;
        ++timestamp;
        au.es.pBuf = io.base;
        au.es.size = static_cast<std::uint32_t>(unit.size());

        static const bool cpu_csc = portablekit::env("AVCDEC_CPU_CSC") != nullptr;
        const bool rgba = want_rgba && !cpu_csc;
        SceAvcdecPicture decoded{};
        decoded.size = sizeof decoded;
        decoded.frame.pixelType = rgba ? SCE_AVCDEC_PIXELFORMAT_RGBA8888 : SCE_AVCDEC_PIXELFORMAT_YUV420_RASTER;
        decoded.frame.framePitch = coded_width;
        decoded.frame.frameWidth = coded_width;
        decoded.frame.frameHeight = coded_height;
        decoded.frame.pPicture[0] = out;
        decoded.frame.pPicture[1] = rgba ? nullptr : out + static_cast<std::size_t>(coded_width) * coded_height;
        if (rgba) {
            decoded.frame.opt.rgba.alpha = 0xFFu;
            decoded.frame.opt.rgba.cscCoefficient = 0u;
        }
        SceAvcdecPicture *slots[1] = {&decoded};
        SceAvcdecArrayPicture array{};
        array.numOfElm = 1u;
        array.pPicture = slots;

        const int result = sceAvcdecDecode(&control, &au, &array);
        if (result < 0) {
            if (failures++ < 8u) avcdec_log("sceAvcdecDecode failed: " + hex_code(result));
            return false;
        }
        if (array.numOfOutput == 0u) return false;
        take(decoded, picture);
        return true;
    }
};

AvcDecoder::AvcDecoder() : impl_(std::make_unique<Impl>()) {}
AvcDecoder::~AvcDecoder() = default;

bool AvcDecoder::available() noexcept {
    static const bool off = portablekit::env("AVCDEC_OFF") != nullptr;
    return !off;
}

bool AvcDecoder::open() {
    impl_->close();
    impl_->opened = available();
    return impl_->opened;
}

void AvcDecoder::close() { impl_->close(); }
void AvcDecoder::set_output_rgba(bool on) { impl_->want_rgba = on; }
bool AvcDecoder::is_open() const noexcept { return impl_->opened; }

bool AvcDecoder::decode(std::span<const std::uint8_t> unit, Picture &picture) {
    Impl &impl = *impl_;
    if (!impl.opened || unit.empty() || impl.draining) return false;
    // A new SPS of another size: a decoder for that size.
    if (const std::optional<SpsInfo> sps = find_sps(unit)) {
        if (impl.sps && impl.live && (sps->width != impl.sps->width || sps->height != impl.sps->height ||
                                      sps->ref_frames > impl.sps->ref_frames))
            impl.stop_decoder();
        impl.sps = sps;
    }
    if (!impl.start_decoder()) return false;
    return impl.run(unit, picture);
}

bool AvcDecoder::drain(Picture &picture) {
    Impl &impl = *impl_;
    if (!impl.opened || !impl.live) return false;
    impl.draining = true;
    // There is no flush call in the VitaSDK's videodec.h. An end-of-stream
    // NAL unit tells the decoder no more pictures follow, which lets it give
    // up the ones it holds back for reordering, one per call. It holds no
    // more than its reference frames: past that, the stream is over, whatever
    // the hardware answers (a game asks until told there is nothing left).
    if (impl.drained > impl.refs + 1u) return false;
    static constexpr std::uint8_t kEndOfStream[] = {0x00u, 0x00u, 0x00u, 0x01u, 0x0Bu};
    if (!impl.run(kEndOfStream, picture)) return false;
    ++impl.drained;
    return true;
}

void AvcDecoder::reset() {
    Impl &impl = *impl_;
    // A seek: the decoder goes, its memory stays, and the next unit starts a
    // new one from the SPS already seen (the unit after a seek may not carry
    // one).
    impl.stop_decoder();
    impl.draining = false;
    impl.drained = 0u;
    impl.failures = 0u;
}
