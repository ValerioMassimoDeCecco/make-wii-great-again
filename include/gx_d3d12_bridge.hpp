#pragma once
// Raw Wii/GC GX FIFO -> D3D12 renderer bridge.
// Derived from GPL-3.0-or-later D3D12 renderer sources (commit d5b1cc6dd7b72499a075814f61c52c39cec92f74),
// GX stream/state/texture handling and texture cache snapshot. See LICENSE.
// Trimmed for Make Wii Great Again: live RawGxSink feeding gxr::D3D12Renderer instead of
// replaying captured DFF streams; synchronous texture cache, no replacements.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "gx_fifo.hpp"
#include "guest_mem_epoch.hpp"
#include "gx_d3d12_renderer.hpp"
#include "frame_pacing.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cstdio>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace WiiPort {

class GxD3d12Bridge final : public RawGxSink {
public:
    using LogFn = std::function<void(const std::string&)>;
    struct BridgeStats {
        uint64_t draws = 0, vertices = 0, skippedPrimitives = 0;
        uint64_t drawErrors = 0, copyErrors = 0, paletteErrors = 0;
        uint64_t packets = 0, presents = 0, rawPresents = 0, copies = 0;
        uint64_t textureDecodes = 0, textureEvictions = 0, textureHits = 0;
        size_t pendingDraws = 0;
    };

    GxD3d12Bridge(GXCommandProcessor& gx, gxr::D3D12Renderer& renderer, LogFn log = {})
        : gx_(gx), renderer_(renderer), log_(std::move(log)), tmem_(1024 * 1024) {
        bp_.fill(0);
        xf_.fill(0);
        bp_[0x00] = 0x11; // GENMODE: 1 texgen, 1 color channel
        bp_[0x40] = 0x17; // ZMODE
        bp_[0x41] = 0x4B8; // CMODE0
        bp_[0x43] = 1; // PECONTROL
        bp_[0x20] = (342u << 12) | 342u;
        bp_[0x21] = ((342u + 639u) << 12) | (342u + 479u);
        bp_[0x4F] = (255u << 8) | 0u; // copy clear color R/A
        bp_[0x50] = 0; // copy clear color G/B
        bp_[0x51] = 0xFFFFFF; // copy clear depth
        bp_[0x49] = 0; // copy source x/y
        bp_[0x4A] = (479u << 10) | 639u; // copy source w-1/h-1
        for (int reg = 0; reg < 256; ++reg) {
            if (reg == 0xFE || !gx_.rawBpWritten[reg]) continue;
            bp_[reg] = gx_.rawBp[reg];
        }
        for (uint32_t reg = 0xE0; reg <= 0xE7; ++reg) applyColorWrite(uint8_t(reg), bp_[reg]);
        if (gx_.rawBpWritten[0x65]) {
            try {
                loadPalette();
            } catch (const std::exception& e) {
                ++stats_.paletteErrors;
                logError(std::string("palette load error: ") + e.what());
            }
        }
        bpMask_ = 0xFFFFFF;

        std::copy(std::begin(gx_.xfMem), std::end(gx_.xfMem), xf_.begin());
        xf_[0x1009] = gx_.numColorChans;
        xf_[0x100A] = gx_.xfAmbColor[0];
        xf_[0x100B] = gx_.xfAmbColor[1];
        xf_[0x100C] = gx_.xfMatColor[0];
        xf_[0x100D] = gx_.xfMatColor[1];
        for (size_t i = 0; i < 4; ++i) xf_[0x100E + i] = gx_.xfColorChan[i];
        uint32_t posMtx = uint32_t(gx_.curPosMtxIdx) & 0x3F;
        for (size_t i = 0; i < 4; ++i) posMtx |= (uint32_t(gx_.curTexMtxIdx[i]) & 0x3F) << (6 + i * 6);
        uint32_t texMtx = 0;
        for (size_t i = 4; i < 8; ++i) texMtx |= (uint32_t(gx_.curTexMtxIdx[i]) & 0x3F) << ((i - 4) * 6);
        xf_[0x1018] = posMtx;
        xf_[0x1019] = texMtx;
        xf_[0x101A] = std::bit_cast<uint32_t>(gx_.vpHalfW);
        xf_[0x101B] = std::bit_cast<uint32_t>(gx_.vpHalfH);
        xf_[0x101C] = std::bit_cast<uint32_t>(gx_.vpZRange);
        xf_[0x101D] = std::bit_cast<uint32_t>(gx_.vpOffX);
        xf_[0x101E] = std::bit_cast<uint32_t>(gx_.vpOffY);
        xf_[0x101F] = std::bit_cast<uint32_t>(gx_.vpOffZ);
        for (size_t i = 0; i < 6; ++i) xf_[0x1020 + i] = std::bit_cast<uint32_t>(gx_.projParams[i]);
        xf_[0x1026] = gx_.projType;
        xf_[0x103F] = gx_.numTexGens;
        for (size_t i = 0; i < 8; ++i) xf_[0x1040 + i] = gx_.xfTexGen[i];
        for (size_t i = 0; i < 8; ++i) xf_[0x1050 + i] = 0;
    }

    ~GxD3d12Bridge() override {
        std::lock_guard lock(mutex_);
        if (gx_.GetRawSink() == this) gx_.SetRawSink(nullptr);
    }

    GxD3d12Bridge(const GxD3d12Bridge&) = delete;
    GxD3d12Bridge& operator=(const GxD3d12Bridge&) = delete;

    std::mutex& mutex() { return mutex_; }

    std::optional<gxr::RenderPixels> captureOutput() {
        std::lock_guard lock(mutex_);
        if (lastOutputSerial_ == 0 || !renderer_.initialized()) return std::nullopt;
        try {
            return renderer_.capture(lastOutputSerial_, false);
        } catch (const std::exception& e) {
            logError(std::string("capture error: ") + e.what());
            return std::nullopt;
        }
    }

    void resizeOutput(uint32_t width, uint32_t height) {
        std::lock_guard lock(mutex_);
        if (!renderer_.initialized()) return;
        if (!width || !height) return;
        if (width == renderer_.width() && height == renderer_.height()) return;
        try {
            renderer_.resize(width, height);
            lastOutputSerial_ = 0;
        } catch (const std::exception& e) {
            logError(std::string("resize error: ") + e.what());
        }
    }

    gxr::NativeStats rendererStats() {
        std::lock_guard lock(mutex_);
        return renderer_.stats();
    }

    BridgeStats stats() {
        std::lock_guard lock(mutex_);
        BridgeStats copy = stats_;
        copy.pendingDraws = pendingDraws_.size();
        return copy;
    }

    uint64_t lastOutputSerial() {
        std::lock_guard lock(mutex_);
        return lastOutputSerial_;
    }

    bool gxUsed() const { return gxUsed_.load(std::memory_order_relaxed); }

    // Giochi software (nessuna attivita' GX): presentano l'XFB YUYV direttamente.
    bool presentRawXfb(const uint8_t* xfb, uint32_t width, uint32_t height) {
        if (!xfb || width < 2 || height == 0 || width > 1024 || height > 1024) return false;
        if (gxUsed_.load(std::memory_order_relaxed)) return false;
        std::vector<uint32_t> converted(size_t(width) * height);
        if (WiiPort::ConvertXfbToRgba(xfb, width, height, converted.data(), width, false, true,
                                      WiiPort::XfbDeinterlace::Weave, true) != height)
            return false;
        gx::TexturePixels pixels;
        pixels.channels = gx::TextureChannels::rgba;
        pixels.levels.push_back({width, height, {}});
        auto& bytes = pixels.levels[0].rgba;
        bytes.resize(converted.size() * 4u);
        std::memcpy(bytes.data(), converted.data(), bytes.size());
        std::lock_guard lock(mutex_);
        if (gxUsed_.load(std::memory_order_relaxed) || !renderer_.initialized()) return false;
        const uint64_t serial = ++renderSerial_;
        try {
            bool ok = renderer_.present_rgba(pixels, serial);
            if (!ok) {
                renderer_.wait_for_pending(1000000000ull);
                ok = renderer_.present_rgba(pixels, serial);
            }
            if (!ok) throw std::runtime_error("renderer rejected raw frame " + std::to_string(serial));
        } catch (const std::exception& e) {
            logError(std::string("raw XFB present error: ") + e.what());
            return false;
        }
        lastOutputSerial_ = serial;
        ++stats_.rawPresents;
        pacer_.OnPresent();
        return true;
    }

    void OnRawBp(uint8_t reg, uint32_t val) override {
        std::lock_guard lock(mutex_);
        if (reg == 0x65) {
            // Rewriting the same TLUT source still reloads TMEM from possibly modified guest RAM.
            const uint32_t updated = (bp_[reg] & ~bpMask_) | (val & bpMask_);
            bpMask_ = 0xFFFFFF;
            if (updated != bp_[reg]) {
                bp_[reg] = updated;
                ++bpEpoch_;
                uniformDirty_ = true;
            }
            try {
                loadPalette();
            } catch (const std::exception& e) {
                ++stats_.paletteErrors;
                logError(std::string("palette load error: ") + e.what());
            }
            return;
        }
        if (reg == 0xFE) {
            bpMask_ = val & 0xFFFFFF;
            return;
        }
        const uint32_t updated = (bp_[reg] & ~bpMask_) | (val & bpMask_);
        bpMask_ = 0xFFFFFF;
        if (updated == bp_[reg]) return;
        bp_[reg] = updated;
        ++bpEpoch_;
        uniformDirty_ = true;
        if (reg >= 0xE0 && reg <= 0xE7) applyColorWrite(reg, updated);
    }

    void OnRawXf(uint16_t addr, uint32_t val) override {
        std::lock_guard lock(mutex_);
        if (addr < xf_.size()) xf_[addr] = val;
        if (addr < 0x100) {
            loaded_rows_.set(addr >> 2);
            transformsDirty_ = true;
            uniformDirty_ = true;
            textureBankDirty_ = true;
        } else if (addr >= 0x400 && addr < 0x4C0) {
            loaded_normal_rows_.set((addr - 0x400) / 3);
            transformsDirty_ = true;
        } else if (addr == 0x1018 || addr == 0x1019) {
            transformsDirty_ = true;
            uniformDirty_ = true;
        } else if (addr >= 0x101A && addr <= 0x101F) {
            ++viewEpoch_;
        } else if (addr >= 0x1020 && addr <= 0x1026) {
            transformsDirty_ = true;
        } else if ((addr >= 0x1009 && addr <= 0x1012) ||
                   (addr >= 0x500 && addr <= 0x5FF) ||
                   (addr >= 0x600 && addr <= 0x67F) ||
                   (addr >= 0x1040 && addr <= 0x1047) ||
                   (addr >= 0x1050 && addr <= 0x1057)) {
            uniformDirty_ = true;
        }
    }

    bool OnRawDraw(uint8_t primType, uint8_t vtxFmt, uint16_t vtxCount,
                   const uint8_t* data, size_t byteSize) override {
        gxUsed_.store(true, std::memory_order_relaxed);
        std::lock_guard lock(mutex_);
        try {
            buildDraw(primType, vtxFmt, vtxCount, data, byteSize);
        } catch (const std::exception& e) {
            ++stats_.drawErrors;
            const uint8_t vat = vtxFmt & 7;
            char detail[160];
            std::snprintf(detail, sizeof detail, " [prim=%02X count=%u vat=%u vatA=%08X vatB=%08X vatC=%08X vcdLo=%08X vcdHi=%08X]",
                          unsigned(primType), unsigned(vtxCount), unsigned(vat), gx_.vatA[vat], gx_.vatB[vat], gx_.vatC[vat],
                          gx_.vcdLo[vat], gx_.vcdHi[vat]);
            logError(std::string("draw error: ") + e.what() + detail);
        }
        return true;
    }

    bool OnRawEFBCopy(uint32_t val) override {
        (void)val;
        gxUsed_.store(true, std::memory_order_relaxed);
        std::lock_guard lock(mutex_);
        try {
            submitCopy();
        } catch (const std::exception& e) {
            ++stats_.copyErrors;
            logError(std::string("EFB copy error: ") + e.what());
        }
        return true;
    }

private:
    static constexpr size_t kTextureBudget = size_t(1) << 30;
    static constexpr size_t kTextureMaxEntries = 4096;

    struct TextureCacheEntry {
        uint32_t address = 0;
        gx::TextureDesc desc{};
        gx::PaletteFormat palette_format = gx::PaletteFormat::ia8;
        std::vector<std::byte> palette;
        std::vector<std::byte> encoded;
        std::shared_ptr<const gx::TexturePixels> pixels;
        size_t byte_count = 0;
        uint32_t firstPage = 0;
        uint32_t pageCount = 0;
        std::vector<uint32_t> pageEpochs;
    };

    GXCommandProcessor& gx_;
    gxr::D3D12Renderer& renderer_;
    LogFn log_;
    mutable std::mutex mutex_;

    std::array<uint32_t, 256> bp_{};
    uint32_t bpMask_ = 0xFFFFFF;
    std::array<uint32_t, 0x1060> xf_{};
    std::vector<std::byte> tmem_;
    gx::Shared<gx::DrawUniform> uniforms_;
    gx::TevMaterial material_;
    gx::BlendState blend_;
    bool uniformDirty_ = true;
    uint64_t uniformCpEpoch_ = 0;
    gx::Shared<gx::Transforms> transforms_;
    bool transformsDirty_ = true;
    uint64_t transformsCpEpoch_ = 0;
    bool textureBankDirty_ = true;
    std::shared_ptr<const gx::TextureBank> textureBank_;
    std::bitset<64> loaded_rows_{(uint64_t(7)) | (uint64_t(1) << 60) | (uint64_t(1) << 61) | (uint64_t(1) << 62)};
    std::bitset<64> loaded_normal_rows_{7};
    uint64_t bpEpoch_ = 0;
    uint64_t viewEpoch_ = 0;
    std::array<gx::Shared<gx::State>, 8> layoutCache_;
    std::array<bool, 8> layoutValid_{};
    std::array<uint64_t, 8> layoutCpEpoch_{};
    std::array<uint64_t, 8> layoutBpEpoch_{};
    std::array<uint64_t, 8> layoutViewEpoch_{};

    gx::DrawQueue pendingDraws_;
    std::unordered_map<uint32_t, std::shared_ptr<const gx::TexturePixels>> copied_textures_;
    std::list<TextureCacheEntry> texture_lru_;
    std::unordered_multimap<uint32_t, std::list<TextureCacheEntry>::iterator> texture_by_address_;
    size_t texture_resident_bytes_ = 0;

    uint64_t drawSerial_ = 0;
    uint64_t renderSerial_ = 0;
    uint64_t lastEfbSerial_ = 0;
    uint64_t lastOutputSerial_ = 0;
    uint64_t errorLogCount_ = 0;
    std::array<bool, 256> skippedPrimLogged_{};
    std::atomic<bool> gxUsed_{false};
    FramePacer pacer_;
    BridgeStats stats_;

    uint32_t matrixIndexA() const {
        uint32_t v = uint32_t(gx_.curPosMtxIdx) & 63;
        for (int i = 0; i < 4; ++i) v |= (uint32_t(gx_.curTexMtxIdx[i]) & 63) << (6 + i * 6);
        return v;
    }

    uint32_t matrixIndexB() const {
        uint32_t v = 0;
        for (int i = 4; i < 8; ++i) v |= (uint32_t(gx_.curTexMtxIdx[i]) & 63) << ((i - 4) * 6);
        return v;
    }

    static float fp(uint32_t bits) { return std::bit_cast<float>(bits); }

    static std::array<float, 4> rgba(uint32_t v) {
        return {float(v >> 24) / 255.f, float((v >> 16) & 255) / 255.f, float((v >> 8) & 255) / 255.f, float(v & 255) / 255.f};
    }

    static float signedColor(uint32_t v) {
        int32_t n = int32_t(v & 2047);
        if (n & 1024) n -= 2048;
        return n / 255.f;
    }

    void log(const std::string& message) {
        if (log_) log_(message);
        else WiiPort::Log(message);
    }

    void logError(const std::string& message) {
        ++errorLogCount_;
        if (errorLogCount_ <= 32) log("[d3d12] " + message);
        else if ((errorLogCount_ & 1023) == 0) log("[d3d12] error #" + std::to_string(errorLogCount_) + ": " + message);
    }

    gx::Memory guestMemory() const {
        const auto mem1 = gx_.GetMem1Span();
        const auto mem2 = gx_.GetMem2Span();
        return gx::Memory{
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(mem1.data()), mem1.size()),
            std::span<const std::byte>(reinterpret_cast<const std::byte*>(mem2.data()), mem2.size()),
            {}};
    }

    void applyColorWrite(uint8_t reg, uint32_t v) {
        auto& u = uniforms_.edit();
        auto& color = (v & (1u << 23)) ? u.konst[(reg - 0xE0) / 2] : u.registers[(reg - 0xE0) / 2];
        if (reg & 1) {
            color[2] = signedColor(v);
            color[1] = signedColor(v >> 12);
        } else {
            color[0] = signedColor(v);
            color[3] = signedColor(v >> 12);
        }
    }

    void loadPalette() {
        const size_t offset = size_t((bp_[0x65] & 1023) << 9);
        const size_t size = size_t(((bp_[0x65] >> 10) & 2047) * 32);
        if (offset > tmem_.size() || size > tmem_.size() - offset)
            throw std::runtime_error("palette load outside TMEM");
        const auto bytes = guestMemory().read((bp_[0x64] & 0xFFFFFF) << 5, size);
        std::copy(bytes.begin(), bytes.end(), tmem_.begin() + offset);
    }

    gx::State buildLayout(uint8_t vat) const {
        gx::State s;
        const uint32_t low = vat < 8 ? gx_.vcdLo[vat] : 0;
        const uint32_t high = vat < 8 ? gx_.vcdHi[vat] : 0;
        for (size_t i = 0; i < 9; ++i) s.descriptors[i] = (low & (1u << i)) ? gx::Mode::direct : gx::Mode::none;
        for (size_t i = 0; i < 4; ++i) s.descriptors[9 + i] = gx::Mode((low >> (9 + i * 2)) & 3);
        for (size_t i = 0; i < 8; ++i) s.descriptors[13 + i] = gx::Mode((high >> (i * 2)) & 3);
        for (size_t v = 0; v < 8; ++v) {
            const uint32_t a = gx_.vatA[v], b = gx_.vatB[v], c = gx_.vatC[v];
            auto& f = s.formats[v];
            f[9] = {gx::Type((a >> 1) & 7), uint8_t(2 + (a & 1)), uint8_t((a >> 4) & 31)};
            f[10] = {gx::Type((a >> 10) & 7), uint8_t((a & 512) ? 9 : 3), 0, gx::Color::rgba8, bool(a >> 31)};
            f[11].color = gx::Color((a >> 14) & 7);
            f[12].color = gx::Color((a >> 18) & 7);
            auto tex = [&](size_t attr, uint32_t word, unsigned bit, uint32_t fraction) {
                f[attr] = {gx::Type((word >> (bit + 1)) & 7), uint8_t(1 + ((word >> bit) & 1)), uint8_t(fraction & 31)};
            };
            tex(13, a, 21, a >> 25);
            tex(14, b, 0, b >> 4);
            tex(15, b, 9, b >> 13);
            tex(16, b, 18, b >> 22);
            tex(17, b, 27, c);
            tex(18, c, 5, c >> 9);
            tex(19, c, 14, c >> 18);
            tex(20, c, 23, c >> 27);
        }
        for (size_t i = 0; i < 16; ++i) s.arrays[i] = {gx_.arrayBase[i], uint8_t(gx_.arrayStride[i])};
        s.cull = uint8_t((bp_[0] >> 14) & 3);
        const float width = fp(xf_[0x101A]) * 2;
        const float height = -fp(xf_[0x101B]) * 2;
        if (width != 0 || height != 0) {
            std::array<float, 6> vp{
                fp(xf_[0x101D]) - width / 2 - 342.f,
                fp(xf_[0x101E]) - height / 2 - 342.f,
                width, height,
                (fp(xf_[0x101F]) - fp(xf_[0x101C])) / 16777216.f,
                fp(xf_[0x101F]) / 16777216.f};
            for (auto value : vp) if (!std::isfinite(value)) throw std::runtime_error("nonfinite viewport");
            if (width <= 0 || height <= 0) throw std::runtime_error("invalid viewport extent");
            for (size_t i = 4; i < 6; ++i) if (vp[i] < 0 && vp[i] > -1e-4f) vp[i] = 0;
            s.viewport = vp;
        }
        const uint32_t top = bp_[0x20], bottom = bp_[0x21], offset = bp_[0x59];
        const int32_t left = int32_t((top >> 12) & 2047) - int32_t(offset & 1023) * 2;
        const int32_t upper = int32_t(top & 2047) - int32_t((offset >> 10) & 1023) * 2;
        const int32_t scissor_width = int32_t((bottom >> 12) & 2047) - int32_t((top >> 12) & 2047) + 1;
        const int32_t scissor_height = int32_t(bottom & 2047) - int32_t(top & 2047) + 1;
        s.scissor = std::array<int32_t, 4>{left, upper, scissor_width, scissor_height};
        return s;
    }

    gx::Shared<gx::State> computeLayout(uint8_t vat) {
        if (vat >= 8) return gx::Shared<gx::State>(buildLayout(vat));
        if (!layoutValid_[vat] || layoutCpEpoch_[vat] != gx_.rawCpLayoutEpoch ||
            layoutBpEpoch_[vat] != bpEpoch_ || layoutViewEpoch_[vat] != viewEpoch_) {
            layoutCache_[vat] = buildLayout(vat);
            layoutValid_[vat] = true;
            layoutCpEpoch_[vat] = gx_.rawCpLayoutEpoch;
            layoutBpEpoch_[vat] = bpEpoch_;
            layoutViewEpoch_[vat] = viewEpoch_;
        }
        return layoutCache_[vat];
    }

    void buildTransforms(gx::DrawPacket& draw) {
        if (transformsDirty_ || transformsCpEpoch_ != gx_.rawCpIndexEpoch) {
            gx::Transforms t;
            std::array<float, 6> p{};
            for (size_t i = 0; i < 6; ++i) p[i] = fp(xf_[0x1020 + i]);
            t.projection = gx::make_projection(p, xf_[0x1026]);
            t.current = gx_.curPosMtxIdx & 63;
            for (size_t i = 0; i < 64; ++i) {
                for (size_t j = 0; j < 4; ++j) t.position_rows[i][j] = fp(xf_[i * 4 + j]);
                for (size_t j = 0; j < 3; ++j) t.normal_rows[i][j] = fp(xf_[0x400 + i * 3 + j]);
            }
            t.loaded_rows = loaded_rows_;
            t.loaded_normal_rows = loaded_normal_rows_;
            transforms_ = t;
            transformsDirty_ = false;
            transformsCpEpoch_ = gx_.rawCpIndexEpoch;
        }
        draw.transforms = transforms_;
    }

    std::shared_ptr<const gx::TextureBank> textureBank() {
        if (!textureBank_ || textureBankDirty_) {
            auto bank = std::make_shared<gx::TextureBank>();
            for (size_t id = 0; id < 62; ++id) if (id != 60)
                for (size_t row = 0; row < 3; ++row)
                    for (size_t j = 0; j < 4; ++j) bank->rows[id * 3 + row][j] = fp(xf_[(id + row) * 4 + j]);
            textureBank_ = std::move(bank);
            textureBankDirty_ = false;
        }
        return textureBank_;
    }

    void rebuildUniforms() {
        auto& u = uniforms_.edit();
        auto& m = material_;
        m = gx::TevMaterial{};
        m.stages = ((bp_[0] >> 10) & 15) + 1;
        m.indirect_order = bp_[0x27];
        for (size_t i = 0; i < 4; ++i) m.swaps[i] = uint8_t((bp_[0xF6 + i * 2] & 15) | ((bp_[0xF7 + i * 2] & 15) << 4));
        for (size_t i = 0; i < 16; ++i) {
            if (i < m.stages) {
                m.stage[i] = {bp_[0xC0 + i * 2], bp_[0xC1 + i * 2], (bp_[0x28 + i / 2] >> ((i % 2) * 12)) & 4095,
                              (bp_[0xF6 + i / 2] >> (4 + (i % 2) * 10)) & 1023, bp_[0x10 + i]};
                u.ind_cmd[i] = bp_[0x10 + i];
            } else {
                u.ind_cmd[i] = 0;
            }
        }
        u.pixel = {bp_[0xF3] & 0xFFFFFF, bp_[0x40] & 31, bp_[0x42] & 511, xf_[0x1009] & 3};
        for (size_t i = 0; i < 5; ++i) u.fog[i] = bp_[0xEE + i];
        for (size_t i = 0; i < 9; ++i) u.indirect[i] = bp_[6 + i];
        u.indirect[9] = bp_[0x27];
        u.indirect[10] = bp_[0x25];
        u.indirect[11] = bp_[0x26];
        for (size_t i = 0; i < 2; ++i) {
            u.materials[i] = rgba(xf_[0x100C + i]);
            u.ambient[i] = rgba(xf_[0x100A + i]);
        }
        for (size_t i = 0; i < 4; ++i) u.channels[i] = xf_[0x100E + i];
        const bool dual = (xf_[0x1012] & 1) != 0;
        for (size_t i = 0; i < 8; ++i) {
            auto& light = u.lights[i];
            const size_t base = 0x600 + i * 16;
            // Native lighting accumulates light energy in byte units; material colors are normalized.
            for (size_t lane = 0; lane < 4; ++lane) light.color[lane] = float((xf_[base + 3] >> (24 - lane * 8)) & 255);
            for (size_t j = 0; j < 3; ++j) {
                light.cosine[j] = fp(xf_[base + 4 + j]);
                light.distance[j] = fp(xf_[base + 7 + j]);
                light.position[j] = fp(xf_[base + 10 + j]);
                light.direction[j] = fp(xf_[base + 13 + j]);
            }
            u.tex_gens[i] = gx_.xfTexGen[i];
            u.tex_posts[i] = dual ? xf_[0x1050 + i] : 0;
            const uint32_t selector = i < 4 ? (matrixIndexA() >> (6 + i * 6)) & 63 : (matrixIndexB() >> ((i - 4) * 6)) & 63;
            if (selector != 60) {
                if (selector > 61) throw std::runtime_error("invalid texture matrix selector");
                for (size_t row = 0; row < 3; ++row)
                    for (size_t j = 0; j < 4; ++j) u.tex_rows[i * 3 + row][j] = fp(xf_[(selector + row) * 4 + j]);
            } else {
                for (size_t row = 0; row < 3; ++row)
                    for (size_t j = 0; j < 4; ++j) u.tex_rows[i * 3 + row][j] = (row == j) ? 1.f : 0.f;
            }
            if (dual) {
                const uint32_t post = xf_[0x1050 + i] & 63;
                for (size_t row = 0; row < 3; ++row)
                    for (size_t j = 0; j < 4; ++j) u.post_rows[i * 3 + row][j] = fp(xf_[0x500 + ((post + row) & 63) * 4 + j]);
            } else {
                for (size_t row = 0; row < 3; ++row)
                    for (size_t j = 0; j < 4; ++j) u.post_rows[i * 3 + row][j] = (row == j) ? 1.f : 0.f;
            }
        }
        const uint32_t blend = bp_[0x41];
        blend_ = {uint8_t(blend & 0x800 ? 3 : blend & 2 ? 2 : blend & 1 ? 1 : 0),
                  uint8_t((blend >> 8) & 7), uint8_t((blend >> 5) & 7), uint8_t((blend >> 12) & 15),
                  bool(blend & 8), bool(blend & 16)};
    }

    void buildMaterial(gx::DrawPacket& draw) {
        if (uniformDirty_ || uniformCpEpoch_ != gx_.rawCpIndexEpoch) {
            rebuildUniforms();
            uniformDirty_ = false;
            uniformCpEpoch_ = gx_.rawCpIndexEpoch;
        }
        draw.material = material_;
        draw.blend = blend_;
        draw.uniforms = uniforms_;
        if (gx::has_texture_matrix_index(*draw.state)) draw.texture_bank = textureBank();
    }

    void checkTexgen() const {
        const uint32_t count = gx_.numTexGens;
        if (count > 8) throw std::runtime_error("invalid texgen count");
        for (size_t slot = 0; slot < count; ++slot) {
            const uint32_t control = xf_[0x1040 + slot], source = (control >> 7) & 31;
            if ((control >> 4) & 7) throw std::runtime_error("unsupported nonregular texgen");
            if (!(source <= 1 || (source >= 5 && source <= 12))) throw std::runtime_error("unsupported texgen source");
        }
    }

    void evictTextureBack() {
        const auto back_it = std::prev(texture_lru_.end());
        const uint32_t address = back_it->address;
        const size_t bytes = back_it->byte_count;
        const auto range = texture_by_address_.equal_range(address);
        for (auto it = range.first; it != range.second; ++it) {
            if (it->second == back_it) {
                texture_by_address_.erase(it);
                break;
            }
        }
        texture_lru_.pop_back();
        texture_resident_bytes_ -= bytes;
        ++stats_.textureEvictions;
    }

    void refreshTexturePages(TextureCacheEntry& entry, uint32_t physical, size_t required) {
        uint32_t firstPage = 0, pageCount = 0;
        if (!GuestTexturePageRange(physical, required, firstPage, pageCount)) {
            entry.firstPage = 0;
            entry.pageCount = 0;
            entry.pageEpochs.clear();
            return;
        }
        entry.firstPage = firstPage;
        entry.pageCount = pageCount;
        entry.pageEpochs.resize(pageCount);
        for (uint32_t i = 0; i < pageCount; ++i) entry.pageEpochs[i] = g_GuestPageEpoch[firstPage + i];
    }

    static bool texturePagesFresh(const TextureCacheEntry& entry) {
        if (entry.pageCount == 0) return false;
        for (uint32_t i = 0; i < entry.pageCount; ++i)
            if (g_GuestPageEpoch[entry.firstPage + i] != entry.pageEpochs[i]) return false;
        return true;
    }

    std::shared_ptr<const gx::TexturePixels> snapshotTexture(uint32_t address, const gx::TextureDesc& desc,
                                                             std::span<const std::byte> pixels,
                                                             gx::PaletteFormat palette_format,
                                                             std::span<const std::byte> palette) {
        const size_t required = gx::encoded_texture_size(desc);
        if (pixels.size() < required) throw gx::TextureError(gx::TextureErrorCode::truncated, "truncated GX texture mip chain");
        pixels = pixels.first(required);
        const uint32_t key = address & 0x3FFFFFFF;
        auto match = texture_lru_.end();
        const auto range = texture_by_address_.equal_range(key);
        for (auto it = range.first; it != range.second; ++it) {
            const auto& e = *it->second;
            if (e.desc.width == desc.width && e.desc.height == desc.height && e.desc.format == desc.format &&
                e.desc.levels == desc.levels && e.palette_format == palette_format &&
                gx::same_bytes(e.palette, palette)) {
                match = it->second;
                break;
            }
        }
        if (match != texture_lru_.end()) {
            auto& e = *match;
            const bool fresh = texturePagesFresh(e);
            if (fresh || gx::same_bytes(e.encoded, pixels)) {
                if (!fresh) refreshTexturePages(e, key, required);
                texture_lru_.splice(texture_lru_.begin(), texture_lru_, match);
                ++stats_.textureHits;
                return e.pixels;
            }
        }
        auto built = gx::decode_texture(desc, pixels, gx::PaletteView{palette_format, palette});
        built.desc_width = desc.width;
        built.desc_height = desc.height;
        auto result = std::make_shared<const gx::TexturePixels>(std::move(built));
        ++stats_.textureDecodes;
        size_t decoded_bytes = 0;
        for (const auto& level : result->levels) decoded_bytes += level.rgba.size();
        const size_t bytes = required + palette.size() + decoded_bytes;
        if (match != texture_lru_.end()) {
            auto& e = *match;
            if (bytes <= kTextureBudget) {
                const size_t old_bytes = e.byte_count;
                e.encoded.assign(pixels.begin(), pixels.end());
                e.pixels = result;
                e.byte_count = bytes;
                refreshTexturePages(e, key, required);
                texture_resident_bytes_ = texture_resident_bytes_ - old_bytes + bytes;
                texture_lru_.splice(texture_lru_.begin(), texture_lru_, match);
                while (!texture_lru_.empty() && texture_resident_bytes_ > kTextureBudget) evictTextureBack();
            } else {
                const uint32_t addr = e.address;
                const size_t old_bytes = e.byte_count;
                const auto r = texture_by_address_.equal_range(addr);
                for (auto it = r.first; it != r.second; ++it) {
                    if (it->second == match) { texture_by_address_.erase(it); break; }
                }
                texture_lru_.erase(match);
                texture_resident_bytes_ -= old_bytes;
            }
            return result;
        }
        if (bytes <= kTextureBudget) {
            while (!texture_lru_.empty() &&
                   (texture_resident_bytes_ > kTextureBudget - bytes || texture_lru_.size() >= kTextureMaxEntries)) {
                evictTextureBack();
            }
            TextureCacheEntry entry;
            entry.address = key;
            entry.desc = desc;
            entry.palette_format = palette_format;
            entry.palette.assign(palette.begin(), palette.end());
            entry.encoded.assign(pixels.begin(), pixels.end());
            entry.pixels = result;
            entry.byte_count = bytes;
            refreshTexturePages(entry, key, required);
            texture_lru_.push_front(std::move(entry));
            texture_by_address_.emplace(key, texture_lru_.begin());
            texture_resident_bytes_ += bytes;
        }
        return result;
    }

    void bindTextures(gx::DrawPacket& draw, const gx::Memory& memory) {
        uint32_t mask = 0;
        for (size_t i = 0; i < draw.material.stages; ++i) {
            const auto& stage = draw.material.stage[i];
            const uint32_t order = stage.order;
            bool samples = false;
            for (unsigned arg = 0; arg < 4; ++arg) {
                const uint32_t color = (stage.color >> (arg * 4)) & 15;
                const uint32_t alpha = (stage.alpha >> (4 + arg * 3)) & 7;
                samples |= color == 8 || color == 9 || alpha == 4;
            }
            if ((order & 64) && samples) mask |= 1u << (order & 7);
            if (stage.indirect & 0x1FFE00) {
                const uint32_t indirect_stage = stage.indirect & 3;
                mask |= 1u << ((bp_[0x27] >> (indirect_stage * 6)) & 7);
            }
        }
        for (size_t slot = 0; slot < 8; ++slot) {
            if (!(mask & (1u << slot))) continue;
            const size_t bank = slot < 4 ? slot : slot + 28;
            const uint32_t image = bp_[0x88 + bank], mode = bp_[0x80 + bank], lod = bp_[0x84 + bank];
            const uint32_t address = (bp_[0x94 + bank] & 0xFFFFFF) << 5;
            const uint32_t min_filter = (mode >> 5) & 7;
            if ((min_filter & 3) == 3) throw std::runtime_error("unsupported texture min filter");
            draw.texture_wrap[slot] = uint8_t((mode & 31) | ((min_filter & 3) << 5) | ((min_filter & 4) << 5));
            gx::TextureDesc desc{(image & 1023) + 1, ((image >> 10) & 1023) + 1, gx::TextureFormat((image >> 20) & 15), 1};
            if (min_filter & 3) {
                uint32_t width = desc.width, height = desc.height, requested = (((lod >> 8) & 255) + 15) / 16;
                while (requested-- && (width > 1 || height > 1)) {
                    ++desc.levels;
                    width = std::max(1u, width / 2);
                    height = std::max(1u, height / 2);
                }
            }
            std::shared_ptr<const gx::TexturePixels> pixels;
            if (auto found = copied_textures_.find(address); found != copied_textures_.end()) {
                pixels = found->second;
                const auto& level = pixels->levels[0];
                const auto format = expectedCopyFormat(pixels->channels);
                if (!format || desc.width != level.width || desc.height != level.height || desc.format != *format)
                    throw std::runtime_error("unsupported EFB texture view");
            } else {
                gx::PaletteView palette;
                gx::PaletteFormat palette_format = gx::PaletteFormat::ia8;
                if (desc.format == gx::TextureFormat::c4 || desc.format == gx::TextureFormat::c8 || desc.format == gx::TextureFormat::c14x2) {
                    const uint32_t tlut = bp_[0x98 + bank];
                    const size_t offset = size_t((tlut & 1023) << 9);
                    const size_t size = desc.format == gx::TextureFormat::c4 ? 32 : desc.format == gx::TextureFormat::c8 ? 512 : 32768;
                    if (offset > tmem_.size() || size > tmem_.size() - offset)
                        throw std::runtime_error("texture palette outside TMEM");
                    palette_format = gx::PaletteFormat((tlut >> 10) & 3);
                    palette = gx::PaletteView{palette_format, std::span<const std::byte>(tmem_).subspan(offset, size)};
                }
                const size_t required = gx::encoded_texture_size(desc);
                const auto bytes = memory.read(address, required);
                pixels = snapshotTexture(address, desc, bytes, palette_format, palette.bytes);
            }
            if (slot == 0) draw.texture = std::move(pixels);
            else draw.texture_maps[slot - 1] = std::move(pixels);
        }
    }

    void buildDraw(uint8_t primType, uint8_t vtxFmt, uint16_t vtxCount, const uint8_t* data, size_t byteSize) {
        const uint8_t prim = primType == 0x88 ? uint8_t(0x80) : primType;
        const bool supported = prim == 0x80 || prim == 0x90 || prim == 0x98 || prim == 0xA0 || prim == 0xA8 || prim == 0xB0;
        if (!supported) {
            ++stats_.skippedPrimitives;
            if (!skippedPrimLogged_[prim]) {
                skippedPrimLogged_[prim] = true;
                log("[d3d12] skipping unsupported primitive " + std::to_string(unsigned(prim)) +
                    " (vat=" + std::to_string(unsigned(vtxFmt & 7)) + " count=" + std::to_string(unsigned(vtxCount)) + ")");
            }
            return;
        }
        // GX ignores trailing vertices that do not form a complete primitive (same as the CPU frontend).
        uint16_t count = vtxCount;
        uint16_t minimum = 3;
        switch (prim) {
        case 0x80: count = uint16_t(count & ~uint16_t(3)); minimum = 4; break;
        case 0x90: count = uint16_t(count / 3 * 3); break;
        case 0xA8: count = uint16_t(count & ~uint16_t(1)); minimum = 2; break;
        case 0xB0: minimum = 2; break;
        default: break;
        }
        if (count < minimum) {
            ++stats_.skippedPrimitives;
            return;
        }
        const uint8_t vat = vtxFmt & 7;
        const uint32_t callsite = 0xCC000000u + uint32_t(drawSerial_++);
        const gx::Memory memory = guestMemory();
        gx::Shared<gx::State> state = computeLayout(vat);
        const auto* bytes = reinterpret_cast<const std::byte*>(data);
        const std::span<const std::byte> stream = data && byteSize ? std::span<const std::byte>(bytes, byteSize) : std::span<const std::byte>{};
        auto vertices = gx::decode_vertices(*state, vat, prim, count, stream, memory, callsite);
        gx::DrawPacket draw;
        draw.callsite = callsite;
        draw.primitive = prim;
        draw.vat = vat;
        draw.state = state;
        draw.vertices = std::move(vertices);
        gx::indices(draw);
        // GX clips away geometry with a non-finite projection (NFS Undercover emits such 2D quads in the HOME overlay).
        for (size_t i = 0; i < 6; ++i) if (!std::isfinite(fp(xf_[0x1020 + i]))) { ++stats_.skippedPrimitives; return; }
        buildTransforms(draw);
        buildMaterial(draw);
        checkTexgen();
        bindTextures(draw, memory);
        pendingDraws_.push_back(std::move(draw));
        ++stats_.draws;
        stats_.vertices += count;
    }

    static gx::TextureChannels copyChannels(uint32_t format) {
        using C = gx::TextureChannels;
        switch (format) {
        case 0: return C::r4;
        case 1: case 8: return C::r8;
        case 2: return C::ra4;
        case 3: return C::ra8;
        case 4: return C::rgb565;
        case 5: return C::rgb5a3;
        case 6: return C::rgba;
        case 7: return C::alpha_intensity;
        case 9: return C::g8;
        case 10: return C::b8;
        case 11: return C::rg8;
        case 12: return C::gb8;
        default: throw std::runtime_error("unsupported EFB copy format " + std::to_string(format));
        }
    }

    static std::optional<gx::TextureFormat> expectedCopyFormat(gx::TextureChannels channel) {
        using C = gx::TextureChannels;
        switch (channel) {
        case C::rgba: return gx::TextureFormat::rgba8;
        case C::alpha_intensity: case C::r8: case C::g8: case C::b8: return gx::TextureFormat::i8;
        case C::rgb565: return gx::TextureFormat::rgb565;
        case C::r4: return gx::TextureFormat::i4;
        case C::ra4: return gx::TextureFormat::ia4;
        case C::ra8: return gx::TextureFormat::ia8;
        case C::rgb5a3: return gx::TextureFormat::rgb5a3;
        case C::rg8: case C::gb8: return std::nullopt; // Not sampleable GX texture formats.
        }
        return std::nullopt;
    }

    void restorePending(gx::FramePacket& packet) {
        gx::DrawQueue restored = std::move(packet.draws);
        for (auto& draw : pendingDraws_) restored.push_back(std::move(draw));
        pendingDraws_ = std::move(restored);
    }

    void submitCopy() {
        const bool present = (bp_[0x52] & (1 << 14)) != 0;
        const std::array<uint32_t, 4> source{bp_[0x49] & 1023, (bp_[0x49] >> 10) & 1023, (bp_[0x4A] & 1023) + 1, ((bp_[0x4A] >> 10) & 1023) + 1};
        std::optional<gx::TextureCopy> texture_copy;
        std::shared_ptr<gx::TexturePixels> copy_target;
        uint32_t copy_address = 0;
        // Validate/build the copy before taking pending draws so a bad copy cannot lose them.
        if (!present) {
            const uint32_t encoded = (bp_[0x52] >> 3) & 15;
            const uint32_t format = (encoded >> 1) | ((encoded & 1) << 3);
            const gx::TextureChannels channels = copyChannels(format);
            if ((bp_[0x43] & 7) == 3) throw std::runtime_error("depth EFB copy conversion pending");
            copy_target = std::make_shared<gx::TexturePixels>();
            copy_target->gpu_only = true;
            copy_target->channels = channels;
            copy_target->copy_flags = uint8_t(gx::kCopyFlagEfb |
                                              (((bp_[0x52] >> 15) & 1) ? gx::kCopyFlagIntensity : 0) |
                                              (((bp_[0x43] & 7) == 1) ? gx::kCopyFlagAlpha : 0));
            uint32_t width = source[2], height = source[3];
            if (bp_[0x52] & (1 << 9)) {
                width = std::max(1u, width / 2);
                height = std::max(1u, height / 2);
            }
            for (;;) {
                copy_target->levels.push_back({width, height, {}});
                if (width == 1 && height == 1) break;
                width = std::max(1u, width / 2);
                height = std::max(1u, height / 2);
            }
            texture_copy = gx::TextureCopy{source, copy_target};
            copy_address = (bp_[0x4B] & 0xFFFFFF) << 5;
            // shortcut: copied EFB textures are not invalidated when guest RAM is overwritten at the same address; add write watches if a game reuses copy targets as normal textures.
        }
        gx::FramePacket packet;
        packet.draws = std::move(pendingDraws_);
        pendingDraws_.clear();
        packet.present = present;
        packet.clear_after_copy = (bp_[0x52] & (1 << 11)) != 0;
        packet.clear_color = {uint8_t(bp_[0x4F] & 0xFF), uint8_t((bp_[0x50] >> 8) & 0xFF), uint8_t(bp_[0x50] & 0xFF), uint8_t((bp_[0x4F] >> 8) & 0xFF)};
        packet.clear_depth = bp_[0x51] & 0xFFFFFF;
        packet.display_source = source;
        packet.texture_copy = std::move(texture_copy);
        const uint64_t serial = ++renderSerial_;
        packet.serial = serial;

        bool ok = false;
        try {
            ok = renderer_.render(packet, true, serial);
            if (!ok) {
                renderer_.wait_for_pending(1000000000ull);
                ok = renderer_.render(packet, true, serial);
            }
        } catch (...) {
            restorePending(packet);
            throw;
        }
        if (!ok) {
            restorePending(packet);
            throw std::runtime_error("renderer rejected packet " + std::to_string(serial));
        }
        if (copy_target) copied_textures_[copy_address] = copy_target;
        lastEfbSerial_ = serial;
        if (packet.present) lastOutputSerial_ = serial;

        ++stats_.packets;
        if (packet.present) {
            ++stats_.presents;
            pacer_.OnPresent();
        } else {
            ++stats_.copies;
        }
    }
};

} // namespace WiiPort
