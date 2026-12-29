#pragma once
// Ported from ReUC-Recomp (Resident Evil: The Umbrella Chronicles native port),
// https://github.com/... commit d5b1cc6dd7b72499a075814f61c52c39cec92f74,
// renderer/gx_*.{h,cpp}, render_scale.h, native_viewport.h, decal_bias.h,
// copy_scale.h, render_pixels.h. Original code is GPL-3.0; see LICENSE.reuc-recomp.
// Trimmed for WiiRecomp: header-only, std::allocator instead of PoolAllocator,
// no mesh cache/scene prompts/overlay/RT machinery.
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace gx {
template<class T>
class Shared {
public:
    Shared() : block_(default_block()) {}
    Shared(const T& value) : block_(std::make_shared<const T>(value)) {}
    Shared(std::shared_ptr<const T> block) : block_(std::move(block)) {}
    Shared& operator=(const T& value) { block_=std::make_shared<const T>(value); return *this; }
    const T* operator->() const { return block_.get(); }
    const T& operator*() const { return *block_; }
    operator const T&() const { return *block_; }
    const std::shared_ptr<const T>& block() const { return block_; }
    T& edit() {
        if (block_.use_count()!=1 || block_==default_block()) block_=std::make_shared<const T>(*block_);
        return const_cast<T&>(*block_);
    }
private:
    static const std::shared_ptr<const T>& default_block() { static const T value; static const std::shared_ptr<const T> block(std::shared_ptr<void>(), &value); return block; }
    std::shared_ptr<const T> block_;
};
template<class T>
const Shared<T>& share(Shared<T>& cache, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (std::memcmp(&*cache, &value, sizeof(T))!=0) cache=value;
    return cache;
}

// ---- textures (gx_textures) ----
inline bool same_bytes(std::span<const std::byte> a, std::span<const std::byte> b) { return a.size()==b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size())==0); }
enum class TextureFormat : uint8_t { i4=0, i8=1, ia4=2, ia8=3, rgb565=4, rgb5a3=5, rgba8=6, c4=8, c8=9, c14x2=10, cmpr=14 };
enum class PaletteFormat : uint8_t { ia8, rgb565, rgb5a3 };
struct PaletteView { PaletteFormat format=PaletteFormat::ia8; std::span<const std::byte> bytes; };
enum class TextureErrorCode { descriptor, unsupported, truncated };
struct TextureError : std::runtime_error {
    TextureError(TextureErrorCode code, const char* message) : std::runtime_error(message), code(code) {}
    TextureErrorCode code;
};
struct TextureDesc { uint32_t width=0, height=0; TextureFormat format=TextureFormat::rgba8; uint8_t levels=1; };
struct TextureLevel { uint32_t width, height; std::vector<uint8_t> rgba; };
// WiiRecomp extension: extra channels cover the remaining GX EFB copy formats
// (ReUC-Recomp only emits rgba, alpha_intensity and rgb565).
enum class TextureChannels : uint8_t {
    rgba, alpha_intensity, rgb565,
    r4, r8, ra4, ra8, rgb5a3, g8, b8, rg8, gb8
};
inline constexpr uint8_t kCopyFlagIntensity = 1; // CopyTex intensity flag (val bit 15)
inline constexpr uint8_t kCopyFlagAlpha = 2;     // EFB pixel format RGBA6 (alpha kept, channels 6-bit)
inline constexpr uint8_t kCopyFlagEfb = 4;       // Source is EFB: apply pixel-format conversion on copy
struct TextureJob {
    std::mutex mutex; std::condition_variable ready; std::atomic<bool> done{false}; std::exception_ptr error;
    void finish(std::exception_ptr failure) { { std::lock_guard lock(mutex); error=std::move(failure); done.store(true, std::memory_order_release); } ready.notify_all(); }
};
struct TexturePixels {
    std::vector<TextureLevel> levels; bool gpu_only=false; TextureChannels channels=TextureChannels::rgba;
    uint8_t copy_flags=0;
    bool bc7=false; uint32_t guest_width=0, guest_height=0;
    uint32_t desc_width=0, desc_height=0;
    std::shared_ptr<TextureJob> job;
    uint32_t guest_address=0;
    void wait() const {
        if (!job || job->done.load(std::memory_order_acquire)) { if (job && job->error) std::rethrow_exception(job->error); return; }
        std::unique_lock lock(job->mutex); job->ready.wait(lock, [&] { return job->done.load(std::memory_order_acquire); });
        if (job->error) std::rethrow_exception(job->error);
    }
};
namespace texture_detail {
using Pixel=std::array<uint8_t,4>;
struct Tile { uint32_t width, height; size_t bytes; };
inline Tile tile_for(TextureFormat format) {
    switch (format) {
    case TextureFormat::i4: case TextureFormat::c4: case TextureFormat::cmpr: return {8,8,32};
    case TextureFormat::i8: case TextureFormat::c8: case TextureFormat::ia4: return {8,4,32};
    case TextureFormat::ia8: case TextureFormat::c14x2: case TextureFormat::rgb565: case TextureFormat::rgb5a3: return {4,4,32};
    case TextureFormat::rgba8: return {4,4,64};
    }
    throw TextureError(TextureErrorCode::unsupported,"unsupported GX texture format");
}
inline uint8_t expand5(unsigned v) { return uint8_t((v<<3)|(v>>2)); }
inline uint8_t expand6(unsigned v) { return uint8_t((v<<2)|(v>>4)); }
inline Pixel rgb565(uint16_t word) { return {expand5(word>>11),expand6((word>>5)&63),expand5(word&31),255}; }
inline Pixel rgb5a3(uint16_t word) {
    if (word&0x8000) return {expand5((word>>10)&31),expand5((word>>5)&31),expand5(word&31),255};
    const unsigned a=word>>12;
    return {uint8_t(((word>>8)&15)*17),uint8_t(((word>>4)&15)*17),uint8_t((word&15)*17),uint8_t((a<<5)|(a<<2)|(a>>1))};
}
inline uint8_t byte(std::span<const std::byte> data,size_t offset) { return std::to_integer<uint8_t>(data[offset]); }
inline uint16_t word(std::span<const std::byte> data,size_t offset) { return uint16_t((unsigned(byte(data,offset))<<8)|byte(data,offset+1)); }
inline Pixel texel(TextureFormat format,std::span<const std::byte> tile,uint32_t x,uint32_t y,PaletteView palette) {
    switch (format) {
    case TextureFormat::c4: case TextureFormat::c8: case TextureFormat::c14x2: {
        size_t index;
        if (format==TextureFormat::c4) index=(byte(tile,(y*8+x)/2)>>((x&1)?0:4))&15;
        else if (format==TextureFormat::c8) index=byte(tile,y*8+x);
        else index=word(tile,(y*4+x)*2)&0x3FFF;
        if (index>=palette.bytes.size()/2) throw TextureError(TextureErrorCode::truncated,"GX palette index exceeds loaded palette");
        const auto value=word(palette.bytes,index*2);
        switch (palette.format) {
        case PaletteFormat::ia8: { const auto i=uint8_t(value); return {i,i,i,uint8_t(value>>8)}; }
        case PaletteFormat::rgb565: return rgb565(value);
        case PaletteFormat::rgb5a3: return rgb5a3(value);
        }
        throw TextureError(TextureErrorCode::unsupported,"unsupported GX palette format");
    }
    case TextureFormat::i4: { const size_t index=y*8+x; const uint8_t v=uint8_t(((byte(tile,index/2)>>((index&1)?0:4))&15)*17); return {v,v,v,v}; }
    case TextureFormat::i8: { const uint8_t v=byte(tile,y*8+x); return {v,v,v,v}; }
    case TextureFormat::ia4: { const uint8_t v=byte(tile,y*8+x),i=uint8_t((v&15)*17); return {i,i,i,uint8_t((v>>4)*17)}; }
    case TextureFormat::ia8: { const size_t offset=(y*4+x)*2; const uint8_t i=byte(tile,offset+1); return {i,i,i,byte(tile,offset)}; }
    case TextureFormat::rgb565: return rgb565(word(tile,(y*4+x)*2));
    case TextureFormat::rgb5a3: return rgb5a3(word(tile,(y*4+x)*2));
    case TextureFormat::rgba8: { const size_t offset=(y*4+x)*2; return {byte(tile,offset+1),byte(tile,offset+32),byte(tile,offset+33),byte(tile,offset)}; }
    case TextureFormat::cmpr: {
        const size_t block=((y/4)*2+x/4)*8;
        const uint16_t a=word(tile,block),b=word(tile,block+2);
        const unsigned select=(byte(tile,block+4+y%4)>>(6-2*(x%4)))&3;
        const Pixel first=rgb565(a),second=rgb565(b);
        if (select==0) return first;
        if (select==1) return second;
        Pixel out{0,0,0,255};
        for (size_t channel=0;channel<3;++channel) {
            if (a>b) { const unsigned weight=select==2?5:3; out[channel]=uint8_t((first[channel]*weight+second[channel]*(8-weight))/8); }
            else out[channel]=uint8_t((unsigned(first[channel])+second[channel])/2);
        }
        if (a<=b && select==3) out[3]=0;
        return out;
    }
    }
    throw TextureError(TextureErrorCode::unsupported,"unsupported GX texture format");
}
inline size_t level_size(uint32_t width,uint32_t height,Tile tile) { return size_t((width+tile.width-1)/tile.width)*((height+tile.height-1)/tile.height)*tile.bytes; }
} // namespace texture_detail

inline size_t encoded_texture_size(const TextureDesc& desc) {
    if (!desc.width || !desc.height || desc.width>1024 || desc.height>1024 || !desc.levels)
        throw TextureError(TextureErrorCode::descriptor,"invalid GX texture extent or mip count");
    const auto tile=texture_detail::tile_for(desc.format);
    unsigned max_levels=1;
    for (uint32_t dimension=std::max(desc.width,desc.height);dimension>1;dimension>>=1) ++max_levels;
    if (desc.levels>max_levels) throw TextureError(TextureErrorCode::descriptor,"GX mip chain extends past 1x1");
    uint32_t width=desc.width,height=desc.height; size_t required=0;
    for (unsigned level=0;level<desc.levels;++level) {
        required+=texture_detail::level_size(width,height,tile);
        width=std::max(1u,width/2); height=std::max(1u,height/2);
    }
    return required;
}
inline TexturePixels decode_texture(const TextureDesc& desc,std::span<const std::byte> pixels,PaletteView palette={}) {
    const size_t required=encoded_texture_size(desc);
    if (pixels.size()<required) throw TextureError(TextureErrorCode::truncated,"truncated GX texture mip chain");
    const auto tile=texture_detail::tile_for(desc.format);
    TexturePixels result; result.levels.reserve(desc.levels);
    uint32_t width=desc.width,height=desc.height; size_t offset=0;
    for (unsigned level=0;level<desc.levels;++level) {
        TextureLevel output{width,height,std::vector<uint8_t>(size_t(width)*height*4)};
        for (uint32_t top=0;top<height;top+=tile.height)
            for (uint32_t left=0;left<width;left+=tile.width) {
                const auto encoded=pixels.subspan(offset,tile.bytes); offset+=tile.bytes;
                for (uint32_t y=0;y<std::min(tile.height,height-top);++y)
                    for (uint32_t x=0;x<std::min(tile.width,width-left);++x) {
                        const auto value=texture_detail::texel(desc.format,encoded,x,y,palette);
                        const size_t target=(size_t(top+y)*width+left+x)*4;
                        std::copy(value.begin(),value.end(),output.rgba.begin()+target);
                    }
            }
        result.levels.push_back(std::move(output));
        width=std::max(1u,width/2); height=std::max(1u,height/2);
    }
    return result;
}

// ---- transforms ----
using Projection=std::array<std::array<float,4>,4>;
using PositionMatrix=std::array<std::array<float,4>,3>;
using NormalMatrix=std::array<std::array<float,3>,3>;
struct Transforms {
    Projection projection{{{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}}};
    std::array<std::array<float,4>,64> position_rows{{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};
    std::bitset<64> loaded_rows{7};
    uint32_t current=0;
    std::array<std::array<float,3>,64> normal_rows{{{1,0,0},{0,1,0},{0,0,1}}};
    std::bitset<64> loaded_normal_rows{7};
};
struct GpuVertex {
    std::array<float,3> position;
    std::array<uint8_t,4> color;
    PositionMatrix position_rows;
    std::array<std::array<float,2>,8> texcoords;
    std::array<float,3> normal;
    std::array<uint8_t,4> color1;
    std::array<float,3> object_normal;
};
struct Vertex;
struct GpuMeshVertex {
    std::array<float,3> position;
    std::array<uint8_t,4> color;
    std::array<std::array<float,2>,8> texcoords;
    std::array<float,3> object_normal;
    std::array<uint8_t,4> color1;
    uint32_t row;
    std::array<uint8_t,8> texture_matrix;
};
static_assert(sizeof(GpuMeshVertex)==108);
struct alignas(16) PaletteBlock {
    std::array<std::array<float,4>,64> position;
    std::array<std::array<float,4>,64> normal;
    std::array<uint32_t,4> loaded;
};
static_assert(sizeof(PaletteBlock)==2064);
inline GpuMeshVertex mesh_vertex(const Vertex& vertex);
inline void fill_palette(PaletteBlock& block,const Transforms& transforms) {
    block.position=transforms.position_rows;
    for (size_t i=0;i<64;++i) block.normal[i]={transforms.normal_rows[i][0],transforms.normal_rows[i][1],transforms.normal_rows[i][2],0};
    block.loaded={uint32_t(transforms.loaded_normal_rows.to_ullong()),uint32_t(transforms.loaded_normal_rows.to_ullong()>>32),0,0};
}
inline uint64_t used_rows(std::span<const Vertex> vertices);
inline void validate_draw_rows(const Transforms& transforms,bool indexed,uint64_t rows,uint32_t callsite);

// ---- materials / uniforms ----
struct TevStage { uint32_t color=0,alpha=0,order=0,konst=0,indirect=0; };
struct TevMaterial { uint32_t stages=0,indirect_order=0; std::array<uint8_t,4> swaps{}; std::array<TevStage,16> stage{}; };
struct LightUniform { std::array<float,4> color{},cosine{1,0,0,0},distance{1,0,0,0},position{},direction{0,0,-1,0}; };
struct alignas(16) DrawUniform {
    std::array<std::array<float,4>,4> registers{};
    std::array<std::array<float,4>,4> konst{{{1,1,1,1},{1,1,1,1},{1,1,1,1},{1,1,1,1}}};
    std::array<std::array<float,4>,24> tex_rows{};
    std::array<uint32_t,8> tex_gens{};
    std::array<uint32_t,8> tex_posts{};
    std::array<std::array<float,4>,24> post_rows{};
    std::array<uint32_t,4> pixel{0x3F0000,0,0,2};
    std::array<LightUniform,8> lights;
    std::array<std::array<float,4>,2> materials{{{1,1,1,1},{1,1,1,1}}},ambient{};
    std::array<uint32_t,4> channels{1,1,1,1};
    std::array<uint32_t,8> fog{};
    std::array<uint32_t,12> indirect{};
    std::array<uint32_t,16> ind_cmd{};
    DrawUniform() {
        for (size_t i=0;i<8;++i) {
            tex_gens[i]=uint32_t(5+i)<<7;
            for (size_t row=0;row<3;++row) { tex_rows[i*3+row]={}; tex_rows[i*3+row][row]=1; post_rows[i*3+row]={}; post_rows[i*3+row][row]=1; }
        }
    }
};
static_assert(sizeof(DrawUniform)==1840);
struct TextureBank {
    std::array<std::array<float,4>,126*3> rows;
    TextureBank() { for (size_t i=0;i<rows.size();++i) rows[i]={float(i%3==0),float(i%3==1),float(i%3==2),0}; }
    bool operator==(const TextureBank&) const=default;
};

// ---- vertices/state ----
enum class Mode : uint8_t { none, direct, index8, index16 };
enum class Type : uint8_t { u8, s8, u16, s16, f32 };
enum class Color : uint8_t { rgb565, rgb8, rgbx8, rgba4, rgba6, rgba8 };
enum class ErrorCode { layout, primitive, sequence, truncated, array_bounds, producer, canceled };
struct Format;
namespace detail {
inline std::string describe(ErrorCode code,uint32_t address,size_t expected,size_t received) {
    char text[160];
    std::snprintf(text,sizeof text,"GX error %u at %08X: expected %zu, received %zu",unsigned(code),address,expected,received);
    return text;
}
inline size_t scalar_size(Type type) {
    switch (type) { case Type::u8: case Type::s8: return 1; case Type::u16: case Type::s16: return 2; case Type::f32: return 4; }
    return 0;
}
inline size_t color_size(Color color) {
    switch (color) { case Color::rgb565: case Color::rgba4: return 2; case Color::rgb8: case Color::rgba6: return 3; case Color::rgbx8: case Color::rgba8: return 4; }
    return 0;
}
inline size_t data_size(size_t attr,const Format& fmt);
inline uint32_t be(std::span<const std::byte> data) { uint32_t value=0; for (auto b:data) value=(value<<8)|std::to_integer<uint8_t>(b); return value; }
} // namespace detail
struct Error : std::runtime_error {
    Error(ErrorCode code,uint32_t address,size_t expected,size_t received)
        : std::runtime_error(detail::describe(code,address,expected,received)), code(code), address(address), expected(expected), received(received) {}
    ErrorCode code; uint32_t address; size_t expected, received;
};
struct Format { Type type=Type::f32; uint8_t components=3, fraction=0; Color color=Color::rgba8; bool normal_index3=false; bool operator==(const Format&) const=default; };
struct Array { uint32_t address=0; uint8_t stride=0; bool operator==(const Array&) const=default; };
struct State {
    uint8_t cull=0;
    std::array<Mode,21> descriptors{};
    std::array<std::array<Format,21>,8> formats{};
    std::array<Array,16> arrays{};
    std::optional<std::array<float,6>> viewport;
    std::optional<std::array<int32_t,4>> scissor;
};
inline bool has_texture_matrix_index(const State& state) {
    for (size_t a=1;a<9;++a) if (state.descriptors[a]!=Mode::none) return true;
    return false;
}
inline size_t detail::data_size(size_t attr,const Format& fmt) {
    if (attr<9) return 1;
    if (attr==11 || attr==12) return color_size(fmt.color);
    return scalar_size(fmt.type)*fmt.components;
}
struct Memory {
    std::span<const std::byte> mem1,mem2,locked_cache;
    std::span<const std::byte> read(uint32_t address,size_t size) const {
        uint32_t alias=address>>28;
        if (alias!=0 && alias!=1 && alias!=8 && alias!=9 && alias!=12 && alias!=13 && alias!=14)
            throw Error(ErrorCode::array_bounds,address,size,0);
        uint32_t physical=address&0x3FFFFFFF;
        std::span<const std::byte> region; uint32_t base=0;
        if (physical<0x10000000) region=mem1;
        else if (physical<0x20000000) { region=mem2; base=0x10000000; }
        else if (physical<0x20004000) { region=locked_cache; base=0x20000000; }
        size_t offset=physical-base;
        if (offset>region.size() || size>region.size()-offset)
            throw Error(ErrorCode::array_bounds,address,size,offset>region.size()?0:region.size()-offset);
        return region.subspan(offset,size);
    }
};
inline size_t encoded_draw_size(const State& state,uint8_t primitive,uint8_t vat,uint16_t count,uint32_t callsite) {
    bool valid=false;
    switch (primitive) {
    case 0x80: valid=count>=4 && count%4==0; break;
    case 0x90: valid=count>=3 && count%3==0; break;
    case 0x98: case 0xA0: valid=count>=3; break;
    case 0xA8: valid=count>=2 && count%2==0; break;
    case 0xB0: valid=count>=2; break;
    case 0xB8: valid=count>=1; break;
    }
    if (!valid) throw Error(ErrorCode::primitive,callsite,primitive,count);
    if (vat>=8) throw Error(ErrorCode::layout,callsite,8,vat);
    // WiiRecomp port adaptation: retail GX FIFOs may omit POS/color0 descriptors (hardware
    // supplies the default white vertex color); decode_vertices leaves Vertex::color[0] white.
    size_t vertex_size=0;
    for (size_t a=0;a<state.descriptors.size();++a) {
        Mode mode=state.descriptors[a];
        if (mode==Mode::none) continue;
        const Format& fmt=state.formats[vat][a];
        bool format_ok=true;
        if (a<9) format_ok=mode==Mode::direct;
        else if (a==11 || a==12) format_ok=detail::color_size(fmt.color)!=0;
        else {
            format_ok=detail::scalar_size(fmt.type)!=0 && fmt.fraction<=31;
            if (a==9) format_ok&=fmt.components==2 || fmt.components==3;
            else if (a==10) format_ok&=(fmt.components==3 || fmt.components==9) && (fmt.type==Type::s8 || fmt.type==Type::s16 || fmt.type==Type::f32);
            else format_ok&=fmt.components==1 || fmt.components==2;
        }
        // shortcut: NBT3 array offsets need DOL/resource evidence before enabling this format.
        if (fmt.normal_index3) format_ok=false;
        if (!format_ok) throw Error(ErrorCode::layout,callsite,a,fmt.components);
        switch (mode) {
        case Mode::direct: vertex_size+=detail::data_size(a,fmt); break;
        case Mode::index8: vertex_size+=fmt.normal_index3?3:1; break;
        case Mode::index16: vertex_size+=fmt.normal_index3?6:2; break;
        default: throw Error(ErrorCode::layout,callsite,a,unsigned(mode));
        }
    }
    return vertex_size*count;
}
struct Vertex {
    std::array<float,3> position{};
    std::array<float,9> normal{};
    std::array<std::array<uint8_t,4>,2> color{{{255,255,255,255},{255,255,255,255}}};
    std::array<std::array<float,2>,8> texcoord{};
    uint8_t position_matrix=0;
    std::array<uint8_t,8> texture_matrix{255,255,255,255,255,255,255,255};
};
struct BlendState { uint8_t mode=0,source=1,destination=0,logic=3; bool color_write=true,alpha_write=true; };
struct TextureCopy { std::array<uint32_t,4> source{0,0,640,480}; std::shared_ptr<const TexturePixels> target; };
struct DrawPacket {
    uint32_t callsite=0;
    uint8_t primitive=0,vat=0;
    Shared<State> state;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    Shared<Transforms> transforms;
    std::shared_ptr<const TexturePixels> texture;
    std::array<std::shared_ptr<const TexturePixels>,7> texture_maps;
    TevMaterial material;
    Shared<DrawUniform> uniforms;
    std::shared_ptr<const TextureBank> texture_bank;
    BlendState blend;
    std::array<uint8_t,8> texture_wrap{};
    std::span<const Vertex> vertex_view() const { return vertices; }
    std::span<const uint32_t> index_view() const { return indices; }
};
using DrawQueue=std::deque<DrawPacket>;
struct FramePacket {
    uint64_t serial=0;
    DrawQueue draws;
    bool present=true;
    bool clear_after_copy=true;
    std::array<uint8_t,4> clear_color{16,32,64,255};
    uint32_t clear_depth=0xFFFFFF,xfb=0;
    std::optional<TextureCopy> texture_copy;
    std::array<uint32_t,4> display_source{0,0,640,480};
    bool black_output=false;
    bool clear_only=false;
};

// ---- transforms impl ----
inline Projection make_projection(const std::array<float,6>& p,uint32_t type) {
    if (type>1) throw Error(ErrorCode::layout,0x8028873C,1,type);
    for (float value:p) if (!std::isfinite(value)) throw Error(ErrorCode::layout,0x8028873C,6,0);
    Projection result{};
    result[0][0]=p[0]; result[1][1]=-p[2];
    if (type==1) { result[0][3]=p[1]; result[1][3]=-p[3]; result[2]={0,0,p[4],p[5]+1}; result[3][3]=1; }
    else { result[0][2]=p[1]; result[1][2]=-p[3]; result[2]={0,0,p[4]-1,p[5]}; result[3][2]=-1; }
    return result;
}
inline void set_position_matrix(Transforms& transforms,uint32_t row,const PositionMatrix& matrix) {
    if (row>61) throw Error(ErrorCode::layout,0x8028882C,61,row);
    for (size_t i=0;i<3;++i) { transforms.position_rows[row+i]=matrix[i]; transforms.loaded_rows.set(row+i); }
}
inline void set_normal_matrix(Transforms& transforms,uint32_t row,const NormalMatrix& matrix) {
    if (row>61) throw Error(ErrorCode::layout,0x802888A8,61,row);
    for (size_t i=0;i<3;++i) { transforms.normal_rows[row+i]=matrix[i]; transforms.loaded_normal_rows.set(row+i); }
}
inline GpuMeshVertex mesh_vertex(const Vertex& vertex) {
    GpuMeshVertex result;
    result.position=vertex.position; result.color=vertex.color[0]; result.texcoords=vertex.texcoord;
    result.object_normal={vertex.normal[0],vertex.normal[1],vertex.normal[2]};
    result.color1=vertex.color[1]; result.row=vertex.position_matrix; result.texture_matrix=vertex.texture_matrix;
    return result;
}
inline uint64_t used_rows(std::span<const Vertex> vertices) {
    uint64_t rows=0;
    for (const auto& vertex:vertices) rows|=uint64_t(1)<<std::min<uint32_t>(vertex.position_matrix,63);
    return rows;
}
inline void validate_draw_rows(const Transforms& transforms,bool indexed,uint64_t rows,uint32_t callsite) {
    const uint64_t loaded=transforms.loaded_rows.to_ullong();
    if (!indexed) {
        const uint32_t row=transforms.current;
        if (row<=61 && (((uint64_t(7)<<row)&~loaded)==0)) return;
        if (row>61) throw Error(ErrorCode::layout,callsite,61,row);
        for (size_t i=0;i<3;++i) if (!transforms.loaded_rows[row+i]) throw Error(ErrorCode::layout,callsite,row+i,0);
        return;
    }
    if ((rows>>62)==0) {
        // Every indexed vertex needs its row and the two following rows loaded.
        const uint64_t need=rows|(rows<<1)|(rows<<2);
        if ((need&~loaded)==0) return;
    }
    const auto check=[&](uint32_t row) {
        if (row>61) throw Error(ErrorCode::layout,callsite,61,row);
        for (size_t i=0;i<3;++i) if (!transforms.loaded_rows[row+i]) throw Error(ErrorCode::layout,callsite,row+i,0);
    };
    for (uint32_t row=0;row<64;++row) if (rows&(uint64_t(1)<<row)) check(row);
}
inline GpuVertex gpu_vertex(const Vertex& vertex,const Transforms& transforms,bool indexed,uint32_t callsite) {
    const uint32_t row=indexed ? vertex.position_matrix : transforms.current;
    if (row>61) throw Error(ErrorCode::layout,callsite,61,row);
    for (size_t i=0;i<3;++i) if (!transforms.loaded_rows[row+i]) throw Error(ErrorCode::layout,callsite,row+i,0);
    GpuVertex result{vertex.position,vertex.color[0],{transforms.position_rows[row],transforms.position_rows[row+1],transforms.position_rows[row+2]},vertex.texcoord};
    result.normal=result.object_normal={vertex.normal[0],vertex.normal[1],vertex.normal[2]};
    const auto normal_row=row&31;
    if (transforms.loaded_normal_rows[normal_row] && transforms.loaded_normal_rows[normal_row+1] && transforms.loaded_normal_rows[normal_row+2]) {
        for (size_t i=0;i<3;++i) {
            const auto& values=transforms.normal_rows[normal_row+i];
            result.normal[i]=values[0]*vertex.normal[0]+values[1]*vertex.normal[1]+values[2]*vertex.normal[2];
        }
    }
    result.color1=vertex.color[1];
    return result;
}

// ---- vertex decoding (decode_texture-style, from gx_vertices.cpp) ----
inline std::vector<Vertex> decode_vertices(const State& state,uint8_t vat,uint8_t primitive,uint16_t count,std::span<const std::byte> data,const Memory& memory,uint32_t callsite) {
    const size_t needed=encoded_draw_size(state,primitive,vat,count,callsite);
    if (data.size()<needed) throw Error(ErrorCode::truncated,callsite,needed,data.size());
    std::vector<Vertex> vertices; vertices.reserve(count);
    static constexpr std::array<float,32> kFractionScale=[] { std::array<float,32> table{}; for (unsigned i=0;i<32;++i) table[i]=std::bit_cast<float>(uint32_t(127-i)<<23); return table; }();
    const auto scalar=[](std::span<const std::byte> bytes,Type type,uint8_t fraction) -> float {
        const auto* p=reinterpret_cast<const uint8_t*>(bytes.data());
        const float scale=fraction<32 ? kFractionScale[fraction] : std::ldexp(1.0f,-int(fraction));
        switch (type) {
        case Type::u8: return float(uint32_t(p[0]))*scale;
        case Type::u16: return float(uint32_t(p[0])<<8|p[1])*scale;
        case Type::s8: return float(std::bit_cast<int8_t>(p[0]))*scale;
        case Type::s16: return float(std::bit_cast<int16_t>(uint16_t(p[0]<<8|p[1])))*scale;
        case Type::f32: return std::bit_cast<float>(uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3]);
        }
        return 0;
    };
    const auto expand=[](uint32_t value,unsigned bits)->uint8_t { return uint8_t((value<<(8-bits))|(value>>(2*bits-8))); };
    const auto decode_color=[&](std::span<const std::byte> bytes,Color fmt) {
        uint32_t v=detail::be(bytes);
        switch (fmt) {
        case Color::rgb565: return std::array<uint8_t,4>{expand((v>>11)&31,5),expand((v>>5)&63,6),expand(v&31,5),255};
        case Color::rgb8: return std::array<uint8_t,4>{uint8_t(v>>16),uint8_t(v>>8),uint8_t(v),255};
        case Color::rgbx8: return std::array<uint8_t,4>{uint8_t(v>>24),uint8_t(v>>16),uint8_t(v>>8),255};
        case Color::rgba4: return std::array<uint8_t,4>{expand(v>>12,4),expand((v>>8)&15,4),expand((v>>4)&15,4),expand(v&15,4)};
        case Color::rgba6: return std::array<uint8_t,4>{expand((v>>18)&63,6),expand((v>>12)&63,6),expand((v>>6)&63,6),expand(v&63,6)};
        case Color::rgba8: return std::array<uint8_t,4>{uint8_t(v>>24),uint8_t(v>>16),uint8_t(v>>8),uint8_t(v)};
        }
        return std::array<uint8_t,4>{};
    };
    size_t cursor=0;
    for (uint16_t n=0;n<count;++n) {
        Vertex vertex; size_t at=0;
        for (size_t a=0;a<state.descriptors.size();++a) {
            Mode mode=state.descriptors[a];
            if (mode==Mode::none) continue;
            const Format& fmt=state.formats[vat][a];
            size_t groups=fmt.normal_index3?3:1;
            for (size_t group=0;group<groups;++group) {
                size_t size=detail::data_size(a,fmt)/groups;
                std::span<const std::byte> attr;
                if (mode==Mode::direct) { attr=data.subspan(cursor,size); cursor+=size; }
                else {
                    size_t index_size=mode==Mode::index8?1:2;
                    uint32_t index=detail::be(data.subspan(cursor,index_size)); cursor+=index_size;
                    const Array& array=state.arrays[a-9];
                    uint64_t address=uint64_t(array.address)+uint64_t(index)*array.stride;
                    if (!array.address || !array.stride || address>std::numeric_limits<uint32_t>::max())
                        throw Error(ErrorCode::array_bounds,array.address,size,array.stride);
                    attr=memory.read(uint32_t(address),size);
                }
                if (a==0) vertex.position_matrix=uint8_t(detail::be(attr));
                else if (a<9) vertex.texture_matrix[a-1]=uint8_t(detail::be(attr));
                else if (a==11 || a==12) vertex.color[a-11]=decode_color(attr,fmt.color);
                else {
                    size_t width=detail::scalar_size(fmt.type);
                    uint8_t fraction=a==10 ? (fmt.type==Type::s8?6:fmt.type==Type::s16?14:0) : fmt.fraction;
                    for (size_t component=0;component<fmt.components/groups;++component) {
                        float value=scalar(attr.subspan(component*width,width),fmt.type,fraction);
                        if (a==9) vertex.position[component]=value;
                        else if (a==10) vertex.normal[group*3+component]=value;
                        else vertex.texcoord[a-13][component]=value;
                    }
                }
            }
        }
        (void)at;
        vertices.push_back(vertex);
    }
    if (vertices.size()!=count) throw Error(ErrorCode::truncated,callsite,needed,cursor);
    return vertices;
}
inline void indices(DrawPacket& draw) {
    uint32_t n=uint32_t(draw.vertices.size());
    const size_t count=draw.primitive==0x80 ? size_t(n)/4*6 :
        (draw.primitive==0x98 || draw.primitive==0xA0) ? size_t(n>2?n-2:0)*3 :
        draw.primitive==0xB0 ? size_t(n?n-1:0)*2 : n;
    draw.indices.reserve(count);
    auto tri=[&](uint32_t a,uint32_t b,uint32_t c) { draw.indices.insert(draw.indices.end(),{a,b,c}); };
    switch (draw.primitive) {
    case 0x80: for (uint32_t i=0;i<n;i+=4) { tri(i,i+1,i+2); tri(i,i+2,i+3); } break;
    case 0x98: for (uint32_t i=2;i<n;++i) { if (i&1) tri(i-1,i-2,i); else tri(i-2,i-1,i); } break;
    case 0xA0: for (uint32_t i=2;i<n;++i) tri(0,i-1,i); break;
    case 0xB0: for (uint32_t i=1;i<n;++i) draw.indices.insert(draw.indices.end(),{i-1,i}); break;
    default: for (uint32_t i=0;i<n;++i) draw.indices.push_back(i); break;
    }
}

inline constexpr size_t kCopyScaleFogWord=5;
inline std::array<uint32_t,3> copy_scale_words(const DrawPacket& draw,float scale_x,float scale_y) {
    uint32_t mask=draw.texture && draw.texture->gpu_only ? 1u : 0u;
    for (size_t i=0;i<draw.texture_maps.size();++i) if (draw.texture_maps[i] && draw.texture_maps[i]->gpu_only) mask|=2u<<i;
    if (!mask) return {};
    return {std::bit_cast<uint32_t>(scale_x),std::bit_cast<uint32_t>(scale_y),mask};
}
} // namespace gx

// ---- render scale / viewport / bias (uc:: in ReUC-Recomp) ----
namespace uc {
struct RenderExtent { uint32_t width,height; bool operator==(const RenderExtent&) const=default; };
inline RenderExtent manual_render_extent(double scale,double aspect=16.0/9) {
    if (!std::isfinite(scale) || scale<0.5 || scale>6 || !std::isfinite(aspect) || aspect<0.25 || aspect>8)
        throw std::invalid_argument("invalid720p render multiplier/aspect");
    const RenderExtent extent{uint32_t(std::llround(720*aspect*scale)),uint32_t(std::llround(720*scale))};
    if (!extent.width || !extent.height || extent.width>7680 || extent.height>4320) throw std::invalid_argument("internal resolution exceeds8K");
    return extent;
}
inline double device_render_scale(double scale,uint32_t max_image_dimension,double aspect=16.0/9) {
    manual_render_extent(scale,aspect);
    const double supported=std::min((uint64_t(max_image_dimension)*640/1024)/(720*aspect),(uint64_t(max_image_dimension)*480/1024)/960.0);
    if (max_image_dimension<1024 || supported<0.5) throw std::invalid_argument("unsupported internal render scale");
    return std::min(scale,supported);
}
struct EfbViewport { float x,y,width,height; };
inline EfbViewport efb_viewport(const std::array<float,6>& v,uint32_t width,uint32_t height) {
    const float sx=width/640.f,sy=height/480.f;
    return {(v[0]-1.f/12)*sx,(v[1]-1.f/12)*sy,v[2]*sx,v[3]*sy};
}
inline constexpr bool decal_depth_bias(uint32_t blend_mode,uint32_t z) { return blend_mode==1 && (z&17)==1; }
inline constexpr int kDecalDepthBias=-8;
inline constexpr float kDecalSlopeBias=-2.f;
struct NativeViewport { EfbViewport viewport; std::array<int32_t,4> clip; };
inline NativeViewport native_viewport(EfbViewport original,gx::Projection& projection,std::span<float,2> shift) {
    const float right=original.x+original.width,bottom=original.y+original.height;
    if (!std::isfinite(original.x) || !std::isfinite(original.y) || !std::isfinite(right) || !std::isfinite(bottom) || original.width<=0 || original.height<=0 ||
        original.x<-32768 || original.y<-32768 || right>32767 || bottom>32767) throw std::invalid_argument("invalid native viewport bounds");
    NativeViewport result{{std::floor(original.x),std::floor(original.y),0,0},
        {int32_t(std::ceil(original.x-.5f)),int32_t(std::ceil(original.y-.5f)),int32_t(std::ceil(right-.5f)),int32_t(std::ceil(bottom-.5f))}};
    result.viewport.width=std::ceil(right)-result.viewport.x; result.viewport.height=std::ceil(bottom)-result.viewport.y;
    const float sx=original.width/result.viewport.width,sy=original.height/result.viewport.height;
    const float tx=(2*(original.x-result.viewport.x)+original.width-result.viewport.width)/result.viewport.width;
    const float ty=(2*(original.y-result.viewport.y)+original.height-result.viewport.height)/result.viewport.height;
    for (size_t i=0;i<4;++i) { projection[0][i]=projection[0][i]*sx+projection[3][i]*tx; projection[1][i]=projection[1][i]*sy+projection[3][i]*ty; }
    shift[0]*=sx; shift[1]*=sy;
    return result;
}
struct RenderPixels { uint64_t serial=0; uint32_t width=0,height=0; std::vector<uint8_t> rgba; };
} // namespace uc
