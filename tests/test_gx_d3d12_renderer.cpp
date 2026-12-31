// Test della GPU D3D12 in Make Wii Great Again:
// - asserzioni CPU su decodifica texture, trasformazioni, decodifica vertici/indici,
//   helper viewport/scala, dati shader e prelude TEV;
// - hook diretti del bridge GX->D3D12 (stato non inizializzato, nessun dump);
// - hook FIFO raw tramite GXCommandProcessor.PushData;
// - test hardware D3D12 (finestra nascosta) sulla conversione pixel-format delle copie EFB;
//   se D3D12 hardware non e' disponibile il test termina con 77 (SKIP_RETURN_CODE).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "gx_d3d12_bridge.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace WiiPort;

static int g_Checks = 0;
static int g_Fail = 0;

#define CHECK(cond, msg) do { ++g_Checks; if (!(cond)) { ++g_Fail; std::printf("FAIL line %d: %s\n", __LINE__, msg); } } while (0)

template <class A, class B>
static bool approx(A a, B b, double eps = 1e-5) { return std::fabs(double(a) - double(b)) <= eps; }

static std::vector<std::byte> makeBytes(size_t n, uint8_t fill = 0) {
    return std::vector<std::byte>(n, std::byte(fill));
}
static void put8(std::vector<std::byte>& b, size_t off, uint8_t v) { b[off] = std::byte(v); }
static void put16(std::vector<std::byte>& b, size_t off, uint16_t v) {
    put8(b, off, uint8_t(v >> 8)); put8(b, off + 1, uint8_t(v));
}
static void put32(std::vector<std::byte>& b, size_t off, uint32_t v) {
    put8(b, off, uint8_t(v >> 24)); put8(b, off + 1, uint8_t(v >> 16));
    put8(b, off + 2, uint8_t(v >> 8)); put8(b, off + 3, uint8_t(v));
}
static void putFloat(std::vector<std::byte>& b, size_t off, float v) { put32(b, off, std::bit_cast<uint32_t>(v)); }

template <class Fn>
static bool throwsInvalid(Fn&& fn) {
    try { fn(); } catch (const std::invalid_argument&) { return true; } catch (...) { return false; }
    return false;
}
static bool throwsError(const std::function<void()>& fn, gx::ErrorCode code, uint32_t address, size_t expected, size_t received) {
    try { fn(); } catch (const gx::Error& e) {
        return e.code == code && e.address == address && e.expected == expected && e.received == received;
    } catch (...) { return false; }
    return false;
}
static bool throwsTexture(const std::function<void()>& fn, gx::TextureErrorCode code) {
    try { fn(); } catch (const gx::TextureError& e) { return e.code == code; } catch (...) { return false; }
    return false;
}

// ---- texture ----
static void testTextures() {
    {
        // i4: 8x8, 32 byte; nibble alto per x pari, basso per x dispari.
        auto b = makeBytes(32); put8(b, 0, 0x5A);
        auto d = gx::decode_texture({8, 8, gx::TextureFormat::i4, 1}, b);
        CHECK(gx::encoded_texture_size({8, 8, gx::TextureFormat::i4, 1}) == 32, "i4 8x8 size");
        CHECK(b.size() && d.levels.size() == 1 && d.levels[0].width == 8 && d.levels[0].height == 8, "i4 levels");
        auto px = [&](const gx::TexturePixels& t, uint32_t x, uint32_t y) {
            std::array<uint8_t, 4> p{};
            for (int c = 0; c < 4; ++c) p[c] = t.levels[0].rgba[(size_t(y) * t.levels[0].width + x) * 4 + c];
            return p;
        };
        CHECK(px(d, 0, 0) == (std::array<uint8_t, 4>{85, 85, 85, 85}), "i4 nibble alto 5*17");
        CHECK(px(d, 1, 0) == (std::array<uint8_t, 4>{170, 170, 170, 170}), "i4 nibble basso 10*17");
    }
    {
        // i8: 8x4, 32 byte.
        auto b = makeBytes(32); put8(b, 0, 0x80);
        auto d = gx::decode_texture({8, 4, gx::TextureFormat::i8, 1}, b);
        CHECK(d.levels[0].rgba[0] == 128 && d.levels[0].rgba[1] == 128 && d.levels[0].rgba[2] == 128 && d.levels[0].rgba[3] == 128, "i8 texel (0,0)");
    }
    {
        // ia4: 8x4, 32 byte; 0x5A -> intensita' 10*17, alpha 5*17.
        auto b = makeBytes(32); put8(b, 0, 0x5A);
        auto d = gx::decode_texture({8, 4, gx::TextureFormat::ia4, 1}, b);
        CHECK(d.levels[0].rgba[0] == 170 && d.levels[0].rgba[1] == 170 && d.levels[0].rgba[2] == 170 && d.levels[0].rgba[3] == 85, "ia4 texel");
    }
    {
        // ia8: 4x4, 32 byte; byte+1 = intensita', byte+0 = alpha.
        auto b = makeBytes(32); put8(b, 0, 0x40); put8(b, 1, 0x90);
        auto d = gx::decode_texture({4, 4, gx::TextureFormat::ia8, 1}, b);
        CHECK(d.levels[0].rgba[0] == 144 && d.levels[0].rgba[1] == 144 && d.levels[0].rgba[2] == 144 && d.levels[0].rgba[3] == 64, "ia8 texel");
    }
    {
        // rgb565: 4x4, 32 byte.
        auto b = makeBytes(32); put16(b, 0, 0xFC00);
        auto d = gx::decode_texture({4, 4, gx::TextureFormat::rgb565, 1}, b);
        CHECK(d.levels[0].rgba[0] == 255 && d.levels[0].rgba[1] == 130 && d.levels[0].rgba[2] == 0 && d.levels[0].rgba[3] == 255, "rgb565 texel");
    }
    {
        // rgb5a3 opaco e non opaco.
        auto b = makeBytes(32); put16(b, 0, 0xC01F); put16(b, 2, 0x5841);
        auto d = gx::decode_texture({4, 4, gx::TextureFormat::rgb5a3, 1}, b);
        const auto* p = d.levels[0].rgba.data();
        CHECK(p[0] == 132 && p[1] == 0 && p[2] == 255 && p[3] == 255, "rgb5a3 opaco");
        CHECK(p[4] == 136 && p[5] == 68 && p[6] == 17 && p[7] == 182, "rgb5a3 non opaco");
    }
    {
        // rgba8: 4x4, 64 byte; layout a coppie: [A,R] poi [G,B] a +32.
        auto b = makeBytes(64);
        put8(b, 2, 0x11); put8(b, 3, 0x22); put8(b, 32 + 2, 0x33); put8(b, 32 + 3, 0x44);
        auto d = gx::decode_texture({4, 4, gx::TextureFormat::rgba8, 1}, b);
        const auto* p = d.levels[0].rgba.data() + 4; // texel (1,0)
        CHECK(p[0] == 0x22 && p[1] == 0x33 && p[2] == 0x44 && p[3] == 0x11, "rgba8 texel (1,0)");
    }
    {
        // Palette ia8 per c4.
        auto tex = makeBytes(32); put8(tex, 0, 0x0F);
        auto pal = makeBytes(32); put16(pal, 0, 0x8010); put16(pal, 30, 0x20F0);
        auto d = gx::decode_texture({8, 8, gx::TextureFormat::c4, 1}, tex, {gx::PaletteFormat::ia8, pal});
        const auto* p = d.levels[0].rgba.data();
        CHECK(p[0] == 16 && p[1] == 16 && p[2] == 16 && p[3] == 128, "c4 palette ia8 indice 0");
        CHECK(p[4] == 240 && p[5] == 240 && p[6] == 240 && p[7] == 32, "c4 palette ia8 indice 15");
    }
    {
        // Palette rgb565 per c8.
        auto tex = makeBytes(32); put8(tex, 4, 4);
        auto pal = makeBytes(20); put16(pal, 8, 0xFC00);
        auto d = gx::decode_texture({8, 4, gx::TextureFormat::c8, 1}, tex, {gx::PaletteFormat::rgb565, pal});
        const auto* p = d.levels[0].rgba.data() + 4 * 4;
        CHECK(p[0] == 255 && p[1] == 130 && p[2] == 0 && p[3] == 255, "c8 palette rgb565");
    }
    {
        // Palette rgb5a3 per c14x2; i 2 bit alti dell'indice sono mascherati.
        auto tex = makeBytes(32); put16(tex, 0, 0xC003);
        auto pal = makeBytes(8); put16(pal, 6, 0xC01F);
        auto d = gx::decode_texture({4, 4, gx::TextureFormat::c14x2, 1}, tex, {gx::PaletteFormat::rgb5a3, pal});
        const auto* p = d.levels[0].rgba.data();
        CHECK(p[0] == 132 && p[1] == 0 && p[2] == 255 && p[3] == 255, "c14x2 palette rgb5a3");
    }
    {
        // Indice palette fuori range -> truncated.
        auto tex = makeBytes(32); put8(tex, 0, 0x0F);
        auto pal = makeBytes(2);
        CHECK(throwsTexture([&] { gx::decode_texture({8, 8, gx::TextureFormat::c4, 1}, tex, {gx::PaletteFormat::ia8, pal}); }, gx::TextureErrorCode::truncated), "palette index out of range");
    }
    {
        // CMPR DXT1: blocco (0,0) a>b, blocco (1,0) a<=b; selettori 0,1,2,3.
        auto b = makeBytes(32);
        put16(b, 0, 0xFC00); put16(b, 2, 0x001F); // blocco 0: first=(255,130,0), second=(0,0,255)
        for (int row = 0; row < 4; ++row) put8(b, 4 + row, 0x1B); // 00 01 10 11
        put16(b, 8, 0x001F); put16(b, 10, 0xFC00); // blocco 1: a<=b
        for (int row = 0; row < 4; ++row) put8(b, 12 + row, 0x1B);
        auto d = gx::decode_texture({8, 8, gx::TextureFormat::cmpr, 1}, b);
        auto px = [&](uint32_t x, uint32_t y) {
            std::array<uint8_t, 4> p{};
            for (int c = 0; c < 4; ++c) p[c] = d.levels[0].rgba[(size_t(y) * 8 + x) * 4 + c];
            return p;
        };
        CHECK(px(0, 0) == (std::array<uint8_t, 4>{255, 130, 0, 255}), "cmpr sel0 = first");
        CHECK(px(1, 0) == (std::array<uint8_t, 4>{0, 0, 255, 255}), "cmpr sel1 = second");
        CHECK(px(2, 0) == (std::array<uint8_t, 4>{159, 81, 95, 255}), "cmpr sel2 a>b 5/8-3/8");
        CHECK(px(3, 0) == (std::array<uint8_t, 4>{95, 48, 159, 255}), "cmpr sel3 a>b 3/8-5/8");
        CHECK(px(4, 0) == (std::array<uint8_t, 4>{0, 0, 255, 255}), "cmpr blocco1 sel0");
        CHECK(px(5, 0) == (std::array<uint8_t, 4>{255, 130, 0, 255}), "cmpr blocco1 sel1");
        CHECK(px(6, 0) == (std::array<uint8_t, 4>{127, 65, 127, 255}), "cmpr a<=b sel2 media alpha 255");
        CHECK(px(7, 0) == (std::array<uint8_t, 4>{127, 65, 127, 0}), "cmpr a<=b sel3 media alpha 0");
    }
    {
        // Mip chain rgba8 8x8, 2 livelli: 256 + 64 = 320, livello 1 a offset 256.
        CHECK(gx::encoded_texture_size({8, 8, gx::TextureFormat::rgba8, 2}) == 320, "rgba8 8x8 mip2 size");
        auto b = makeBytes(320);
        put8(b, 256, 0x11); put8(b, 257, 0x22); put8(b, 256 + 32, 0x33); put8(b, 256 + 33, 0x44);
        auto d = gx::decode_texture({8, 8, gx::TextureFormat::rgba8, 2}, b);
        CHECK(d.levels.size() == 2 && d.levels[0].width == 8 && d.levels[1].width == 4 && d.levels[1].height == 4, "mip dims");
        const auto* p = d.levels[1].rgba.data();
        CHECK(p[0] == 0x22 && p[1] == 0x33 && p[2] == 0x44 && p[3] == 0x11, "mip level1 offset 256");
    }
    {
        // Mip chain i4 8x8, 4 livelli: 4 tile da 32 = 128.
        CHECK(gx::encoded_texture_size({8, 8, gx::TextureFormat::i4, 4}) == 128, "i4 8x8 mip4 size");
        auto b = makeBytes(128);
        auto d = gx::decode_texture({8, 8, gx::TextureFormat::i4, 4}, b);
        CHECK(d.levels.size() == 4 && d.levels[3].width == 1 && d.levels[3].height == 1, "i4 mip4 dims");
    }
    {
        // Errori descrittore / formato / troncamento.
        using F = gx::TextureFormat;
        CHECK(throwsTexture([] { gx::encoded_texture_size({0, 4, F::rgba8, 1}); }, gx::TextureErrorCode::descriptor), "width 0");
        CHECK(throwsTexture([] { gx::encoded_texture_size({4, 0, F::rgba8, 1}); }, gx::TextureErrorCode::descriptor), "height 0");
        CHECK(throwsTexture([] { gx::encoded_texture_size({1025, 4, F::rgba8, 1}); }, gx::TextureErrorCode::descriptor), "width 1025");
        CHECK(throwsTexture([] { gx::encoded_texture_size({4, 1025, F::rgba8, 1}); }, gx::TextureErrorCode::descriptor), "height 1025");
        CHECK(throwsTexture([] { gx::encoded_texture_size({4, 4, F::rgba8, 0}); }, gx::TextureErrorCode::descriptor), "levels 0");
        CHECK(throwsTexture([] { gx::encoded_texture_size({8, 8, F::rgba8, 5}); }, gx::TextureErrorCode::descriptor), "levels oltre 1x1");
        CHECK(throwsTexture([] { gx::encoded_texture_size({4, 4, F(7), 1}); }, gx::TextureErrorCode::unsupported), "formato 7 non supportato");
        auto shortBytes = makeBytes(63);
        CHECK(throwsTexture([&] { gx::decode_texture({4, 4, F::rgba8, 1}, shortBytes); }, gx::TextureErrorCode::truncated), "rgba8 troncato 63 byte");
    }
}

// ---- transforms ----
static void testTransforms() {
    {
        // make_projection ortho (type 1).
        gx::Projection e = gx::make_projection({0.5f, -0.25f, 0.125f, 0.75f, 0.3f, 0.6f}, 1);
        gx::Projection want{};
        want[0][0] = 0.5f; want[1][1] = -0.125f; want[0][3] = -0.25f; want[1][3] = -0.75f;
        want[2] = {0, 0, 0.3f, 1.6f}; want[3][3] = 1;
        CHECK(e == want, "make_projection ortho");
        // make_projection persp (type 0).
        e = gx::make_projection({0.5f, -0.25f, 0.125f, 0.75f, 0.3f, 0.6f}, 0);
        want = {};
        want[0][0] = 0.5f; want[1][1] = -0.125f; want[0][2] = -0.25f; want[1][2] = -0.75f;
        want[2] = {0, 0, -0.7f, 0.6f}; want[3][2] = -1;
        CHECK(e == want, "make_projection persp");
        CHECK(throwsError([] { gx::make_projection({0, 0, 0, 0, 0, 0}, 2); }, gx::ErrorCode::layout, 0x8028873Cu, 1, 2), "make_projection tipo invalido");
        CHECK(throwsError([] { gx::make_projection({0, 0, std::nanf(""), 0, 0, 0}, 1); }, gx::ErrorCode::layout, 0x8028873Cu, 6, 0), "make_projection NaN");
    }
    {
        // set_position_matrix / set_normal_matrix riga 61 valida, 62 errore.
        gx::Transforms t;
        gx::PositionMatrix pm{{{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}}};
        gx::set_position_matrix(t, 61, pm);
        bool ok = true;
        for (int r = 0; r < 3; ++r) ok &= t.position_rows[61 + r] == pm[r] && t.loaded_rows[61 + r];
        CHECK(ok, "set_position_matrix riga 61");
        gx::NormalMatrix nm{{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}}};
        gx::set_normal_matrix(t, 61, nm);
        ok = true;
        for (int r = 0; r < 3; ++r) ok &= t.normal_rows[61 + r] == nm[r] && t.loaded_normal_rows[61 + r];
        CHECK(ok, "set_normal_matrix riga 61");
        CHECK(throwsError([&] { gx::set_position_matrix(t, 62, pm); }, gx::ErrorCode::layout, 0x8028882Cu, 61, 62), "set_position_matrix riga 62");
        CHECK(throwsError([&] { gx::set_normal_matrix(t, 62, nm); }, gx::ErrorCode::layout, 0x802888A8u, 61, 62), "set_normal_matrix riga 62");
    }
    {
        // used_rows e validate_draw_rows.
        std::vector<gx::Vertex> vs(3);
        vs[0].position_matrix = 0; vs[1].position_matrix = 63; vs[2].position_matrix = 70;
        CHECK(gx::used_rows(vs) == ((uint64_t(1) << 0) | (uint64_t(1) << 63)), "used_rows clamp a 63");
        gx::Transforms t;
        const uint32_t cs = 0x1234;
        bool threw = false;
        try { gx::validate_draw_rows(t, false, uint64_t(1) << 9, cs); } catch (...) { threw = true; }
        CHECK(!threw, "validate_draw_rows non indicizzato ignora rows");
        CHECK(throwsError([&] { t.current = 9; gx::validate_draw_rows(t, false, 0, cs); }, gx::ErrorCode::layout, cs, 9, 0), "validate non indicizzato riga non caricata");
        CHECK(throwsError([&] { t.current = 62; gx::validate_draw_rows(t, false, 0, cs); }, gx::ErrorCode::layout, cs, 61, 62), "validate non indicizzato riga 62");
        t.current = 0;
        threw = false;
        try { gx::validate_draw_rows(t, true, 1, cs); } catch (...) { threw = true; }
        CHECK(!threw, "validate indicizzato bit0 valido");
        CHECK(throwsError([&] { gx::validate_draw_rows(t, true, uint64_t(1) << 1, cs); }, gx::ErrorCode::layout, cs, 3, 0), "validate indicizzato bit1 richiede bit3");
        CHECK(throwsError([&] { gx::validate_draw_rows(t, true, uint64_t(1) << 9, cs); }, gx::ErrorCode::layout, cs, 9, 0), "validate indicizzato riga 9 non caricata");
        CHECK(throwsError([&] { gx::validate_draw_rows(t, true, uint64_t(1) << 62, cs); }, gx::ErrorCode::layout, cs, 61, 62), "validate indicizzato riga 62");
    }
    {
        // gpu_vertex: normale trasformata, fallback object_normal, indicizzato vs current.
        gx::Transforms t;
        gx::PositionMatrix m0{{{2, 0, 0, 7}, {0, 3, 0, 8}, {0, 0, 4, 9}}};
        gx::NormalMatrix n0{{{2, 0, 0}, {0, 3, 0}, {0, 0, 4}}};
        gx::set_position_matrix(t, 0, m0);
        gx::set_normal_matrix(t, 0, n0);
        gx::Vertex v;
        v.position = {1, 2, 3};
        v.normal = {1, 2, 3, 0, 0, 0, 0, 0, 0};
        v.color[0] = {10, 20, 30, 40};
        v.color[1] = {50, 60, 70, 80};
        v.texcoord[0] = {0.5f, 0.25f};
        v.texcoord[7] = {0.125f, 0.75f};
        v.position_matrix = 0;
        auto g = gx::gpu_vertex(v, t, false, 0x10);
        CHECK(g.position == v.position && g.color == v.color[0] && g.color1 == v.color[1] && g.texcoords == v.texcoord, "gpu_vertex copia campi");
        CHECK(g.normal == (std::array<float, 3>{2, 6, 12}), "gpu_vertex normale trasformata");
        CHECK(g.object_normal == (std::array<float, 3>{1, 2, 3}), "gpu_vertex object_normal invariata");
        bool rowsOk = true;
        for (int r = 0; r < 3; ++r) rowsOk &= g.position_rows[r] == m0[r];
        CHECK(rowsOk, "gpu_vertex position_rows");

        gx::Transforms fallback;
        gx::set_position_matrix(fallback, 30, m0);
        fallback.loaded_normal_rows.reset();
        fallback.current = 30;
        auto gf = gx::gpu_vertex(v, fallback, false, 0x11);
        CHECK(gf.normal == (std::array<float, 3>{1, 2, 3}) && gf.object_normal == (std::array<float, 3>{1, 2, 3}), "gpu_vertex fallback normale non caricata");

        gx::Transforms sel;
        gx::set_position_matrix(sel, 0, m0);
        gx::set_normal_matrix(sel, 0, n0);
        gx::PositionMatrix m12{{{5, 0, 0, 0}, {0, 5, 0, 0}, {0, 0, 5, 0}}};
        gx::NormalMatrix n12{{{7, 0, 0}, {0, 7, 0}, {0, 0, 7}}};
        gx::set_position_matrix(sel, 12, m12);
        gx::set_normal_matrix(sel, 12, n12);
        gx::Vertex vi = v; vi.position_matrix = 12;
        auto gi = gx::gpu_vertex(vi, sel, true, 0x12);
        auto gc = gx::gpu_vertex(vi, sel, false, 0x13);
        CHECK(gi.position_rows[0] == m12[0] && gi.normal == (std::array<float, 3>{7, 14, 21}), "gpu_vertex indicizzato usa riga vertice");
        CHECK(gc.position_rows[0] == m0[0] && gc.normal == (std::array<float, 3>{2, 6, 12}), "gpu_vertex non indicizzato usa current");
        CHECK(throwsError([&] { gx::Vertex bad = v; bad.position_matrix = 62; gx::gpu_vertex(bad, sel, true, 0x14); }, gx::ErrorCode::layout, 0x14, 61, 62), "gpu_vertex riga 62");
        CHECK(throwsError([&] { gx::Vertex bad = v; bad.position_matrix = 9; gx::gpu_vertex(bad, sel, true, 0x15); }, gx::ErrorCode::layout, 0x15, 9, 0), "gpu_vertex riga 9 non caricata");
    }
    {
        // mesh_vertex, fill_palette, sizeof.
        CHECK(sizeof(gx::GpuMeshVertex) == 108, "sizeof GpuMeshVertex");
        gx::Transforms t;
        t.position_rows[5] = {11, 12, 13, 14};
        t.normal_rows[3] = {1, 2, 3};
        t.loaded_normal_rows.set(5); t.loaded_normal_rows.set(40);
        gx::PaletteBlock block{};
        gx::fill_palette(block, t);
        CHECK(block.position == t.position_rows, "fill_palette position rows");
        CHECK(block.normal[3] == (std::array<float, 4>{1, 2, 3, 0}), "fill_palette normal xyz w=0");
        const uint64_t bits = t.loaded_normal_rows.to_ullong();
        CHECK(block.loaded[0] == uint32_t(bits) && block.loaded[1] == uint32_t(bits >> 32) && block.loaded[2] == 0 && block.loaded[3] == 0, "fill_palette loaded");

        gx::Vertex v;
        v.position = {1, 2, 3};
        v.normal = {4, 5, 6, 7, 8, 9, 0, 0, 0};
        v.color[0] = {10, 11, 12, 13};
        v.color[1] = {20, 21, 22, 23};
        v.texcoord[0] = {0.5f, 0.25f}; v.texcoord[7] = {0.125f, 0.75f};
        v.position_matrix = 7;
        v.texture_matrix = {1, 2, 3, 4, 5, 6, 7, 8};
        auto m = gx::mesh_vertex(v);
        CHECK(m.position == v.position && m.color == v.color[0] && m.color1 == v.color[1], "mesh_vertex pos/colori");
        CHECK(m.texcoords == v.texcoord && m.object_normal == (std::array<float, 3>{4, 5, 6}), "mesh_vertex texcoord/normale");
        CHECK(m.row == 7 && m.texture_matrix == v.texture_matrix, "mesh_vertex row/texture_matrix");
    }
}

// ---- vertex decoding ----
static void testDecodeVertices() {
    using Mode = gx::Mode;
    using Type = gx::Type;
    using Color = gx::Color;
    const uint32_t cs = 0x1000;
    const auto sizeOf = [&](const gx::State& st, uint8_t prim, uint8_t vat, uint16_t count) {
        return gx::encoded_draw_size(st, prim, vat, count, cs);
    };
    const auto decode = [&](const gx::State& st, uint8_t vat, uint8_t prim, uint16_t count,
                            std::span<const std::byte> data, const gx::Memory& mem) {
        return gx::decode_vertices(st, vat, prim, count, data, mem, cs);
    };
    const gx::Memory noMem{};
    const std::span<const std::byte> noData{};

    // Validazione primitiva / vat.
    {
        gx::State s;
        // 0x80: almeno 4, multiplo di 4.
        CHECK(sizeOf(s, 0x80, 0, 4) == 0 && sizeOf(s, 0x80, 0, 8) == 0, "prim 0x80 valida");
        CHECK(throwsError([&] { sizeOf(s, 0x80, 0, 3); }, gx::ErrorCode::primitive, cs, 0x80, 3), "prim 0x80 count 3");
        CHECK(throwsError([&] { sizeOf(s, 0x80, 0, 6); }, gx::ErrorCode::primitive, cs, 0x80, 6), "prim 0x80 count 6");
        // 0x90: almeno 3, multiplo di 3.
        CHECK(sizeOf(s, 0x90, 0, 3) == 0 && sizeOf(s, 0x90, 0, 6) == 0, "prim 0x90 valida");
        CHECK(throwsError([&] { sizeOf(s, 0x90, 0, 2); }, gx::ErrorCode::primitive, cs, 0x90, 2), "prim 0x90 count 2");
        CHECK(throwsError([&] { sizeOf(s, 0x90, 0, 4); }, gx::ErrorCode::primitive, cs, 0x90, 4), "prim 0x90 count 4");
        // 0x98/0xA0: almeno 3.
        CHECK(sizeOf(s, 0x98, 0, 3) == 0 && sizeOf(s, 0xA0, 0, 3) == 0, "prim strip/fan valide");
        CHECK(throwsError([&] { sizeOf(s, 0x98, 0, 2); }, gx::ErrorCode::primitive, cs, 0x98, 2), "prim 0x98 count 2");
        CHECK(throwsError([&] { sizeOf(s, 0xA0, 0, 2); }, gx::ErrorCode::primitive, cs, 0xA0, 2), "prim 0xA0 count 2");
        // 0xA8: almeno 2, pari.
        CHECK(sizeOf(s, 0xA8, 0, 2) == 0 && sizeOf(s, 0xA8, 0, 4) == 0, "prim 0xA8 valida");
        CHECK(throwsError([&] { sizeOf(s, 0xA8, 0, 0); }, gx::ErrorCode::primitive, cs, 0xA8, 0), "prim 0xA8 count 0");
        CHECK(throwsError([&] { sizeOf(s, 0xA8, 0, 3); }, gx::ErrorCode::primitive, cs, 0xA8, 3), "prim 0xA8 count 3");
        // 0xB0: almeno 2. 0xB8: almeno 1.
        CHECK(sizeOf(s, 0xB0, 0, 2) == 0, "prim 0xB0 valida");
        CHECK(throwsError([&] { sizeOf(s, 0xB0, 0, 1); }, gx::ErrorCode::primitive, cs, 0xB0, 1), "prim 0xB0 count 1");
        CHECK(sizeOf(s, 0xB8, 0, 1) == 0 && sizeOf(s, 0xB8, 0, 5) == 0, "prim 0xB8 valida");
        CHECK(throwsError([&] { sizeOf(s, 0xB8, 0, 0); }, gx::ErrorCode::primitive, cs, 0xB8, 0), "prim 0xB8 count 0");
        // Primitive sconosciute.
        CHECK(throwsError([&] { sizeOf(s, 0x88, 0, 4); }, gx::ErrorCode::primitive, cs, 0x88, 4), "prim 0x88 sconosciuta");
        CHECK(throwsError([&] { sizeOf(s, 0x78, 0, 4); }, gx::ErrorCode::primitive, cs, 0x78, 4), "prim 0x78 sconosciuta");
        // vat >= 8.
        CHECK(throwsError([&] { sizeOf(s, 0x90, 8, 3); }, gx::ErrorCode::layout, cs, 8, 8), "vat 8");
        CHECK(throwsError([&] { sizeOf(s, 0x90, 255, 3); }, gx::ErrorCode::layout, cs, 8, 255), "vat 255");
    }
    // Stato vuoto: nessun descrittore, vertici di default.
    {
        gx::State s;
        CHECK(sizeOf(s, 0xB8, 0, 3) == 0, "stato vuoto size 0");
        auto v = decode(s, 0, 0xB8, 3, noData, noMem);
        CHECK(v.size() == 3, "stato vuoto 3 vertici");
        bool ok = true;
        for (const auto& x : v) {
            ok &= x.position == std::array<float, 3>{0, 0, 0};
            ok &= x.normal == std::array<float, 9>{0, 0, 0, 0, 0, 0, 0, 0, 0};
            ok &= x.color[0] == std::array<uint8_t, 4>{255, 255, 255, 255};
            ok &= x.color[1] == std::array<uint8_t, 4>{255, 255, 255, 255};
            ok &= x.texture_matrix == std::array<uint8_t, 8>{255, 255, 255, 255, 255, 255, 255, 255};
            ok &= x.position_matrix == 0;
            for (const auto& tc : x.texcoord) ok &= tc == std::array<float, 2>{0, 0};
        }
        CHECK(ok, "stato vuoto valori di default");
    }
    // Descrittori 0..8 diretti: indici matrice.
    {
        gx::State s;
        for (size_t a = 0; a < 9; ++a) s.descriptors[a] = Mode::direct;
        auto b = makeBytes(9);
        put8(b, 0, 5);
        for (size_t i = 0; i < 8; ++i) put8(b, 1 + i, uint8_t(10 + i));
        CHECK(sizeOf(s, 0xB8, 0, 1) == 9, "matrici dirette size 9");
        auto v = decode(s, 0, 0xB8, 1, b, noMem);
        CHECK(v.size() == 1 && v[0].position_matrix == 5, "position_matrix da attr0");
        CHECK(v[0].texture_matrix == (std::array<uint8_t, 8>{10, 11, 12, 13, 14, 15, 16, 17}), "texture_matrix da attr1..8");
    }
    // Posizione diretta (attr9): f32 comps3, f32 comps2.
    {
        gx::State s;
        s.descriptors[9] = Mode::direct;
        auto b = makeBytes(12);
        putFloat(b, 0, 1.5f); putFloat(b, 4, -2.5f); putFloat(b, 8, 3.25f);
        CHECK(sizeOf(s, 0xB8, 0, 1) == 12, "pos f32x3 size 12");
        auto v = decode(s, 0, 0xB8, 1, b, noMem);
        CHECK(v.size() == 1 && v[0].position == (std::array<float, 3>{1.5f, -2.5f, 3.25f}), "pos f32x3 valori");

        s.formats[0][9] = {Type::f32, 2, 0, Color::rgba8, false};
        auto b2 = makeBytes(8);
        putFloat(b2, 0, 4.5f); putFloat(b2, 4, -6.25f);
        CHECK(sizeOf(s, 0xB8, 0, 1) == 8, "pos f32x2 size 8");
        v = decode(s, 0, 0xB8, 1, b2, noMem);
        CHECK(v.size() == 1 && v[0].position == (std::array<float, 3>{4.5f, -6.25f, 0}), "pos f32x2 z=0");
    }
    // Normale diretta (attr10): s16 frazione forzata 14, s8 frazione forzata 6, f32.
    {
        gx::State s;
        s.descriptors[10] = Mode::direct;
        // La frazione nei format viene ignorata: forzata a 14 per s16.
        s.formats[0][10] = {Type::s16, 3, 3, Color::rgba8, false};
        auto b = makeBytes(6);
        put16(b, 0, 0x4000); put16(b, 2, 0xC000); put16(b, 4, 0x2000);
        CHECK(sizeOf(s, 0xB8, 0, 1) == 6, "norm s16x3 size 6");
        auto v = decode(s, 0, 0xB8, 1, b, noMem);
        CHECK(v.size() == 1 && v[0].normal == (std::array<float, 9>{1, -1, 0.5f, 0, 0, 0, 0, 0, 0}), "norm s16x3 frazione 14");

        s.formats[0][10] = {Type::s8, 3, 3, Color::rgba8, false};
        auto b8 = makeBytes(3);
        put8(b8, 0, 0x40); put8(b8, 1, 0xC0); put8(b8, 2, 0x20);
        CHECK(sizeOf(s, 0xB8, 0, 1) == 3, "norm s8x3 size 3");
        v = decode(s, 0, 0xB8, 1, b8, noMem);
        CHECK(v.size() == 1 && v[0].normal == (std::array<float, 9>{1, -1, 0.5f, 0, 0, 0, 0, 0, 0}), "norm s8x3 frazione 6");

        s.formats[0][10] = {Type::f32, 3, 0, Color::rgba8, false};
        auto bf = makeBytes(12);
        putFloat(bf, 0, 1.5f); putFloat(bf, 4, -2.5f); putFloat(bf, 8, 3.25f);
        CHECK(sizeOf(s, 0xB8, 0, 1) == 12, "norm f32x3 size 12");
        v = decode(s, 0, 0xB8, 1, bf, noMem);
        CHECK(v.size() == 1 && v[0].normal == (std::array<float, 9>{1.5f, -2.5f, 3.25f, 0, 0, 0, 0, 0, 0}), "norm f32x3 valori");
    }
    // Colori (attr11 e attr12): tutti e sei i formati.
    {
        struct Case { Color fmt; size_t bytes; std::array<uint8_t, 4> want; };
        const Case cases[] = {
            {Color::rgb565, 2, {255, 130, 0, 255}},
            {Color::rgb8, 3, {18, 52, 171, 255}},
            {Color::rgbx8, 4, {170, 187, 204, 255}},
            {Color::rgba4, 2, {17, 34, 51, 68}},
            {Color::rgba6, 3, {255, 130, 0, 4}},
            {Color::rgba8, 4, {10, 20, 30, 40}},
        };
        for (int slot = 0; slot < 2; ++slot) {
            const size_t attr = 11 + size_t(slot);
            for (const auto& c : cases) {
                gx::State s;
                s.descriptors[attr] = Mode::direct;
                s.formats[0][attr] = {Type::f32, 3, 0, c.fmt, false};
                auto b = makeBytes(c.bytes);
                switch (c.fmt) {
                    case Color::rgb565: put16(b, 0, 0xFC00); break;
                    case Color::rgb8: put8(b, 0, 0x12); put8(b, 1, 0x34); put8(b, 2, 0xAB); break;
                    case Color::rgbx8: put32(b, 0, 0xAABBCCDD); break;
                    case Color::rgba4: put16(b, 0, 0x1234); break;
                    case Color::rgba6: put8(b, 0, 0xFE); put8(b, 1, 0x00); put8(b, 2, 0x01); break;
                    case Color::rgba8: put32(b, 0, 0x0A141E28); break;
                }
                CHECK(sizeOf(s, 0xB8, 0, 1) == c.bytes, "colore size");
                auto v = decode(s, 0, 0xB8, 1, b, noMem);
                const auto white = std::array<uint8_t, 4>{255, 255, 255, 255};
                CHECK(v.size() == 1 && v[0].color[slot] == c.want && v[0].color[1 - slot] == white, "colore decodificato");
            }
        }
    }
    // Texcoord (attr13..20): u8 comps1, s16 comps2, u8 comps2 su attr20.
    {
        gx::State s;
        s.descriptors[13] = Mode::direct;
        s.formats[0][13] = {Type::u8, 1, 8, Color::rgba8, false};
        auto b = makeBytes(1); put8(b, 0, 128);
        auto v = decode(s, 0, 0xB8, 1, b, noMem);
        CHECK(v.size() == 1 && v[0].texcoord[0] == (std::array<float, 2>{0.5f, 0}), "texcoord u8x1 frac8");

        s.formats[0][13] = {Type::s16, 2, 14, Color::rgba8, false};
        auto b2 = makeBytes(4); put16(b2, 0, 0x4000); put16(b2, 2, 0xC000);
        CHECK(sizeOf(s, 0xB8, 0, 1) == 4, "texcoord s16x2 size 4");
        v = decode(s, 0, 0xB8, 1, b2, noMem);
        CHECK(v.size() == 1 && v[0].texcoord[0] == (std::array<float, 2>{1, -1}), "texcoord s16x2 frac14");

        gx::State s20;
        s20.descriptors[20] = Mode::direct;
        s20.formats[0][20] = {Type::u8, 2, 8, Color::rgba8, false};
        auto b3 = makeBytes(2); put8(b3, 0, 128); put8(b3, 1, 64);
        v = decode(s20, 0, 0xB8, 1, b3, noMem);
        CHECK(v.size() == 1 && v[0].texcoord[7] == (std::array<float, 2>{0.5f, 0.25f}) && v[0].texcoord[0] == (std::array<float, 2>{0, 0}), "texcoord attr20 -> slot 7");
    }
    // Indicizzati (index8 e index16) con lettura da mem1/mem2.
    {
        std::vector<std::byte> mem1(0x10000), mem2(0x10000);
        put16(mem1, 0x110, 0x4000); put16(mem1, 0x112, 0xC000); put16(mem1, 0x114, 0x2000);
        put8(mem2, 0x4C, 128); put8(mem2, 0x4D, 64);
        gx::Memory mem{std::span<const std::byte>(mem1), std::span<const std::byte>(mem2), {}};
        gx::State s;
        s.descriptors[10] = Mode::index8;
        s.formats[0][10] = {Type::s16, 3, 0, Color::rgba8, false};
        s.arrays[1] = {0x80000100, 8};
        s.descriptors[13] = Mode::index8;
        s.formats[0][13] = {Type::u8, 2, 8, Color::rgba8, false};
        s.arrays[4] = {0x90000040, 4};
        auto stream = makeBytes(2); put8(stream, 0, 2); put8(stream, 1, 3);
        CHECK(sizeOf(s, 0xB8, 0, 1) == 2, "index8 size 2");
        auto v = decode(s, 0, 0xB8, 1, stream, mem);
        CHECK(v.size() == 1 && v[0].normal == (std::array<float, 9>{1, -1, 0.5f, 0, 0, 0, 0, 0, 0}), "index8 normale da mem1");
        CHECK(v[0].texcoord[0] == (std::array<float, 2>{0.5f, 0.25f}), "index8 texcoord da mem2");

        // index16: due vertici, indici BE16 {0,5} e {5,1}.
        put16(mem1, 0x250, 0x2000); put16(mem1, 0x252, 0xC000); put16(mem1, 0x254, 0x4000);
        put8(mem2, 0x102, 64); put8(mem2, 0x103, 128);
        gx::State s16;
        s16.descriptors[10] = Mode::index16;
        s16.formats[0][10] = {Type::s16, 3, 0, Color::rgba8, false};
        s16.arrays[1] = {0x80000200, 16};
        s16.descriptors[13] = Mode::index16;
        s16.formats[0][13] = {Type::u8, 2, 8, Color::rgba8, false};
        s16.arrays[4] = {0x90000100, 2};
        auto st16 = makeBytes(8);
        put16(st16, 0, 0); put16(st16, 2, 5); put16(st16, 4, 5); put16(st16, 6, 1);
        CHECK(sizeOf(s16, 0xB8, 0, 2) == 8, "index16 size 8 per 2 vertici");
        auto v16 = decode(s16, 0, 0xB8, 2, st16, mem);
        CHECK(v16.size() == 2, "index16 2 vertici");
        CHECK(v16[0].normal[0] == 0 && v16[0].texcoord[0] == (std::array<float, 2>{0, 0}), "index16 vertice 0 (indice 0)");
        CHECK(v16[1].normal == (std::array<float, 9>{0.5f, -1, 1, 0, 0, 0, 0, 0, 0}), "index16 vertice 1 normale");
        CHECK(v16[1].texcoord[0] == (std::array<float, 2>{0.25f, 0.5f}), "index16 vertice 1 texcoord");
    }
    // Errori array_bounds.
    {
        std::vector<std::byte> mem1(0x10000), mem2(0x10000);
        gx::Memory mem{std::span<const std::byte>(mem1), std::span<const std::byte>(mem2), {}};
        const auto makeState = [&](gx::Array arr) {
            gx::State s;
            s.descriptors[10] = Mode::index8;
            s.formats[0][10] = {Type::s16, 3, 0, Color::rgba8, false};
            s.arrays[1] = arr;
            return s;
        };
        auto b0 = makeBytes(1); put8(b0, 0, 0);
        auto b1 = makeBytes(1); put8(b1, 0, 1);
        {
            auto s = makeState({0, 4});
            CHECK(throwsError([&] { decode(s, 0, 0xB8, 1, b0, mem); }, gx::ErrorCode::array_bounds, 0, 6, 4), "array address 0");
        }
        {
            auto s = makeState({0x80000100, 0});
            CHECK(throwsError([&] { decode(s, 0, 0xB8, 1, b0, mem); }, gx::ErrorCode::array_bounds, 0x80000100, 6, 0), "array stride 0");
        }
        {
            auto s = makeState({0xFFFFFFF0, 0x20});
            CHECK(throwsError([&] { decode(s, 0, 0xB8, 1, b1, mem); }, gx::ErrorCode::array_bounds, 0xFFFFFFF0, 6, 0x20), "array overflow 32 bit");
        }
        {
            auto s = makeState({0x20000000, 4});
            CHECK(throwsError([&] { decode(s, 0, 0xB8, 1, b0, mem); }, gx::ErrorCode::array_bounds, 0x20000000, 6, 0), "array alias non valido");
        }
        {
            auto s = makeState({0x8000FFFE, 1});
            CHECK(throwsError([&] { decode(s, 0, 0xB8, 1, b0, mem); }, gx::ErrorCode::array_bounds, 0x8000FFFE, 6, 2), "array lettura fuori range");
        }
    }
    // Stream troncato.
    {
        gx::State s;
        s.descriptors[9] = Mode::direct;
        auto b = makeBytes(23);
        CHECK(throwsError([&] { decode(s, 0, 0xB8, 2, b, noMem); }, gx::ErrorCode::truncated, cs, 24, 23), "stream troncato 23/24");
    }
    // Layout non validi.
    {
        const auto expectLayout = [&](gx::State s, uint32_t addr, size_t rec, const char* what) {
            CHECK(throwsError([&] { sizeOf(s, 0xB8, 0, 1); }, gx::ErrorCode::layout, cs, addr, rec), what);
        };
        {
            gx::State s; s.descriptors[0] = Mode::index8;
            expectLayout(s, 0, 3, "attr0 indicizzato non ammesso");
        }
        {
            gx::State s; s.descriptors[9] = Mode::direct; s.formats[0][9] = {Type::f32, 4, 0, Color::rgba8, false};
            expectLayout(s, 9, 4, "attr9 comps 4");
        }
        {
            gx::State s; s.descriptors[10] = Mode::direct; s.formats[0][10] = {Type::s16, 2, 0, Color::rgba8, false};
            expectLayout(s, 10, 2, "attr10 s16 comps 2");
        }
        {
            gx::State s; s.descriptors[10] = Mode::direct; s.formats[0][10] = {Type::u8, 3, 0, Color::rgba8, false};
            expectLayout(s, 10, 3, "attr10 u8 non ammesso");
        }
        {
            gx::State s; s.descriptors[13] = Mode::direct; s.formats[0][13] = {Type::u8, 3, 8, Color::rgba8, false};
            expectLayout(s, 13, 3, "attr13 comps 3");
        }
        {
            gx::State s; s.descriptors[13] = Mode::direct; s.formats[0][13] = {Type::u8, 2, 32, Color::rgba8, false};
            expectLayout(s, 13, 2, "attr13 frazione 32");
        }
        {
            gx::State s; s.descriptors[10] = Mode::direct; s.formats[0][10] = {Type::s16, 3, 0, Color::rgba8, true};
            expectLayout(s, 10, 3, "attr10 normal_index3 disabilitato");
        }
        {
            gx::State s; s.descriptors[11] = Mode::direct; s.formats[0][11].color = static_cast<Color>(6);
            expectLayout(s, 11, 3, "attr11 colore 6");
        }
        {
            gx::State s; s.descriptors[9] = static_cast<Mode>(4);
            expectLayout(s, 9, 4, "attr9 mode sconosciuto");
        }
    }
}

// ---- indici, scala copie, dati shader ----
static void testIndicesAndCopyScale() {
    const auto run = [](uint8_t prim, uint32_t n) {
        gx::DrawPacket d;
        d.primitive = prim;
        d.vertices.resize(n);
        gx::indices(d);
        return d.indices;
    };
    const auto eq = [](const std::vector<uint32_t>& a, std::initializer_list<uint32_t> b) {
        return a == std::vector<uint32_t>(b);
    };
    CHECK(eq(run(0x80, 4), {0, 1, 2, 0, 2, 3}), "indici quad");
    CHECK(run(0x80, 8) == (std::vector<uint32_t>{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7}), "indici due quad");
    CHECK(eq(run(0x90, 3), {0, 1, 2}), "indici triangolo");
    CHECK(eq(run(0x98, 4), {0, 1, 2, 2, 1, 3}), "indici triangle strip 4");
    CHECK(eq(run(0x98, 5), {0, 1, 2, 2, 1, 3, 2, 3, 4}), "indici triangle strip 5");
    CHECK(eq(run(0xA0, 4), {0, 1, 2, 0, 2, 3}), "indici triangle fan");
    CHECK(eq(run(0xA8, 4), {0, 1, 2, 3}), "indici lines");
    CHECK(eq(run(0xB0, 4), {0, 1, 1, 2, 2, 3}), "indici line strip");
    CHECK(eq(run(0xB8, 3), {0, 1, 2}), "indici points");
    CHECK(run(0x90, 0).empty() && run(0x80, 0).empty(), "indici vuoti");

    {
        gx::DrawPacket d;
        CHECK(gx::copy_scale_words(d, 2.f, 0.5f) == (std::array<uint32_t, 3>{}), "copy_scale_words nessuna texture");
        auto tex = std::make_shared<gx::TexturePixels>();
        d.texture = tex;
        auto w = gx::copy_scale_words(d, 2.f, 0.5f);
        CHECK(w == (std::array<uint32_t, 3>{}), "copy_scale_words texture su CPU");
        tex->gpu_only = true;
        w = gx::copy_scale_words(d, 2.f, 0.5f);
        CHECK(w[0] == std::bit_cast<uint32_t>(2.f) && w[1] == std::bit_cast<uint32_t>(0.5f) && w[2] == 1u, "copy_scale_words texture gpu_only");
        auto map = std::make_shared<gx::TexturePixels>();
        map->gpu_only = true;
        d.texture_maps[3] = map;
        w = gx::copy_scale_words(d, 2.f, 0.5f);
        CHECK(w[0] == std::bit_cast<uint32_t>(2.f) && w[1] == std::bit_cast<uint32_t>(0.5f) && w[2] == 0x11u, "copy_scale_words texture+mappa 3");
        d.texture_maps[3].reset();
        d.texture.reset();
        d.texture_maps[6] = map;
        w = gx::copy_scale_words(d, 1.f, 1.f);
        CHECK(w[2] == (2u << 6), "copy_scale_words solo mappa 7");
        CHECK(gx::kCopyScaleFogWord == 5, "kCopyScaleFogWord == 5");
    }
}

static bool isLowerHex(std::string_view s) {
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

static void testShaderData() {
    struct Blob { const char* name; std::string_view hex; size_t chars; };
    const Blob blobs[] = {
        {"kSmokeDx12VertHex", gxr::shaders::kSmokeDx12VertHex(), 49608},
        {"kSmokeDx12FragHex", gxr::shaders::kSmokeDx12FragHex(), 374992},
        {"kSmokeDx11VertHex", gxr::shaders::kSmokeDx11VertHex(), 54760},
        {"kSmokeLogicDx12FragHex", gxr::shaders::kSmokeLogicDx12FragHex(), 375280},
        {"kBlitDx12VertHex", gxr::shaders::kBlitDx12VertHex(), 7400},
        {"kBlitDx12FragHex", gxr::shaders::kBlitDx12FragHex(), 9224},
    };
    bool shapeOk = true, prefixOk = true, lenOk = true;
    for (const auto& b : blobs) {
        shapeOk &= !b.hex.empty() && b.hex.size() % 2 == 0 && isLowerHex(b.hex);
        prefixOk &= b.hex.starts_with("44584243");
        lenOk &= b.hex.size() == b.chars;
    }
    CHECK(shapeOk, "blob shader: hex minuscolo e pari");
    CHECK(prefixOk, "blob shader: iniziano con DXBC (44584243)");
    CHECK(lenOk, "blob shader: lunghezze esatte");
    CHECK(gxr::shaders::from_hex("4458") == (std::vector<char>{'D', 'X'}), "from_hex 4458");
    CHECK(gxr::shaders::from_hex("44584243") == (std::vector<char>{'D', 'X', 'B', 'C'}), "from_hex DXBC");

    const auto spec = gxr::shaders::kSmokeSpecHlsl();
    CHECK(spec.size() == 50527, "kSmokeSpecHlsl size 50527");
    CHECK(spec.find("UC_TEV(") != std::string_view::npos, "kSmokeSpecHlsl contiene UC_TEV(");
    CHECK(spec.find("dcl_indexrange") == std::string_view::npos, "kSmokeSpecHlsl senza dcl_indexrange");
    CHECK(spec.find("v[") == std::string_view::npos, "kSmokeSpecHlsl senza v[");

    gxr::TevWords words{};
    words[0] = 1; words[1] = 0xE4E4E4E4u; words[2] = 0x88FFFu; words[3] = 0x88070u; words[4] = 0x40u;
    std::string want = "static const uint uc_tev[67]={";
    for (size_t i = 0; i < words.size(); ++i) {
        if (i) want += ',';
        want += std::to_string(words[i]);
        want += 'u';
    }
    want += "};\n#define UC_TEV(i) uc_tev[i]\n";
    const std::string prelude = gxr::TevShaders::prelude(words);
    CHECK(prelude == want, "TevShaders::prelude esatto");

    {
        gxr::TevShaders shaders({}, true);
        CHECK(shaders.available() && shaders.blocking(), "TevShaders blocking disponibile");
        const gxr::TevShaders::Entry* e = shaders.get(0, words);
        CHECK(e != nullptr && e->code != nullptr && e->code->size() >= 4, "TevShaders::get compila variante 0");
        CHECK(e && e->code && e->code->size() >= 4 && std::memcmp(e->code->data(), "DXBC", 4) == 0, "bytecode PS inizia con DXBC");
        CHECK(shaders.get(1, words) == nullptr, "TevShaders variante 1 assente");
        CHECK(shaders.compiled() == 1 && shaders.pending() == 0, "TevShaders compiled 1 pending 0");
        const gxr::TevShaders::Entry* again = shaders.get(0, words);
        CHECK(again == e, "TevShaders cache hit");
    }
}

// ---- bridge: hook diretti con renderer non inizializzato ----
static bool logContains(const std::vector<std::string>& logs, std::string_view needle) {
    for (const auto& line : logs) if (line.find(needle) != std::string::npos) return true;
    return false;
}

static void testBridgeHooks() {
    GXCommandProcessor gx;
    gxr::D3D12Renderer renderer;
    std::vector<std::string> logs;
    GxD3d12Bridge bridge(gx, renderer, [&](const std::string& m) { logs.push_back(m); });
    const auto stats = [&] { return bridge.stats(); };
    gx.vcdLo[0] = 0x2200;
    gx.vatA[0] = 0x14009;

    auto data48 = makeBytes(48);
    const auto* p48 = reinterpret_cast<const uint8_t*>(data48.data());
    CHECK(!bridge.gxUsed(), "gxUsed falso senza attivita' GX");
    CHECK(!bridge.presentRawXfb(p48, 2, 2), "presentRawXfb rifiutato senza renderer");
    CHECK(stats().rawPresents == 0, "nessuna presentazione raw senza renderer");
    CHECK(bridge.OnRawDraw(0x90, 0, 3, p48, data48.size()), "OnRawDraw ritorna true");
    CHECK(bridge.gxUsed(), "gxUsed vero dopo OnRawDraw");
    CHECK(!bridge.presentRawXfb(p48, 2, 2), "presentRawXfb disattivato con attivita' GX");
    {
        auto st = stats();
        CHECK(st.draws == 1 && st.vertices == 3 && st.pendingDraws == 1 && st.drawErrors == 0, "primo draw accodato");
        CHECK(logs.empty(), "nessun log dopo il primo draw");
    }

    auto data16 = makeBytes(16);
    CHECK(bridge.OnRawDraw(0xB8, 0, 1, reinterpret_cast<const uint8_t*>(data16.data()), data16.size()), "OnRawDraw primitiva non supportata ritorna true");
    {
        auto st = stats();
        CHECK(st.skippedPrimitives == 1 && st.draws == 1 && st.pendingDraws == 1, "primitiva 0xB8 saltata");
        CHECK(logContains(logs, "skipping unsupported primitive"), "log primitiva saltata");
    }

    CHECK(bridge.OnRawDraw(0x90, 0, 3, p48, 8), "OnRawDraw troncato ritorna true");
    {
        auto st = stats();
        CHECK(st.drawErrors == 1 && st.draws == 1 && st.pendingDraws == 1, "draw troncato conta errore");
        CHECK(logContains(logs, "draw error"), "log draw error");
    }

    auto data64 = makeBytes(64);
    CHECK(bridge.OnRawDraw(0x88, 0, 4, reinterpret_cast<const uint8_t*>(data64.data()), data64.size()), "OnRawDraw 0x88 alias quad");
    {
        auto st = stats();
        CHECK(st.draws == 2 && st.vertices == 7 && st.pendingDraws == 2 && st.drawErrors == 1, "quad alias accodato");
    }

    // Proiezione non finita (quad 2D della HOME overlay): draw scartato senza errore.
    bridge.OnRawXf(0x1020, 0x7FC00000);
    CHECK(bridge.OnRawDraw(0x88, 0, 4, reinterpret_cast<const uint8_t*>(data64.data()), data64.size()), "OnRawDraw proiezione NaN ritorna true");
    {
        auto st = stats();
        CHECK(st.skippedPrimitives == 2 && st.draws == 2 && st.pendingDraws == 2 && st.drawErrors == 1, "proiezione NaN saltata senza errore");
    }
    bridge.OnRawXf(0x1020, 0);

    // EFB copy con renderer non inizializzato: errore e pending ripristinati.
    CHECK(bridge.OnRawEFBCopy(0), "OnRawEFBCopy ritorna true");
    {
        auto st = stats();
        CHECK(st.copyErrors == 1 && st.packets == 0 && st.presents == 0 && st.copies == 0 && st.pendingDraws == 2, "copia senza renderer: errore e pending intatti");
        CHECK(logContains(logs, "EFB copy error: DirectX renderer is not initialized"), "log copia renderer non inizializzato");
    }

    // Copia depth: conversione non ancora implementata.
    bridge.OnRawBp(0x43, 3);
    CHECK(bridge.OnRawEFBCopy(0), "OnRawEFBCopy depth ritorna true");
    {
        auto st = stats();
        CHECK(st.copyErrors == 2 && st.pendingDraws == 2 && st.packets == 0, "copia depth: errore e pending intatti");
        CHECK(logContains(logs, "depth EFB copy conversion pending"), "log copia depth");
    }

    // Maschera BP 0xFE: scrive solo i bit selezionati del registro.
    bridge.OnRawBp(0x43, 1);
    bridge.OnRawBp(0xFE, 0xFC);
    bridge.OnRawBp(0x43, 3);
    CHECK(bridge.OnRawEFBCopy(0), "OnRawEFBCopy mascherato ritorna true");
    {
        auto st = stats();
        CHECK(st.copyErrors == 3 && st.pendingDraws == 2, "maschera BP preserva formato 1 (non depth)");
        CHECK(!logs.empty() && logs.back().find("DirectX renderer is not initialized") != std::string::npos, "log copia mascherata non depth");
    }
    bridge.OnRawBp(0x43, 3);
    CHECK(bridge.OnRawEFBCopy(0), "OnRawEFBCopy depth dopo maschera");
    {
        auto st = stats();
        CHECK(st.copyErrors == 4 && st.pendingDraws == 2, "maschera BP ripristinata");
        CHECK(!logs.empty() && logs.back().find("depth EFB copy conversion pending") != std::string::npos, "log depth dopo maschera");
    }

    // Palette fuori dalla memoria guest -> palette load error.
    bridge.OnRawBp(0x64, 0xFFFFFF);
    bridge.OnRawBp(0x65, 1u << 10);
    {
        auto st = stats();
        CHECK(st.paletteErrors == 1, "errore caricamento palette");
        CHECK(logContains(logs, "palette load error"), "log palette load error");
        CHECK(logContains(logs, "expected 32, received 0"), "dettaglio errore palette");
    }

    // Copia verso texture (format 6 = RGBA) con renderer non inizializzato.
    bridge.OnRawBp(0x49, 0);
    bridge.OnRawBp(0x4A, (479u << 10) | 639u);
    bridge.OnRawBp(0x43, 1);
    bridge.OnRawBp(0x52, 0x60);
    CHECK(bridge.OnRawEFBCopy(0x60), "OnRawEFBCopy texture ritorna true");
    {
        auto st = stats();
        CHECK(st.copyErrors == 5 && st.pendingDraws == 2 && st.packets == 0 && st.presents == 0 && st.copies == 0, "copia texture: errore e pending intatti");
        CHECK(!logs.empty() && logs.back().find("DirectX renderer is not initialized") != std::string::npos, "log copia texture");
        CHECK(st.textureDecodes == 0 && st.textureHits == 0 && st.textureEvictions == 0, "nessuna texture decodificata");
    }
    CHECK(bridge.lastOutputSerial() == 0, "nessun output serial");
    CHECK(!bridge.captureOutput().has_value(), "captureOutput nullopt senza renderer");
    CHECK(bridge.rendererStats().presentations == 0, "renderer stats presentations 0");
}

// ---- FIFO raw sink ----
struct RecordingSink final : RawGxSink {
    struct DrawRec { uint8_t prim, vat; uint16_t count; std::vector<uint8_t> bytes; };
    std::vector<std::pair<uint8_t, uint32_t>> bps;
    std::vector<std::pair<uint16_t, uint32_t>> xfs;
    std::vector<DrawRec> draws;
    std::vector<uint32_t> copies;
    bool claimDraw = true;
    bool claimCopy = true;
    void OnRawBp(uint8_t reg, uint32_t val) override { bps.emplace_back(reg, val); }
    void OnRawXf(uint16_t addr, uint32_t val) override { xfs.emplace_back(addr, val); }
    bool OnRawDraw(uint8_t primType, uint8_t vtxFmt, uint16_t vtxCount, const uint8_t* data, size_t byteSize) override {
        draws.push_back({primType, vtxFmt, vtxCount, std::vector<uint8_t>(data, data + byteSize)});
        return claimDraw;
    }
    bool OnRawEFBCopy(uint32_t val) override { copies.push_back(val); return claimCopy; }
};

struct FifoBuilder {
    std::vector<uint8_t> bytes;
    void u8(uint8_t v) { bytes.push_back(v); }
    void u16(uint16_t v) { bytes.push_back(uint8_t(v >> 8)); bytes.push_back(uint8_t(v)); }
    void u32(uint32_t v) { u16(uint16_t(v >> 16)); u16(uint16_t(v)); }
    void cp(uint8_t reg, uint32_t val) { u8(0x08); u8(reg); u32(val); }
    void xf(uint16_t addr, std::span<const uint32_t> vals) {
        u8(0x10); u16(uint16_t(vals.size() - 1)); u16(addr);
        for (uint32_t v : vals) u32(v);
    }
    void xfIndexed(uint16_t index, uint16_t info) { u8(0x20); u16(index); u16(info); }
    void bp(uint8_t reg, uint32_t val) {
        u8(0x61); u8(reg); u8(uint8_t(val >> 16)); u8(uint8_t(val >> 8)); u8(uint8_t(val));
    }
    void draw(uint8_t prim, uint8_t vat, uint16_t count, const std::vector<uint8_t>& vertexBytes) {
        u8(uint8_t(prim | vat)); u16(count); bytes.insert(bytes.end(), vertexBytes.begin(), vertexBytes.end());
    }
    void push(GXCommandProcessor& gx) {
        size_t off = 0;
        while (off < bytes.size()) {
            const size_t n = std::min<size_t>(bytes.size() - off, 1 + (off % 7));
            gx.PushData(bytes.data() + off, n);
            off += n;
        }
        bytes.clear();
    }
};

static void testFifoRawSink() {
    GXCommandProcessor gx;
    RecordingSink sink;
    gx.SetRawSink(&sink);
    std::vector<uint8_t> mem1(0x10000, 0), mem2(0x10000, 0);
    std::vector<std::pair<uint32_t, std::string>> xfbCalls;
    gx.BindMemory(mem1.data(), mem1.size(), mem2.data(), mem2.size(),
                  [&](uint32_t addr, const char* name) { xfbCalls.emplace_back(addr, std::string(name)); });
    FifoBuilder f;
    const auto bits = [](float v) { return std::bit_cast<uint32_t>(v); };

    // CP: VCD broadcast, VAT, indici matrice pos/tex.
    const uint32_t cp30 = 5u | (10u << 6) | (11u << 12) | (12u << 18) | (13u << 24);
    const uint32_t cp40 = 14u | (15u << 6) | (16u << 12) | (17u << 18);
    f.cp(0x50, 0x2200);
    f.cp(0x60, 0);
    f.cp(0x70, 0x14009);
    f.cp(0x30, cp30);
    f.cp(0x40, cp40);
    f.push(gx);
    {
        bool vcdOk = true;
        for (int i = 0; i < 8; ++i) vcdOk &= gx.vcdLo[i] == 0x2200u && gx.vcdHi[i] == 0u;
        CHECK(vcdOk, "CP 0x50/0x60 broadcast vcdLo/vcdHi");
        CHECK(gx.vatA[0] == 0x14009u, "CP 0x70 vatA[0]");
        CHECK(gx.curPosMtxIdx == 5, "CP 0x30 pos matrix index");
        CHECK(gx.curTexMtxIdx[0] == 10 && gx.curTexMtxIdx[1] == 11 && gx.curTexMtxIdx[2] == 12 && gx.curTexMtxIdx[3] == 13, "CP 0x30 tex matrix 0..3");
        CHECK(gx.curTexMtxIdx[4] == 14 && gx.curTexMtxIdx[5] == 15 && gx.curTexMtxIdx[6] == 16 && gx.curTexMtxIdx[7] == 17, "CP 0x40 tex matrix 4..7");
    }

    // XF: 12 word matrice identita' a addr 20, registri diretti e registri speciali.
    std::array<uint32_t, 12> ident{};
    ident[0] = bits(1.f); ident[5] = bits(1.f); ident[10] = bits(1.f);
    f.xf(20, ident);
    f.xf(0x10, std::array<uint32_t, 2>{0x11111111u, 0x22222222u});
    f.xf(0x101A, std::array<uint32_t, 1>{bits(123.5f)});
    f.xf(0x1020, std::array<uint32_t, 1>{bits(0.25f)});
    f.push(gx);
    {
        CHECK(gx.xfMem[20] == bits(1.f) && gx.xfMem[25] == bits(1.f) && gx.xfMem[30] == bits(1.f) && gx.xfMem[21] == 0, "XF addr 20: identita' in xfMem");
        bool xfOk = sink.xfs.size() == 16;
        if (xfOk) {
            for (size_t i = 0; i < 12; ++i) xfOk &= sink.xfs[i].first == 20 + i && sink.xfs[i].second == ident[i];
            xfOk &= sink.xfs[12] == std::pair<uint16_t, uint32_t>{0x10, 0x11111111u};
            xfOk &= sink.xfs[13] == std::pair<uint16_t, uint32_t>{0x11, 0x22222222u};
            xfOk &= sink.xfs[14] == std::pair<uint16_t, uint32_t>{0x101A, bits(123.5f)};
            xfOk &= sink.xfs[15] == std::pair<uint16_t, uint32_t>{0x1020, bits(0.25f)};
        }
        CHECK(xfOk, "XF: 12 righe + registri diretti inoltrati al sink");
        CHECK(gx.xfMem[0x10] == 0x11111111u && gx.xfMem[0x11] == 0x22222222u, "XF diretto aggiorna xfMem");
        CHECK(gx.vpHalfW == 123.5f, "XF 0x101A vpHalfW");
        CHECK(gx.projParams[0] == 0.25f, "XF 0x1020 projParams[0]");
    }

    // XF matrix-indexed (cmd 0x20) da mem1.
    f.cp(0xAC, 0x80000100);
    f.cp(0xBC, 16);
    f.push(gx);
    mem1[0x120] = 0xDE; mem1[0x121] = 0xAD; mem1[0x122] = 0xBE; mem1[0x123] = 0xEF;
    const size_t xfBefore = sink.xfs.size();
    f.xfIndexed(2, 0x0050);
    f.push(gx);
    {
        CHECK(gx.arrayBase[12] == 0x80000100u && gx.arrayStride[12] == 16u, "CP 0xAC/0xBC array 12");
        CHECK(gx.xfMem[0x50] == 0xDEADBEEFu, "XF matrix indexed aggiorna xfMem[0x50]");
        CHECK(sink.xfs.size() == xfBefore + 1 && sink.xfs.back() == (std::pair<uint16_t, uint32_t>{0x50, 0xDEADBEEFu}), "XF matrix indexed inoltrato al sink");
    }

    // BP: specchio rawBp e inoltro al sink.
    f.bp(0x41, 0x123456);
    f.push(gx);
    {
        CHECK(!sink.bps.empty() && sink.bps.back() == (std::pair<uint8_t, uint32_t>{0x41, 0x123456u}), "BP inoltrato al sink");
        CHECK(gx.rawBp[0x41] == 0x123456u && gx.rawBpWritten[0x41] != 0, "BP rawBp/rawBpWritten");
    }

    // Draw: claimDraw=true non tocca il percorso CPU; claimDraw=false accoda e PE_FINISH fa flush.
    const uint64_t flushes0 = g_Prof.gxFlushes;
    std::vector<uint8_t> pattern(48);
    for (size_t i = 0; i < pattern.size(); ++i) pattern[i] = uint8_t(i * 7 + 3);
    sink.claimDraw = true;
    f.draw(0x90, 0, 3, pattern);
    f.bp(0x45, 0);
    f.push(gx);
    {
        CHECK(sink.draws.size() == 1, "draw inoltrato al sink");
        bool ok = sink.draws.size() == 1 && sink.draws[0].prim == 0x90 && sink.draws[0].vat == 0 &&
                  sink.draws[0].count == 3 && sink.draws[0].bytes == pattern;
        CHECK(ok, "draw: primitiva/vat/count/byte fedeli");
        CHECK(g_Prof.gxFlushes == flushes0, "claimDraw=true: nessun flush CPU");
    }

    // Fallback CPU: triangolo a schermo intero con colori opachi.
    auto appendFloat = [](std::vector<uint8_t>& v, float x) {
        const uint32_t b = std::bit_cast<uint32_t>(x);
        v.push_back(uint8_t(b >> 24)); v.push_back(uint8_t(b >> 16)); v.push_back(uint8_t(b >> 8)); v.push_back(uint8_t(b));
    };
    const float positions[3][3] = {{0, 0, 0}, {640, 0, 0}, {0, 480, 0}};
    const uint8_t colors[3][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}};
    std::vector<uint8_t> tri;
    for (int i = 0; i < 3; ++i) {
        for (int c = 0; c < 3; ++c) appendFloat(tri, positions[i][c]);
        tri.insert(tri.end(), colors[i], colors[i] + 4);
    }
    CHECK(tri.size() == 48, "stream triangolo 48 byte");
    sink.claimDraw = false;
    f.draw(0x90, 0, 3, tri);
    f.bp(0x45, 0);
    f.push(gx);
    {
        CHECK(sink.draws.size() == 2 && sink.draws[1].bytes == tri, "secondo draw inoltrato comunque al sink");
        CHECK(g_Prof.gxFlushes == flushes0 + 1, "claimDraw=false + PE_FINISH: un flush CPU");
    }

    // Copia EFB/XFB: dst address, callback XFB e conteggio.
    const uint64_t xfb0 = g_Prof.xfbCount.load();
    sink.claimCopy = true;
    f.bp(0x4B, 0x123);
    f.bp(0x52, 1u << 14);
    f.push(gx);
    {
        CHECK(gx.xfbCopyDstAddr == 0x2460u, "BP 0x4B dst address << 5");
        CHECK(sink.copies.size() == 1 && sink.copies[0] == (1u << 14), "copia XFB inoltrata al sink");
        CHECK(xfbCalls.size() == 1 && xfbCalls[0].first == 0x2460u && xfbCalls[0].second == "GX_CopyDisp", "callback onXfbCopy");
        CHECK(g_Prof.xfbCount.load() == xfb0 + 1, "xfbCount incrementato");
    }
    f.bp(0x4B, 0);
    f.bp(0x52, 1u << 14);
    f.push(gx);
    {
        CHECK(gx.xfbCopyDstAddr == 0u, "BP 0x4B dst 0");
        CHECK(sink.copies.size() == 2, "seconda copia inoltrata al sink");
        CHECK(xfbCalls.size() == 1 && g_Prof.xfbCount.load() == xfb0 + 1, "dst 0: nessun callback/xfbCount");
    }
    f.bp(0x4B, 0x10);
    f.bp(0x52, 0);
    f.push(gx);
    {
        CHECK(gx.xfbCopyDstAddr == 0x200u, "BP 0x4B dst 0x200");
        CHECK(sink.copies.size() == 3 && sink.copies.back() == 0u, "terza copia inoltrata al sink");
        CHECK(xfbCalls.size() == 1 && g_Prof.xfbCount.load() == xfb0 + 1, "val 0 (no XFB): nessun callback/xfbCount");
    }
}

// === PART5 ===
// ---- GPU D3D12: conversione pixel-format delle copie EFB ----
static HWND createHiddenTestWindow() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MakeWiiGreatAgainGxD3d12Test";
    RegisterClassW(&wc); // gia' registrata in-process: irrilevante
    return CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 128, 72, nullptr, nullptr, wc.hInstance, nullptr);
}

struct CopyScenario {
    const char* name;
    std::array<uint8_t, 4> clear;
    gx::TextureChannels channels;
    uint8_t flags;
    std::array<int, 4> expected;
};

static bool pixelNear(const gxr::RenderPixels& img, uint32_t x, uint32_t y, const std::array<int, 4>& want, int tol) {
    const size_t off = (size_t(y) * img.width + x) * 4;
    if (off + 4 > img.rgba.size()) return false;
    for (size_t i = 0; i < 4; ++i)
        if (std::abs(int(img.rgba[off + i]) - want[i]) > tol) return false;
    return true;
}

static int testGpuCopies() {
    HWND hwnd = createHiddenTestWindow();
    if (!hwnd) {
        std::printf("SKIP: finestra nascosta non creabile (errore %lu)\n", GetLastError());
        return 77;
    }
    _putenv_s("UC_DX_SPEC_SYNC", "1");
    gxr::D3D12Renderer renderer;
    try {
        renderer.initialize(hwnd, 128, 72, 0.5, 16.0 / 9.0);
    } catch (const std::exception& error) {
        std::printf("SKIP: D3D12 non disponibile: %s\n", error.what());
        _putenv_s("UC_DX_SPEC_SYNC", "");
        DestroyWindow(hwnd);
        return 77;
    }

    const CopyScenario scenarios[] = {
        {"RGBA RGB8_Z24 alpha forzato a 1", {78, 200, 100, 0}, gx::TextureChannels::rgba, gx::kCopyFlagEfb, {78, 200, 100, 255}},
        {"RGBA RGBA6 quantizzato", {78, 200, 100, 130}, gx::TextureChannels::rgba, uint8_t(gx::kCopyFlagEfb | gx::kCopyFlagAlpha), {77, 203, 101, 130}},
        {"alpha_intensity RGBA6", {78, 200, 100, 130}, gx::TextureChannels::alpha_intensity, uint8_t(gx::kCopyFlagEfb | gx::kCopyFlagAlpha), {130, 130, 130, 130}},
        {"r8 RGB8_Z24", {78, 200, 100, 0}, gx::TextureChannels::r8, gx::kCopyFlagEfb, {78, 78, 78, 78}},
        {"r8 intensita' RGB8_Z24", {78, 200, 100, 0}, gx::TextureChannels::r8, uint8_t(gx::kCopyFlagEfb | gx::kCopyFlagIntensity), {146, 146, 146, 146}},
        {"rgb5a3 RGBA6", {78, 200, 100, 130}, gx::TextureChannels::rgb5a3, uint8_t(gx::kCopyFlagEfb | gx::kCopyFlagAlpha), {68, 204, 102, 146}},
    };
    uint64_t serial = 0;
    for (const auto& sc : scenarios) {
        const std::string label = std::string("copia EFB: ") + sc.name;
        try {
            auto target = std::make_shared<gx::TexturePixels>();
            target->gpu_only = true;
            target->channels = sc.channels;
            target->copy_flags = sc.flags;
            uint32_t levelWidth = 640, levelHeight = 480;
            for (int level = 0; level < 10; ++level) {
                target->levels.push_back({levelWidth, levelHeight, {}});
                levelWidth = std::max(1u, levelWidth / 2);
                levelHeight = std::max(1u, levelHeight / 2);
            }

            // 1. Riempie l'EFB con il colore di clear dello scenario.
            gx::FramePacket clearPacket;
            clearPacket.serial = ++serial;
            clearPacket.present = false;
            clearPacket.clear_only = true;
            clearPacket.clear_after_copy = true;
            clearPacket.clear_color = sc.clear;
            clearPacket.clear_depth = 0xFFFFFF;
            CHECK(renderer.render(clearPacket, false), (label + ": render clear").c_str());

            // 2. Copia EFB -> texture GPU-only con il formato canale dello scenario.
            gx::FramePacket copyPacket;
            copyPacket.serial = ++serial;
            copyPacket.present = false;
            copyPacket.clear_after_copy = false;
            copyPacket.clear_depth = 0xFFFFFF;
            copyPacket.texture_copy = gx::TextureCopy{{0, 0, 640, 480}, target};
            CHECK(renderer.render(copyPacket, false), (label + ": render copia").c_str());

            // 3. Azzera l'EFB (il draw non fa clear e deve coprire tutto lo schermo).
            gx::FramePacket resetPacket;
            resetPacket.serial = ++serial;
            resetPacket.present = false;
            resetPacket.clear_only = true;
            resetPacket.clear_after_copy = true;
            resetPacket.clear_color = {0, 0, 0, 0};
            resetPacket.clear_depth = 0xFFFFFF;
            CHECK(renderer.render(resetPacket, false), (label + ": render reset nero").c_str());

            // 4. Quad a schermo intero che campiona la texture copiata con TEV pass-through.
            gx::FramePacket drawPacket;
            drawPacket.serial = ++serial;
            drawPacket.present = false;
            drawPacket.clear_after_copy = false;
            drawPacket.clear_depth = 0xFFFFFF;
            gx::DrawPacket draw;
            draw.callsite = 0;
            draw.primitive = 0x90;
            draw.state = gx::State{};
            const std::array<std::array<float, 3>, 4> positions{{{-1, -1, 0.5f}, {1, -1, 0.5f}, {1, 1, 0.5f}, {-1, 1, 0.5f}}};
            const std::array<std::array<float, 2>, 4> uvs{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
            for (size_t i = 0; i < 4; ++i) {
                gx::Vertex v;
                v.position = positions[i];
                v.texcoord[0] = uvs[i];
                v.color = {{{255, 255, 255, 255}, {255, 255, 255, 255}}};
                v.position_matrix = 0;
                v.texture_matrix.fill(255);
                draw.vertices.push_back(v);
            }
            draw.indices = {0, 1, 2, 0, 2, 3};
            draw.transforms = gx::Transforms{};
            draw.texture = target;
            draw.texture_maps.fill(nullptr);
            draw.material.stages = 1;
            draw.material.indirect_order = 0;
            draw.material.swaps = {0xE4, 0xE4, 0xE4, 0xE4};
            draw.material.stage[0] = gx::TevStage{0x88FFFu, 0x88070u, 0x40u, 0u, 0u};
            draw.uniforms = gx::DrawUniform{};
            draw.texture_bank = nullptr;
            draw.blend = gx::BlendState{0, 1, 0, 3, true, true};
            draw.texture_wrap.fill(0);
            drawPacket.draws.push_back(std::move(draw));
            CHECK(renderer.render(drawPacket, false), (label + ": render draw").c_str());

            const gxr::RenderPixels shot = renderer.capture(drawPacket.serial, true);
            CHECK(shot.width == 640 && shot.height == 480 && shot.rgba.size() == size_t(640) * 480 * 4,
                  (label + ": capture EFB 640x480 RGBA8").c_str());
            const bool center = pixelNear(shot, 320, 240, sc.expected, 1);
            const bool corner = pixelNear(shot, 100, 100, sc.expected, 1);
            if (!center || !corner) {
                const size_t off = (size_t(240) * shot.width + 320) * 4;
                if (off + 4 <= shot.rgba.size())
                    std::printf("  %s: centro=(%u,%u,%u,%u) atteso=(%d,%d,%d,%d)\n", sc.name,
                                shot.rgba[off], shot.rgba[off + 1], shot.rgba[off + 2], shot.rgba[off + 3],
                                sc.expected[0], sc.expected[1], sc.expected[2], sc.expected[3]);
            }
            CHECK(center && corner, label.c_str());
        } catch (const std::exception& error) {
            ++g_Fail;
            std::printf("FAIL scenario '%s': %s\n", sc.name, error.what());
        }
    }
    // GXSetTexCopySrc non fa bounds-check: origine oltre l'EFB accettata (campionamento con clamp).
    try {
        auto target = std::make_shared<gx::TexturePixels>();
        target->gpu_only = true;
        target->channels = gx::TextureChannels::rgba;
        target->copy_flags = uint8_t(gx::kCopyFlagEfb | gx::kCopyFlagAlpha);
        target->levels.push_back({16, 16, {}});
        gx::FramePacket copyPacket;
        copyPacket.serial = ++serial;
        copyPacket.present = false;
        copyPacket.clear_after_copy = false;
        copyPacket.clear_depth = 0xFFFFFF;
        copyPacket.texture_copy = gx::TextureCopy{{700, 600, 640, 480}, target};
        CHECK(renderer.render(copyPacket, false), "copia EFB con origine oltre 640x480 accettata");
    } catch (const std::exception& error) {
        ++g_Fail;
        std::printf("FAIL copia EFB OOB: %s\n", error.what());
    }
    CHECK(renderer.stats().presentations == 0, "nessuna presentazione nei frame di test");
    renderer.shutdown();
    _putenv_s("UC_DX_SPEC_SYNC", "");
    DestroyWindow(hwnd);
    return 0;
}

// ---- epoch di pagina guest per la cache texture ----
static void testGuestPageEpochs() {
    const uint32_t p0 = g_GuestPageEpoch[5], n0 = g_GuestPageEpoch[6];
    TouchGuestAddress(0x80005000u, 4u); // alias MEM1 -> pagina 5
    CHECK(g_GuestPageEpoch[5] == p0 + 1 && g_GuestPageEpoch[6] == n0, "TouchGuestAddress MEM1 alias tocca solo la pagina giusta");

    const uint32_t m1 = g_GuestPageEpoch[kGuestMem1Pages + 3], m2 = g_GuestPageEpoch[kGuestMem1Pages + 4];
    TouchGuestAddress(0x90003000u, 8u); // alias MEM2 -> pagina 32768 + 3
    CHECK(g_GuestPageEpoch[kGuestMem1Pages + 3] == m1 + 1 && g_GuestPageEpoch[kGuestMem1Pages + 4] == m2,
          "TouchGuestAddress MEM2 alias mappa su MEM2");

    const uint32_t a = g_GuestPageEpoch[10], b = g_GuestPageEpoch[11], c = g_GuestPageEpoch[12];
    TouchMem1(10u * kGuestPageSize + kGuestPageSize - 2u, 4u);
    CHECK(g_GuestPageEpoch[10] == a + 1 && g_GuestPageEpoch[11] == b + 1 && g_GuestPageEpoch[12] == c,
          "TouchMem1 a cavallo di pagina tocca entrambe");

    const uint32_t last = g_GuestPageEpoch[kGuestMem1Pages - 1];
    TouchMem1(kGuestMem1Size - 4u, 16u); // clamp all'ultima pagina, nessun OOB
    CHECK(g_GuestPageEpoch[kGuestMem1Pages - 1] == last + 1, "TouchMem1 clamp sull'ultima pagina");

    uint32_t first = 0, count = 0;
    CHECK(GuestTexturePageRange(0x00002000u, 0x2000u, first, count) && first == 2 && count == 2,
          "GuestTexturePageRange MEM1 multi-pagina");
    CHECK(GuestTexturePageRange(0x10001000u, 0x1000u, first, count) && first == kGuestMem1Pages + 1 && count == 1,
          "GuestTexturePageRange MEM2");
    CHECK(!GuestTexturePageRange(0x20000000u, 0x100u, first, count), "GuestTexturePageRange locked cache non mappata");
    CHECK(!GuestTexturePageRange(kGuestMem1Size - 8u, 16u, first, count), "GuestTexturePageRange oltre fine MEM1");
    CHECK(!GuestTexturePageRange(0x10000000u + kGuestMem2Size - 8u, 16u, first, count), "GuestTexturePageRange oltre fine MEM2");
}

// ---- frame pacing: scala tempo guest dal lavoro CPU per frame ----
static void testFramePacing() {
    using namespace WiiPort;
    const double T = kGuestFrameBudgetSec;
    const double NaN = std::numeric_limits<double>::quiet_NaN();
    CHECK(PacingTargetScale(0.0) == 1.0, "pacing: lavoro nullo -> scala 1");
    CHECK(PacingTargetScale(T * 0.5) == 1.0, "pacing: sotto budget -> scala 1");
    CHECK(PacingTargetScale(T) == 1.0, "pacing: esattamente al budget -> scala 1");
    CHECK(PacingTargetScale(T * 1.5) == 1.0, "pacing: deadband sotto 2x budget -> scala 1");
    CHECK(PacingTargetScale(2.0 * T) == 1.0, "pacing: esattamente 2x budget -> scala 1");
    CHECK(std::fabs(PacingTargetScale(T * 4.0) - 0.25) < 1e-12, "pacing: 4x budget -> scala 0.25");
    CHECK(std::fabs(PacingTargetScale(0.069) - T / 0.069) < 1e-12, "pacing: 69 ms -> T/69ms");
    CHECK(PacingTargetScale(1000.0) == kMinTimeScale, "pacing: lavoro enorme -> floor kMinTimeScale");
    CHECK(PacingTargetScale(NaN) == 1.0, "pacing: NaN -> scala 1");
    CHECK(PacingTargetScale(-1.0) == 1.0, "pacing: negativo -> scala 1");
    CHECK(PacingTargetScale(std::numeric_limits<double>::infinity()) == kMinTimeScale, "pacing: infinito -> floor");

    // Attacco immediato quando il target scende sotto la scala attuale.
    CHECK(std::fabs(PacingNextScale(1.0, T * 4.0) - 0.25) < 1e-12, "pacing: attacco immediato");
    CHECK(std::fabs(PacingNextScale(0.5, T * 4.0) - 0.25) < 1e-12, "pacing: attacco da scala intermedia");
    CHECK(PacingNextScale(1.0, 1000.0) == kMinTimeScale, "pacing: attacco al floor");
    // Rilascio rapido (x2) quando il lavoro e' sotto budget.
    double s = kMinTimeScale;
    for (double want : {0.1, 0.2, 0.4, 0.8, 1.0}) {
        s = PacingNextScale(s, 0.0);
        CHECK(std::fabs(s - want) < 1e-12, "pacing: rilascio rapido x2");
    }
    // Rilascio lento (x1.25) quando il lavoro e' tra budget e soglia.
    s = PacingNextScale(0.4, T * 1.5);
    CHECK(std::fabs(s - 0.5) < 1e-12, "pacing: rilascio lento in deadband");
    // Il rilascio non supera il target di attacco.
    s = PacingNextScale(0.32, T * 4.0);
    CHECK(std::fabs(s - 0.25) < 1e-12, "pacing: attacco con target sotto corrente");
    s = PacingNextScale(0.05, T * 4.0); // target 0.25 > 0.05, lavoro > T -> x1.25
    CHECK(std::fabs(s - 0.0625) < 1e-12, "pacing: rilascio lento verso target");
    CHECK(PacingNextScale(0.42, NaN) == 0.42, "pacing: NaN mantiene scala attuale");
    CHECK(PacingNextScale(0.42, -1.0) == 0.42, "pacing: negativo mantiene scala attuale");

    g_WiiTimeScale.store(1.0, std::memory_order_relaxed);
    FramePacer pacer;
    pacer.OnPresent(); // calibra (spin ~5 ms)
    pacer.OnPresent(); // intervallo minimo -> scala 1
    CHECK(pacer.lastScale() == 1.0, "pacing: FramePacer dopo lavoro minimo resta a scala 1");
    CHECK(g_WiiTimeScale.load(std::memory_order_relaxed) == 1.0, "pacing: g_WiiTimeScale aggiornata a 1");
    g_WiiTimeScale.store(1.0, std::memory_order_relaxed);
}

int main() {
    testTextures();
    testTransforms();
    testDecodeVertices();
    testIndicesAndCopyScale();
    testShaderData();
    testBridgeHooks();
    testFifoRawSink();
    testGuestPageEpochs();
    testFramePacing();
    if (g_Fail) {
        std::printf("CPU/bridge/FIFO: %d controlli, %d falliti\n", g_Checks, g_Fail);
        return 1;
    }
    std::printf("CPU/bridge/FIFO: %d controlli superati\n", g_Checks);
    const int gpu = testGpuCopies();
    if (gpu == 77) {
        std::printf("SKIP: test GPU D3D12 saltato (nessun device disponibile)\n");
        return 77;
    }
    if (g_Fail) {
        std::printf("Totale: %d controlli, %d falliti\n", g_Checks, g_Fail);
        return 1;
    }
    std::printf("Totale: %d controlli superati\n", g_Checks);
    return 0;
}
