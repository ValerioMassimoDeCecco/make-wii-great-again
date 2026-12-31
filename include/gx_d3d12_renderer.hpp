#pragma once
// Derived from GPL-3.0-or-later D3D12 renderer sources (commit d5b1cc6dd7b72499a075814f61c52c39cec92f74).
// Includes render scale, native viewport, decal bias, copy scale and render pixels helpers.
// See LICENSE.
// Trimmed for Make Wii Great Again: standalone gxr::D3D12Renderer, no SDL/ImGui/Streamline/
// upscaling/RT/scene effects/HDR/bloom; embedded shaders; 257 samplers;
// synchronous Present from the guest thread.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "gx_d3d12_types.hpp"
#include "gx_d3d12_tev.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gxr {
using Microsoft::WRL::ComPtr;
struct NativeStats {
    uint64_t presentations=0,textures=0,state_objects=0,descriptor_pools=0,late_aim_draws=0,gpu_busy_ns=0;
    uint64_t generated_presentations=0;
    uint32_t validation_errors=0;
    double submit_ms=0,present_ms=0;
};
class D3D12Renderer {
public:
    ~D3D12Renderer() { try { shutdown(); } catch (const std::exception& error) { std::fprintf(stderr,"DirectX 12 shutdown: %s\n",error.what()); } }
    void initialize(HWND hwnd,uint32_t width,uint32_t height,double scale=0.5,double aspect=16.0/9);
    bool render(const gx::FramePacket& packet,bool display,uint64_t submission_serial=0);
    bool present_rgba(const gx::TexturePixels& pixels,uint64_t submission_serial);
    void resize(uint32_t width,uint32_t height);
    void set_render_scale(double scale);
    gxr::RenderPixels capture(uint64_t serial,bool efb);
    NativeStats stats() const;
    void shutdown();
    std::vector<uint64_t> poll_completions();
    bool wait_for_pending(uint64_t timeout_ns);
    bool initialized() const { return initialized_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    double render_scale() const { return scale_; }
private:
    using Clock=std::chrono::steady_clock;
    struct Image {
        ComPtr<ID3D12Resource> resource;
        ComPtr<ID3D12DescriptorHeap> views;
        ComPtr<ID3D12DescriptorHeap> sampled_view;
        ComPtr<ID3D12DescriptorHeap> logic_view;
        uint32_t width=0,height=0,mips=1;
        DXGI_FORMAT format=DXGI_FORMAT_R8G8B8A8_UNORM;
        gx::TextureChannels channels=gx::TextureChannels::rgba;
        std::vector<D3D12_RESOURCE_STATES> states;
        std::weak_ptr<const gx::TexturePixels> source;
        uint64_t written=0,allocation_size=0;
        uint32_t guest_address=0;
    };
    using TextureTableKey=std::array<uintptr_t,11>;
    struct TextureTableHash { size_t operator()(const TextureTableKey& key) const { size_t hash=0; for (auto value:key) hash^=value+0x9e3779b9u+(hash<<6)+(hash>>2); return hash; } };
    struct StructuredView { size_t offset=0; UINT descriptor=0; };
    struct SamplerHash { size_t operator()(const std::array<uint16_t,8>& modes) const { uint64_t hash=14695981039346656037ull; for (auto mode:modes) { hash^=mode; hash*=1099511628211ull; } return size_t(hash); } };
    struct Slot {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> command;
        ComPtr<ID3D12DescriptorHeap> descriptors;
        ComPtr<ID3D12DescriptorHeap> source_descriptors;
        std::unordered_map<TextureTableKey,UINT,TextureTableHash> texture_tables;
        std::unordered_map<const gx::Transforms*,StructuredView> palettes;
        std::unordered_map<const gx::TextureBank*,StructuredView> banks;
        std::vector<ComPtr<ID3D12DescriptorHeap>> sampler_heaps;
        std::unordered_map<std::array<uint16_t,8>,UINT,SamplerHash> sampler_tables;
        const gx::Transforms* palette_cache_key=nullptr;
        StructuredView palette_cache_view{};
        bool palette_cache_valid=false;
        const gx::TextureBank* bank_cache_key=nullptr;
        StructuredView bank_cache_view{};
        bool bank_cache_valid=false;
        std::array<uint16_t,8> sampler_cache_modes{};
        D3D12_GPU_DESCRIPTOR_HANDLE sampler_cache_handle{};
        bool sampler_cache_valid=false;
        TextureTableKey table_cache_key{};
        UINT table_cache_index=0;
        bool table_cache_valid=false;
        ComPtr<ID3D12Resource> upload,timing;
        std::byte* mapped=nullptr;
        size_t capacity=0,used=0;
        UINT descriptor_capacity=0,descriptor_used=0;
        UINT source_used=0;
        UINT sampler_used=0;
        uint64_t fence=0,serial=0;
        std::vector<std::shared_ptr<Image>> images;
        std::vector<ComPtr<ID3D12Resource>> resources;
    };
    struct DrawPush {
        gx::Projection projection;
        uint32_t palette=0,current_row=0,indexed=0,alpha_pass=0,bank=UINT32_MAX,motion=UINT32_MAX;
        float jitter[2]{},viewport[4]{};
        uint32_t effects=0,record=UINT32_MAX;
        float shift[2]{};
    };
    struct Bound {
        ID3D12PipelineState* pso=nullptr; D3D_PRIMITIVE_TOPOLOGY topology=D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
        UINT color_count=0; SIZE_T depth=0;
        D3D12_VIEWPORT viewport{}; D3D12_RECT scissor{}; bool rasterizer_set=false;
        D3D12_GPU_DESCRIPTOR_HANDLE samplers{},textures{};
        D3D12_VERTEX_BUFFER_VIEW vertex{}; D3D12_INDEX_BUFFER_VIEW index{};
    };
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDXGISwapChain3> swapchain_;
    ComPtr<ID3D12Fence> fence_;
    ComPtr<ID3D12RootSignature> root_;
    ComPtr<ID3D12DescriptorHeap> samplers_;
    ComPtr<ID3D12QueryHeap> queries_;
    std::array<ComPtr<ID3D12Resource>,2> backbuffers_;
    ComPtr<ID3D12DescriptorHeap> backbuffer_views_;
    std::array<Slot,16> slots_;
    std::shared_ptr<Image> efb_,depth_,output_,white_,black_;
    std::unordered_map<const gx::TexturePixels*,std::shared_ptr<Image>> textures_,copies_;
    std::vector<std::shared_ptr<Image>> recycled_copies_;
    uint64_t recycled_copy_bytes_=0;
    struct Alias { std::weak_ptr<const gx::TexturePixels> requested; std::shared_ptr<Image> image; };
    std::unordered_map<const gx::TexturePixels*,Alias> aliases_;
    std::unordered_map<uint32_t,std::weak_ptr<Image>> latest_copies_;
    std::set<const gx::TexturePixels*> lost_;
    std::unordered_map<uint64_t,ComPtr<ID3D12PipelineState>> pipelines_;
    using SpecKey=std::pair<uint64_t,const void*>;
    struct SpecHash { size_t operator()(const SpecKey& key) const { uint64_t hash=key.first*1099511628211ull; hash^=reinterpret_cast<uintptr_t>(key.second)+0x9e3779b97f4a7c15ull+(hash<<6)+(hash>>2); return size_t(hash); } };
    struct SpecDone { SpecKey key; ComPtr<ID3D12PipelineState> state; };
    std::unique_ptr<TevShaders> tev_;
    std::unordered_map<SpecKey,ComPtr<ID3D12PipelineState>,SpecHash> spec_pipelines_;
    std::unordered_set<SpecKey,SpecHash> spec_pending_;
    std::mutex spec_mutex_;
    std::vector<SpecDone> spec_done_;
    std::vector<char> vertex_shader_,pixel_shader_,dxbc_vertex_,logic_pixel_,blit_vertex_,blit_pixel_,extended_blit_vertex_,extended_blit_pixel_;
    ComPtr<ID3D12PipelineState> blit_pipeline_,extended_blit_pipeline_;
    NativeStats stats_;
    std::vector<uint64_t> completed_;
    HANDLE event_=nullptr;
    uint64_t next_fence_=1,last_serial_=0,last_efb_=0,last_output_=0,timestamp_frequency_=0,swept_fence_=0;
    UINT srv_stride_=0,rtv_stride_=0,sampler_stride_=0;
    uint32_t width_=0,height_=0;
    double scale_=0.5,aspect_=16.0/9;
    bool initialized_=false,efb_initialized_=false,tearing_=false,output_dirty_=true;
    Bound bound_;
    ComPtr<ID3D12Resource> buffer(size_t,D3D12_HEAP_TYPE=D3D12_HEAP_TYPE_UPLOAD);
    ComPtr<ID3D12DescriptorHeap> heap(D3D12_DESCRIPTOR_HEAP_TYPE,UINT,bool=false);
    std::shared_ptr<Image> image(uint32_t,uint32_t,uint32_t,DXGI_FORMAT,bool,bool=false,bool=false);
    void transition(Slot&,Image&,D3D12_RESOURCE_STATES,UINT=UINT32_MAX);
    void collect();
    bool wait(uint64_t,uint64_t);
    void idle();
    Slot* begin(size_t,UINT);
    uint64_t submit(Slot&,uint64_t);
    size_t upload(Slot&,const void*,size_t,size_t=256);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu(Slot&,UINT) const;
    D3D12_GPU_DESCRIPTOR_HANDLE gpu(Slot&,UINT) const;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(const Image&,UINT=0) const;
    D3D12_CPU_DESCRIPTOR_HANDLE logic_rtv(Image&);
    UINT descriptors(Slot&);
    void srv(Slot&,UINT,const Image&,UINT=0,UINT=UINT32_MAX);
    void structured(Slot&,UINT,size_t,UINT);
    D3D12_CPU_DESCRIPTOR_HANDLE source_cpu(Slot&,UINT) const;
    D3D12_CPU_DESCRIPTOR_HANDLE sampled_view(Image&);
    D3D12_GPU_DESCRIPTOR_HANDLE sampler_table(Slot&,const std::array<uint16_t,8>&);
    Image* texture(Slot&,const std::shared_ptr<const gx::TexturePixels>&);
    std::shared_ptr<Image> image_owner(const std::shared_ptr<const gx::TexturePixels>&);
    std::shared_ptr<Image> upload_texture(Slot&,const gx::TexturePixels*);
    std::shared_ptr<Image> copy_texture(Slot&,const gx::TextureCopy&);
    void forget_copy_address(const Image&);
    void recycle_copy(std::shared_ptr<Image>);
    void samplers();
    void targets();
    void rebuild_output();
    ID3D12PipelineState* pipeline(const gx::DrawPacket&,bool,const TevWords* tev=nullptr);
    void bind_pso(Slot& slot,ID3D12PipelineState* state) { if (bound_.pso!=state) { slot.command->SetPipelineState(state); bound_.pso=state; } }
    void bind_targets(Slot& slot,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE& color,D3D12_CPU_DESCRIPTOR_HANDLE depth) {
        const bool same=bound_.color_count==count && bound_.depth==depth.ptr;
        if (same) return;
        slot.command->OMSetRenderTargets(count,&color,FALSE,&depth); bound_.color_count=count; bound_.depth=depth.ptr;
    }
    void drain_spec();
    void blit(Slot&,Image&,UINT,Image&,UINT,const std::array<float,4>&,uint32_t=0,bool=true,gxr::RenderExtent={},uint32_t=0);
    void draw(Slot&,const gx::DrawPacket&,const gx::FramePacket&,Image&,Image&);
    void clear(Slot&,const gx::FramePacket&,const D3D12_RECT*);
    std::vector<std::byte> readback(Image&);
};

namespace d3d_detail {
using Microsoft::WRL::ComPtr;
constexpr DXGI_FORMAT color_format=DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr size_t slot_count=16;
constexpr UINT texture_registers=11;
inline void check(HRESULT result,const char* operation) {
    if (FAILED(result)) throw std::runtime_error(std::string(operation)+" (HRESULT "+std::to_string(uint32_t(result))+")");
}
inline size_t aligned(size_t size,size_t alignment=256) { return (size+alignment-1)&~(alignment-1); }
inline std::array<float,4> copy_uv(const std::array<uint32_t,4>& region,uint32_t width,uint32_t height) {
    const uint32_t left=uint32_t(uint64_t(region[0])*width/640),top=uint32_t(uint64_t(region[1])*height/480);
    const uint32_t right=std::max(left+1,uint32_t(uint64_t(region[0]+region[2])*width/640)),bottom=std::max(top+1,uint32_t(uint64_t(region[1]+region[3])*height/480));
    return {left/float(width),top/float(height),(right-left)/float(width),(bottom-top)/float(height)};
}
} // namespace d3d_detail

inline ComPtr<ID3D12Resource> D3D12Renderer::buffer(size_t size,D3D12_HEAP_TYPE type) {
    using namespace d3d_detail;
    D3D12_HEAP_PROPERTIES properties{}; properties.Type=type;
    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=std::max<size_t>(256,size);
    desc.Height=1; desc.DepthOrArraySize=1; desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> result;
    check(device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,type==D3D12_HEAP_TYPE_READBACK?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&result)),"Create buffer");
    return result;
}
inline ComPtr<ID3D12DescriptorHeap> D3D12Renderer::heap(D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool visible) {
    using namespace d3d_detail;
    D3D12_DESCRIPTOR_HEAP_DESC desc{}; desc.Type=type; desc.NumDescriptors=count;
    desc.Flags=visible?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    ComPtr<ID3D12DescriptorHeap> result; check(device_->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&result)),"CreateDescriptorHeap");
    if (visible) ++stats_.descriptor_pools;
    return result;
}
inline std::shared_ptr<D3D12Renderer::Image> D3D12Renderer::image(uint32_t width,uint32_t height,uint32_t mips,DXGI_FORMAT format,bool target,bool depth,bool unordered) {
    using namespace d3d_detail;
    if (!width || !height || width>16384 || height>16384 || !mips || mips>std::bit_width(std::max(width,height))) throw std::invalid_argument("Invalid DirectX image dimensions");
    auto result=std::make_shared<Image>(); result->width=width; result->height=height; result->mips=mips; result->format=format;
    const auto initial=depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:target?D3D12_RESOURCE_STATE_RENDER_TARGET:unordered?D3D12_RESOURCE_STATE_UNORDERED_ACCESS:D3D12_RESOURCE_STATE_COPY_DEST;
    result->states.assign(mips,initial);
    D3D12_HEAP_PROPERTIES properties{}; properties.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=width; desc.Height=height;
    desc.DepthOrArraySize=1; desc.MipLevels=UINT16(mips); desc.Format=depth?DXGI_FORMAT_R32_TYPELESS:target && format==color_format?DXGI_FORMAT_R8G8B8A8_TYPELESS:format; desc.SampleDesc.Count=1;
    desc.Flags=depth?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:target?D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET:D3D12_RESOURCE_FLAG_NONE;
    if (unordered) desc.Flags|=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_CLEAR_VALUE clear{}; clear.Format=format; if (depth) clear.DepthStencil.Depth=1.f;
    check(device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,initial,target||depth?&clear:nullptr,IID_PPV_ARGS(&result->resource)),"Create texture");
    result->allocation_size=device_->GetResourceAllocationInfo(0,1,&desc).SizeInBytes;
    if (depth) {
        result->format=DXGI_FORMAT_R32_FLOAT;
        result->views=heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1);
        D3D12_DEPTH_STENCIL_VIEW_DESC view{}; view.Format=DXGI_FORMAT_D32_FLOAT; view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device_->CreateDepthStencilView(result->resource.Get(),&view,result->views->GetCPUDescriptorHandleForHeapStart());
    } else if (target) {
        result->views=heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,mips);
        for (UINT mip=0;mip<mips;++mip) {
            D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format=format; view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D; view.Texture2D.MipSlice=mip;
            device_->CreateRenderTargetView(result->resource.Get(),&view,rtv(*result,mip));
        }
    }
    ++stats_.textures; return result;
}
inline void D3D12Renderer::transition(Slot& slot,Image& image,D3D12_RESOURCE_STATES after,UINT mip) {
    for (UINT i=0;i<image.mips;++i) if ((mip==UINT32_MAX || mip==i) && image.states[i]!=after) {
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={image.resource.Get(),i,image.states[i],after};
        slot.command->ResourceBarrier(1,&barrier); image.states[i]=after;
    }
}
inline D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::rtv(const Image& image,UINT mip) const {
    auto result=image.views->GetCPUDescriptorHandleForHeapStart(); result.ptr+=size_t(mip)*rtv_stride_; return result;
}
inline D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::logic_rtv(Image& image) {
    if (!image.logic_view) {
        image.logic_view=heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1);
        D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format=DXGI_FORMAT_R8G8B8A8_UINT; view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
        device_->CreateRenderTargetView(image.resource.Get(),&view,image.logic_view->GetCPUDescriptorHandleForHeapStart());
    }
    return image.logic_view->GetCPUDescriptorHandleForHeapStart();
}
inline D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::cpu(Slot& slot,UINT index) const {
    auto result=slot.descriptors->GetCPUDescriptorHandleForHeapStart(); result.ptr+=size_t(index)*srv_stride_; return result;
}
inline D3D12_GPU_DESCRIPTOR_HANDLE D3D12Renderer::gpu(Slot& slot,UINT index) const {
    auto result=slot.descriptors->GetGPUDescriptorHandleForHeapStart(); result.ptr+=uint64_t(index)*srv_stride_; return result;
}
inline UINT D3D12Renderer::descriptors(Slot& slot) {
    if (slot.descriptor_used+d3d_detail::texture_registers>slot.descriptor_capacity) throw std::runtime_error("DirectX descriptor reservation exhausted");
    const UINT index=slot.descriptor_used; slot.descriptor_used+=d3d_detail::texture_registers; return index;
}
inline size_t D3D12Renderer::upload(Slot& slot,const void* source,size_t bytes,size_t alignment) {
    const auto offset=d3d_detail::aligned(slot.used,alignment);
    if (offset>slot.capacity || bytes>slot.capacity-offset) throw std::runtime_error("DirectX upload reservation exhausted");
    if (source) std::memcpy(slot.mapped+offset,source,bytes);
    slot.used=offset+bytes; return offset;
}
inline void D3D12Renderer::srv(Slot& slot,UINT index,const Image& image,UINT first,UINT count) {
    D3D12_SHADER_RESOURCE_VIEW_DESC desc{}; desc.Format=image.format; desc.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    desc.Shader4ComponentMapping=image.channels==gx::TextureChannels::alpha_intensity?D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(3,3,3,3):D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    desc.Texture2D.MostDetailedMip=first; desc.Texture2D.MipLevels=count==UINT32_MAX?image.mips-first:count;
    device_->CreateShaderResourceView(image.resource.Get(),&desc,cpu(slot,index));
}
inline void D3D12Renderer::structured(Slot& slot,UINT index,size_t offset,UINT count) {
    D3D12_SHADER_RESOURCE_VIEW_DESC desc{}; desc.ViewDimension=D3D12_SRV_DIMENSION_BUFFER; desc.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    desc.Buffer.FirstElement=offset/16; desc.Buffer.NumElements=count; desc.Buffer.StructureByteStride=16;
    device_->CreateShaderResourceView(slot.upload.Get(),&desc,source_cpu(slot,index));
}
inline D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::source_cpu(Slot& slot,UINT index) const {
    if (index>=slot.descriptor_capacity) throw std::runtime_error("DirectX source descriptor reservation exhausted");
    auto handle=slot.source_descriptors->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=size_t(index)*srv_stride_; return handle;
}
inline D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::sampled_view(Image& image) {
    if (!image.sampled_view) {
        image.sampled_view=heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1);
        D3D12_SHADER_RESOURCE_VIEW_DESC desc{}; desc.Format=image.format; desc.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        desc.Shader4ComponentMapping=image.channels==gx::TextureChannels::alpha_intensity?D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(3,3,3,3):D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Texture2D.MipLevels=image.mips;
        device_->CreateShaderResourceView(image.resource.Get(),&desc,image.sampled_view->GetCPUDescriptorHandleForHeapStart());
    }
    return image.sampled_view->GetCPUDescriptorHandleForHeapStart();
}
inline D3D12_GPU_DESCRIPTOR_HANDLE D3D12Renderer::sampler_table(Slot& slot,const std::array<uint16_t,8>& modes) {
    if (slot.sampler_cache_valid && slot.sampler_cache_modes==modes) return slot.sampler_cache_handle;
    auto found=slot.sampler_tables.find(modes);
    if (found==slot.sampler_tables.end()) {
        if (slot.sampler_used==2048) {
            if (slot.sampler_heaps.size()>=16) throw std::invalid_argument("DirectX packet exceeds sampler table capacity");
            slot.sampler_heaps.push_back(heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,2048,true)); slot.sampler_tables.clear(); slot.sampler_used=0;
            slot.sampler_cache_valid=false;
            ID3D12DescriptorHeap* heaps[]{slot.descriptors.Get(),slot.sampler_heaps.back().Get()}; slot.command->SetDescriptorHeaps(2,heaps);
            bound_.textures={}; bound_.samplers={};
        }
        const UINT first=slot.sampler_used; slot.sampler_used+=8;
        for (UINT i=0;i<8;++i) {
            const auto mode=modes[i];
            if (mode>256 || (mode<256 && ((mode&3)>2 || ((mode>>2)&3)>2 || ((mode>>5)&3)>2))) throw std::invalid_argument("Invalid DirectX sampler mode");
            auto source=samplers_->GetCPUDescriptorHandleForHeapStart(); source.ptr+=size_t(mode)*sampler_stride_;
            auto target=slot.sampler_heaps.back()->GetCPUDescriptorHandleForHeapStart(); target.ptr+=size_t(first+i)*sampler_stride_;
            device_->CopyDescriptorsSimple(1,target,source,D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        }
        found=slot.sampler_tables.emplace(modes,first).first;
    }
    auto handle=slot.sampler_heaps.back()->GetGPUDescriptorHandleForHeapStart(); handle.ptr+=uint64_t(found->second)*sampler_stride_;
    slot.sampler_cache_valid=true; slot.sampler_cache_modes=modes; slot.sampler_cache_handle=handle;
    return handle;
}
inline void D3D12Renderer::initialize(HWND hwnd,uint32_t width,uint32_t height,double scale,double aspect) {
    using namespace d3d_detail;
    if (device_) throw std::logic_error("DirectX renderer already initialized");
    scale_=device_render_scale(scale,16384,aspect); aspect_=aspect;
    if (width==0 || height==0) {
        RECT rect{};
        if (hwnd && GetClientRect(hwnd,&rect)) { width=uint32_t(std::max<LONG>(1,rect.right-rect.left)); height=uint32_t(std::max<LONG>(1,rect.bottom-rect.top)); }
    }
    width_=std::max(1u,width); height_=std::max(1u,height);
    ComPtr<IDXGIFactory6> factory; check(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"Create DXGI factory");
    for (UINT index=0;;++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT found=factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter));
        if (found==DXGI_ERROR_NOT_FOUND) break;
        check(found,"Enumerate DirectX adapter");
        DXGI_ADAPTER_DESC1 description{}; check(adapter->GetDesc1(&description),"Adapter description");
        if (description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device_)))) break;
    }
    if (!device_) throw std::runtime_error("No hardware DirectX 12 adapter");
    D3D12_FEATURE_DATA_SHADER_MODEL shader_model{D3D_SHADER_MODEL_6_0};
    check(device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&shader_model,sizeof(shader_model)),"DirectX shader model query");
    if (shader_model.HighestShaderModel<D3D_SHADER_MODEL_6_0) throw std::runtime_error("DirectX 12 requires shader model 6.0");
    D3D12_FEATURE_DATA_D3D12_OPTIONS options{}; check(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS,&options,sizeof(options)),"DirectX options");
    if (!options.OutputMergerLogicOp) throw std::runtime_error("DirectX adapter lacks GX logic operations");
    srv_stride_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    rtv_stride_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    sampler_stride_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    D3D12_COMMAND_QUEUE_DESC queue{}; queue.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    check(device_->CreateCommandQueue(&queue,IID_PPV_ARGS(&queue_)),"Create DirectX queue");
    check(queue_->GetTimestampFrequency(&timestamp_frequency_),"DirectX timestamp frequency");
    check(device_->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_)),"Create DirectX fence");
    event_=CreateEventW(nullptr,FALSE,FALSE,nullptr); if (!event_) throw std::runtime_error("Cannot create DirectX fence event");
    BOOL allow_tearing=FALSE;
    if (SUCCEEDED(factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,&allow_tearing,sizeof(allow_tearing)))) tearing_=allow_tearing!=FALSE;
    if (!hwnd) throw std::runtime_error("DirectX renderer requires a Win32 window");
    DXGI_SWAP_CHAIN_DESC1 swap{}; swap.Width=width_; swap.Height=height_; swap.Format=color_format; swap.SampleDesc.Count=1;
    swap.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; swap.BufferCount=2; swap.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swap.Flags=tearing_?DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING:0;
    ComPtr<IDXGISwapChain1> chain; check(factory->CreateSwapChainForHwnd(queue_.Get(),hwnd,&swap,nullptr,nullptr,&chain),"Create DirectX swapchain"); check(chain.As(&swapchain_),"DirectX swapchain interface");
    check(factory->MakeWindowAssociation(hwnd,DXGI_MWA_NO_ALT_ENTER),"DXGI window association");
    for (UINT i=0;i<backbuffers_.size();++i) check(swapchain_->GetBuffer(i,IID_PPV_ARGS(&backbuffers_[i])),"DirectX backbuffer");
    D3D12_DESCRIPTOR_RANGE ranges[2]{};
    ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,texture_registers,0,0,0};
    D3D12_ROOT_PARAMETER parameters[4]{};
    for (UINT i=0;i<2;++i) { parameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; parameters[i].Descriptor.ShaderRegister=i; parameters[i].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL; }
    parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; parameters[2].DescriptorTable={1,&ranges[0]};
    ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,8,0,0,0}; parameters[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; parameters[3].DescriptorTable={1,&ranges[1]}; parameters[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC signature{}; signature.NumParameters=UINT(std::size(parameters)); signature.pParameters=parameters; signature.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob,error;
    const auto serialized=D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error);
    if (FAILED(serialized) && error) throw std::runtime_error(std::string(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()));
    check(serialized,"Serialize DirectX root signature"); check(device_->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root_)),"Create DirectX root signature");
    vertex_shader_=shaders::from_hex(shaders::kSmokeDx12VertHex());
    pixel_shader_=shaders::from_hex(shaders::kSmokeDx12FragHex());
    dxbc_vertex_=shaders::from_hex(shaders::kSmokeDx11VertHex());
    logic_pixel_=shaders::from_hex(shaders::kSmokeLogicDx12FragHex());
    tev_=std::make_unique<TevShaders>(TevShaders::Finish{},std::getenv("UC_DX_SPEC_SYNC")!=nullptr);
    blit_vertex_=shaders::from_hex(shaders::kBlitDx12VertHex());
    blit_pixel_=shaders::from_hex(shaders::kBlitDx12FragHex());
    {
        // Make Wii Great Again extension of native_blit.slang for the GX copy formats
        // not emitted by the reference renderer. Both stages are compiled at runtime (DXBC) because D3D12 rejects
        // a PSO mixing the embedded DXIL blit shaders with a D3DCompile pixel shader.
        static constexpr const char* vertex_source=R"hlsl(
cbuffer Blit : register(b0) { float4 uvRect; uint channels; uint flags; float2 pad; };
struct Output { float4 position : SV_Position; float2 uv : TEXCOORD0; };
Output vertexMain(uint id : SV_VertexID) {
    Output output;
    float2 uv = float2((id << 1) & 2, id & 2);
    output.position = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    output.uv = uvRect.xy + uv * uvRect.zw;
    return output;
}
)hlsl";
        static constexpr const char* pixel_source=R"hlsl(
Texture2D<float4> sourceImage : register(t0);
SamplerState sourceSampler : register(s0);
cbuffer Blit : register(b0) { float4 uvRect; uint channels; uint flags; float2 pad; };
struct Output { float4 position : SV_Position; float2 uv : TEXCOORD0; };
uint expand3(uint v) { return (v << 5) | (v << 2) | (v >> 1); }
uint expand5(uint v) { return (v << 3) | (v >> 2); }
float4 fragmentMain(Output input) : SV_Target0 {
    float4 color = saturate(sourceImage.SampleLevel(sourceSampler, input.uv, 0));
    uint4 v = uint4(round(color * 255.0));
    if ((flags & 2u) != 0u) v = (v & uint4(0xFCu, 0xFCu, 0xFCu, 0xFCu)) | (v >> 6);
    else v.a = 255u;
    uint ir = (flags & 1u) != 0u ? ((4096u + 66u * v.r + 129u * v.g + 25u * v.b) >> 8) : v.r;
    if (channels == 0u) return float4(v) / 255.0;
    if (channels == 1u) return float4(v.a, v.a, v.a, v.a) / 255.0;
    if (channels == 3u) { uint t = (ir >> 4) * 17u; return float4(t, t, t, t) / 255.0; }
    if (channels == 4u) return float4(ir, ir, ir, ir) / 255.0;
    if (channels == 5u) { uint t = (ir >> 4) * 17u; return float4(t, t, t, (v.a >> 4) * 17u) / 255.0; }
    if (channels == 6u) return float4(ir, ir, ir, v.a) / 255.0;
    if (channels == 7u) {
        if (v.a >= 224u) return float4(expand5(v.r >> 3), expand5(v.g >> 3), expand5(v.b >> 3), 255u) / 255.0;
        return float4((v.r >> 4) * 17u, (v.g >> 4) * 17u, (v.b >> 4) * 17u, expand3(v.a >> 5)) / 255.0;
    }
    if (channels == 8u) return float4(v.g, v.g, v.g, v.g) / 255.0;
    if (channels == 9u) return float4(v.b, v.b, v.b, v.b) / 255.0;
    if (channels == 10u) return float4(v.r, v.g, 0u, 255u) / 255.0;
    if (channels == 11u) return float4(0u, v.g, v.b, 255u) / 255.0;
    return color;
}
)hlsl";
        const auto compile=[&](const char* text,const char* entry,const char* target,std::vector<char>& output) {
            ComPtr<ID3DBlob> code,messages;
            const HRESULT result=D3DCompile(text,std::strlen(text),"native_blit_extended.hlsl",nullptr,nullptr,entry,target,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&messages);
            if (SUCCEEDED(result) && code) {
                const auto* bytes=static_cast<const char*>(code->GetBufferPointer());
                output.assign(bytes,bytes+code->GetBufferSize());
            } else {
                const std::string message=messages?std::string(static_cast<const char*>(messages->GetBufferPointer()),messages->GetBufferSize()):"D3DCompile failed";
                std::fprintf(stderr,"[d3d12] extended blit shader compile failed (%s): %s\n",entry,message.c_str());
            }
        };
        compile(vertex_source,"vertexMain","vs_5_0",extended_blit_vertex_);
        compile(pixel_source,"fragmentMain","ps_5_0",extended_blit_pixel_);
    }
    D3D12_QUERY_HEAP_DESC query{}; query.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP; query.Count=UINT(slot_count*2);
    check(device_->CreateQueryHeap(&query,IID_PPV_ARGS(&queries_)),"Create timestamp queries");
    for (auto& slot:slots_) {
        check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&slot.allocator)),"Create command allocator");
        check(device_->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,slot.allocator.Get(),nullptr,IID_PPV_ARGS(&slot.command)),"Create command list");
        check(slot.command->Close(),"Close initial command list"); slot.timing=buffer(16,D3D12_HEAP_TYPE_READBACK);
    }
    targets(); samplers(); initialized_=true;
}
inline void D3D12Renderer::samplers() {
    using namespace d3d_detail;
    samplers_=heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,257);
    const D3D12_TEXTURE_ADDRESS_MODE address[]{D3D12_TEXTURE_ADDRESS_MODE_CLAMP,D3D12_TEXTURE_ADDRESS_MODE_WRAP,D3D12_TEXTURE_ADDRESS_MODE_MIRROR};
    for (UINT mode=0;mode<257;++mode) {
        if (mode<256 && ((mode&3)>2 || ((mode>>2)&3)>2 || ((mode>>5)&3)>2)) continue;
        D3D12_SAMPLER_DESC desc{}; desc.AddressU=address[mode<256?mode&3:0]; desc.AddressV=address[mode<256?(mode>>2)&3:0]; desc.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        desc.MaxAnisotropy=16; desc.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        const UINT mip=(mode>>5)&3; desc.MaxLOD=(mode==256 || mip)?D3D12_FLOAT32_MAX:0;
        desc.Filter=mode==256?D3D12_FILTER_MIN_MAG_MIP_LINEAR:D3D12_ENCODE_BASIC_FILTER(mode&128?D3D12_FILTER_TYPE_LINEAR:D3D12_FILTER_TYPE_POINT,mode&16?D3D12_FILTER_TYPE_LINEAR:D3D12_FILTER_TYPE_POINT,mip==2?D3D12_FILTER_TYPE_LINEAR:D3D12_FILTER_TYPE_POINT,D3D12_FILTER_REDUCTION_TYPE_STANDARD);
        if (mode<256 && (mode&128)) desc.Filter=D3D12_FILTER_ANISOTROPIC;
        auto handle=samplers_->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=size_t(mode)*sampler_stride_; device_->CreateSampler(&desc,handle);
    }
}
inline void D3D12Renderer::targets() {
    using namespace d3d_detail;
    const auto extent=manual_render_extent(scale_,aspect_); const auto height=uint32_t(std::llround(960*scale_));
    efb_=image(extent.width,height,1,color_format,true,false,true);
    depth_=image(extent.width,height,1,DXGI_FORMAT_D32_FLOAT,false,true);
    output_=image(width_,height_,1,color_format,true); efb_initialized_=false; last_output_=last_efb_=0;
}
inline void D3D12Renderer::collect() {
    using namespace d3d_detail;
    if (!fence_) return;
    const auto value=fence_->GetCompletedValue();
    if (value==UINT64_MAX) check(device_->GetDeviceRemovedReason(),"DirectX device removed");
    std::vector<std::pair<uint64_t,uint64_t>> retired;
    for (auto& slot:slots_) if (slot.fence && slot.fence<=value) {
        if (slot.serial) retired.emplace_back(slot.fence,slot.serial);
        void* mapped=nullptr; D3D12_RANGE range{0,16}; check(slot.timing->Map(0,&range,&mapped),"Read GPU timing");
        uint64_t timestamps[2]; std::memcpy(timestamps,mapped,sizeof timestamps); D3D12_RANGE empty{}; slot.timing->Unmap(0,&empty);
        if (timestamps[1]>=timestamps[0] && timestamp_frequency_) stats_.gpu_busy_ns+=uint64_t(double(timestamps[1]-timestamps[0])*1e9/double(timestamp_frequency_));
        slot.fence=slot.serial=0; slot.images.clear(); slot.resources.clear();
    }
    std::sort(retired.begin(),retired.end()); for (const auto& entry:retired) completed_.push_back(entry.second);
    if (value>=swept_fence_ && value-swept_fence_>=64) {
        swept_fence_=value;
        std::erase_if(textures_,[](const auto& item) { return item.second->source.expired(); });
        for (auto at=copies_.begin();at!=copies_.end();) {
            if (at->second->source.expired() && at->second.use_count()==1 && at->second->written<=value) {
                auto retired_copy=std::move(at->second); at=copies_.erase(at); recycle_copy(std::move(retired_copy));
            } else ++at;
        }
        std::erase_if(aliases_,[](const auto& item) { return item.second.requested.expired(); });
        std::erase_if(latest_copies_,[](const auto& item) { return item.second.expired(); });
    }
}
inline bool D3D12Renderer::wait(uint64_t value,uint64_t timeout_ns) {
    using namespace d3d_detail;
    if (!value || fence_->GetCompletedValue()>=value) { collect(); return true; }
    if (!timeout_ns) return false;
    check(fence_->SetEventOnCompletion(value,event_),"Wait for DirectX fence");
    const DWORD timeout=timeout_ns==UINT64_MAX?INFINITE:DWORD(std::min<uint64_t>((timeout_ns+999999)/1000000,INFINITE-1));
    const auto result=WaitForSingleObject(event_,timeout);
    if (result==WAIT_FAILED) throw std::runtime_error("DirectX fence wait failed");
    collect();
    if (result==WAIT_OBJECT_0 && fence_->GetCompletedValue()<value) return wait(value,timeout_ns);
    return fence_->GetCompletedValue()>=value;
}
inline void D3D12Renderer::idle() {
    using namespace d3d_detail;
    if (!queue_ || !fence_) return;
    const auto value=next_fence_++; check(queue_->Signal(fence_.Get(),value),"Signal DirectX idle"); wait(value,UINT64_MAX);
}
inline D3D12Renderer::Slot* D3D12Renderer::begin(size_t bytes,UINT descriptor_count) {
    using namespace d3d_detail;
    collect();
    const auto free=std::find_if(slots_.begin(),slots_.end(),[](const auto& slot) { return slot.fence==0; });
    if (free==slots_.end()) return nullptr;
    Slot& slot=*free;
    if (bytes>512ull*1024*1024 || descriptor_count>1000000) throw std::invalid_argument("DirectX packet exceeds bounded upload capacity");
    if (bytes>slot.capacity) {
        if (slot.upload) slot.upload->Unmap(0,nullptr);
        slot.capacity=aligned(std::max<size_t>(bytes,65536),65536); slot.upload=buffer(slot.capacity);
        void* mapped=nullptr; D3D12_RANGE empty{}; check(slot.upload->Map(0,&empty,&mapped),"Map packet upload"); slot.mapped=static_cast<std::byte*>(mapped);
    }
    if (descriptor_count>slot.descriptor_capacity) {
        slot.descriptor_capacity=std::max(256u,descriptor_count); slot.descriptors=heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,slot.descriptor_capacity,true);
        slot.source_descriptors=heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,slot.descriptor_capacity);
    }
    slot.used=0; slot.descriptor_used=0; slot.sampler_used=0; slot.sampler_tables.clear();
    slot.source_used=0; slot.palettes.clear(); slot.banks.clear(); slot.texture_tables.clear();
    slot.palette_cache_valid=false; slot.bank_cache_valid=false; slot.sampler_cache_valid=false; slot.table_cache_valid=false;
    if (slot.sampler_heaps.empty()) slot.sampler_heaps.push_back(heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,2048,true));
    else slot.sampler_heaps.resize(1);
    check(slot.allocator->Reset(),"Reset DirectX allocator"); check(slot.command->Reset(slot.allocator.Get(),nullptr),"Reset DirectX commands");
    ID3D12DescriptorHeap* heaps[]{slot.descriptors.Get(),slot.sampler_heaps.back().Get()}; slot.command->SetDescriptorHeaps(2,heaps); slot.command->SetGraphicsRootSignature(root_.Get());
    slot.command->EndQuery(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,UINT((&slot-slots_.data())*2));
    return &slot;
}
inline uint64_t D3D12Renderer::submit(Slot& slot,uint64_t serial) {
    using namespace d3d_detail;
    const auto query=UINT((&slot-slots_.data())*2);
    slot.command->EndQuery(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,query+1);
    slot.command->ResolveQueryData(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,query,2,slot.timing.Get(),0);
    check(slot.command->Close(),"Close DirectX commands");
    ID3D12CommandList* lists[]{slot.command.Get()}; queue_->ExecuteCommandLists(1,lists);
    slot.fence=next_fence_++; slot.serial=serial;
    check(queue_->Signal(fence_.Get(),slot.fence),"Signal DirectX submission"); return slot.fence;
}
inline std::shared_ptr<D3D12Renderer::Image> D3D12Renderer::upload_texture(Slot& slot,const gx::TexturePixels* pixels) {
    using namespace d3d_detail;
    const gx::TextureLevel fallback{1,1,{255,255,255,255}};
    if (pixels) pixels->wait();
    if (pixels && (pixels->levels.empty() || pixels->levels.size()>15 || pixels->gpu_only || pixels->channels!=gx::TextureChannels::rgba)) throw std::invalid_argument("Invalid owned DirectX texture");
    const auto& first=pixels?pixels->levels.front():fallback;
    const UINT count=pixels?UINT(pixels->levels.size()):1;
    auto result=image(first.width,first.height,count,pixels && pixels->bc7?DXGI_FORMAT_BC7_UNORM:color_format,false);
    const auto desc=result->resource->GetDesc(); std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(count); std::vector<UINT> rows(count); std::vector<UINT64> row_bytes(count); UINT64 total=0;
    device_->GetCopyableFootprints(&desc,0,count,0,layouts.data(),rows.data(),row_bytes.data(),&total);
    auto staging=buffer(size_t(total)); void* mapped=nullptr; D3D12_RANGE empty{}; check(staging->Map(0,&empty,&mapped),"Map texture upload");
    for (UINT mip=0;mip<count;++mip) {
        const auto& level=pixels?pixels->levels[mip]:fallback;
        if (level.width!=std::max(1u,first.width>>mip) || level.height!=std::max(1u,first.height>>mip) || level.rgba.size()!=size_t(row_bytes[mip])*rows[mip]) { staging->Unmap(0,nullptr); throw std::invalid_argument("Invalid owned DirectX mip chain"); }
        for (UINT row=0;row<rows[mip];++row) std::memcpy(static_cast<std::byte*>(mapped)+layouts[mip].Offset+size_t(row)*layouts[mip].Footprint.RowPitch,level.rgba.data()+size_t(row)*row_bytes[mip],size_t(row_bytes[mip]));
        D3D12_TEXTURE_COPY_LOCATION destination{}; destination.pResource=result->resource.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; destination.SubresourceIndex=mip;
        D3D12_TEXTURE_COPY_LOCATION source{}; source.pResource=staging.Get(); source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; source.PlacedFootprint=layouts[mip];
        slot.command->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
    }
    staging->Unmap(0,nullptr); slot.resources.push_back(staging);
    transition(slot,*result,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); return result;
}
inline D3D12Renderer::Image* D3D12Renderer::texture(Slot& slot,const std::shared_ptr<const gx::TexturePixels>& pixels) {
    if (!pixels) { if (!white_) white_=upload_texture(slot,nullptr); return white_.get(); }
    if (pixels->gpu_only) {
        if (const auto copy=copies_.find(pixels.get());copy!=copies_.end() && copy->second->source.lock()==pixels) return copy->second.get();
        if (const auto alias=aliases_.find(pixels.get());alias!=aliases_.end() && alias->second.requested.lock()==pixels) {
            if (alias->second.image) return alias->second.image.get();
            if (!black_) { gx::TexturePixels black; black.levels.push_back({1,1,{0,0,0,0}}); black_=upload_texture(slot,&black); }
            return black_.get();
        }
        if (lost_.contains(pixels.get())) {
            if (!black_) { gx::TexturePixels black; black.levels.push_back({1,1,{0,0,0,0}}); black_=upload_texture(slot,&black); }
            return black_.get();
        }
        throw std::invalid_argument("DirectX EFB texture sampled before its copy");
    }
    auto& cached=textures_[pixels.get()];
    if (!cached || cached->source.lock()!=pixels) { cached=upload_texture(slot,pixels.get()); cached->source=pixels; }
    return cached.get();
}
inline std::shared_ptr<D3D12Renderer::Image> D3D12Renderer::image_owner(const std::shared_ptr<const gx::TexturePixels>& pixels) {
    if (!pixels) return white_;
    if (pixels->gpu_only) {
        if (const auto copy=copies_.find(pixels.get());copy!=copies_.end() && copy->second->source.lock()==pixels) return copy->second;
        if (const auto alias=aliases_.find(pixels.get());alias!=aliases_.end() && alias->second.requested.lock()==pixels)
            return alias->second.image?alias->second.image:black_;
        return black_;
    }
    if (const auto found=textures_.find(pixels.get());found!=textures_.end() && found->second && found->second->source.lock()==pixels) return found->second;
    return {};
}
inline std::shared_ptr<D3D12Renderer::Image> D3D12Renderer::copy_texture(Slot& slot,const gx::TextureCopy& request) {
    using namespace d3d_detail;
    const auto& target=request.target; if (!target || !target->gpu_only) throw std::invalid_argument("Invalid DirectX EFB copy target"); target->wait();
    if (target->levels.empty() || target->levels.size()>15 || target->bc7 || unsigned(target->channels)>unsigned(gx::TextureChannels::gb8)) throw std::invalid_argument("Invalid DirectX EFB copy format");
    const auto& first=target->levels.front();
    if (!first.width || !first.height || first.width>1024 || first.height>1024) throw std::invalid_argument("Invalid GX EFB copy extent");
    for (size_t i=0;i<target->levels.size();++i) if (target->levels[i].width!=std::max(1u,first.width>>i) || target->levels[i].height!=std::max(1u,first.height>>i) || !target->levels[i].rgba.empty()) throw std::invalid_argument("Invalid GX EFB copy mip chain");
    const uint32_t width=std::max(1u,uint32_t((uint64_t(first.width)*efb_->width+320)/640)),height=std::max(1u,uint32_t((uint64_t(first.height)*efb_->height+240)/480));
    const UINT mips=std::min(UINT(target->levels.size()),UINT(std::bit_width(std::max(width,height))));
    const auto matches=[&](const auto& candidate) { return candidate->width==width && candidate->height==height && candidate->mips==mips && candidate->format==color_format && candidate->channels==target->channels; };
    std::shared_ptr<Image> copy;
    if (const auto recycled=std::find_if(recycled_copies_.begin(),recycled_copies_.end(),matches);recycled!=recycled_copies_.end()) {
        copy=std::move(*recycled); recycled_copies_.erase(recycled); recycled_copy_bytes_-=copy->allocation_size;
    } else {
        const auto completed=fence_->GetCompletedValue();
        for (auto at=copies_.begin();at!=copies_.end();++at) {
            if (matches(at->second) && at->second->source.expired() && at->second.use_count()==1 && at->second->written<=completed) {
                copy=std::move(at->second); copies_.erase(at); forget_copy_address(*copy); break;
            }
        }
    }
    if (!copy) copy=image(width,height,mips,color_format,true);
    copy->source=target; copy->channels=target->channels; copy->guest_address=target->guest_address;
    const auto source=efb_;
    blit(slot,*source,0,*copy,0,copy_uv(request.source,source->width,source->height),uint32_t(target->channels),true,{},uint32_t(target->copy_flags));
    // Extended channels already store final GX-decoded RGBA, so mip levels are plain copies.
    const uint32_t mip_channels=unsigned(target->channels)>2?0u:uint32_t(target->channels);
    for (UINT mip=1;mip<copy->mips;++mip) blit(slot,*copy,mip-1,*copy,mip,{0,0,1,1},mip_channels,true,{},0u);
    transition(slot,*copy,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); slot.images.push_back(copy);
    copy->written=next_fence_;
    copies_[target.get()]=copy; aliases_.erase(target.get()); if (target->guest_address) latest_copies_[target->guest_address]=copy;
    return copy;
}
inline void D3D12Renderer::forget_copy_address(const Image& image) {
    if (const auto latest=latest_copies_.find(image.guest_address);latest!=latest_copies_.end() && latest->second.lock().get()==&image) latest_copies_.erase(latest);
}
inline void D3D12Renderer::recycle_copy(std::shared_ptr<Image> copy) {
    forget_copy_address(*copy);
    const double factor=efb_?std::max(efb_->width/640.0,efb_->height/480.0):1;
    const auto budget=uint64_t(std::min(double(uint64_t(512)<<20),double(uint64_t(64)<<20)*factor*factor));
    if (recycled_copies_.size()>=32 || recycled_copy_bytes_>=budget || copy->allocation_size>budget-recycled_copy_bytes_) return;
    copy->source.reset(); copy->written=0; copy->guest_address=0;
    recycled_copies_.push_back(std::move(copy)); recycled_copy_bytes_+=recycled_copies_.back()->allocation_size;
}
inline ID3D12PipelineState* D3D12Renderer::pipeline(const gx::DrawPacket& draw,bool alpha_pass,const TevWords* tev) {
    auto blend=draw.blend; const auto cull=draw.state->cull;
    if (blend.mode>3 || blend.source>7 || blend.destination>7 || blend.logic>15 || cull>3) throw std::invalid_argument("Invalid DirectX GX state");
    if (alpha_pass) blend={0,1,0,3,false,true}; else if (draw.uniforms->pixel[2]&256) blend.alpha_write=false;
    if (blend.mode!=1) { blend.source=1; blend.destination=0; } if (blend.mode!=2) blend.logic=3;
    auto depth=draw.uniforms->pixel[1]&31;
    if (alpha_pass) { if ((depth&17)==17) depth=5; else depth&=~16u; }
    bool lines=false;
    switch (draw.primitive) { case 0x80: case 0x90: case 0x98: case 0xA0: break; case 0xA8: case 0xB0: lines=true; break; default: throw std::invalid_argument("Unsupported DirectX GX primitive"); }
    const bool decal=decal_depth_bias(blend.mode,depth);
    const uint64_t key=blend.mode|(uint32_t(blend.source)<<2)|(uint32_t(blend.destination)<<5)|(uint32_t(blend.logic)<<8)|(uint32_t(blend.color_write)<<12)|(uint32_t(blend.alpha_write)<<13)|(uint32_t(cull)<<14)|(depth<<16)|(uint32_t(lines)<<21)|(uint32_t(alpha_pass)<<23)|(uint64_t(decal)<<26);
    ID3D12PipelineState* uber=nullptr;
    if (const auto found=pipelines_.find(key);found!=pipelines_.end()) uber=found->second.Get();
    TevShaders::Bytecode spec_code; SpecKey spec_key{};
    if (tev && tev_ && blend.mode!=2) {
        if (const auto* entry=tev_->get(0,*tev); entry && entry->code) {
            spec_key={key,entry->code.get()};
            if (const auto found=spec_pipelines_.find(spec_key);found!=spec_pipelines_.end()) { if (found->second) return found->second.Get(); }
            else if (spec_pending_.insert(spec_key).second) spec_code=entry->code;
        }
    }
    if (uber && !spec_code) return uber;
    static const std::array<D3D12_INPUT_ELEMENT_DESC,14> input=[] {
        std::array<D3D12_INPUT_ELEMENT_DESC,14> layout{{
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(gx::GpuMeshVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,UINT(offsetof(gx::GpuMeshVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDINDICES",0,DXGI_FORMAT_R32_UINT,0,UINT(offsetof(gx::GpuMeshVertex,row)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDINDICES",1,DXGI_FORMAT_R32G32_UINT,0,UINT(offsetof(gx::GpuMeshVertex,texture_matrix)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",1,DXGI_FORMAT_R8G8B8A8_UNORM,0,UINT(offsetof(gx::GpuMeshVertex,color1)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",1,DXGI_FORMAT_R32G32B32_FLOAT,0,UINT(offsetof(gx::GpuMeshVertex,object_normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}}};
        for (UINT i=0;i<8;++i) layout[6+i]={"TEXCOORD",UINT(3+i),DXGI_FORMAT_R32G32_FLOAT,0,UINT(offsetof(gx::GpuMeshVertex,texcoords)+i*8),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0};
        return layout;
    }();
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{}; desc.pRootSignature=root_.Get(); desc.VS={vertex_shader_.data(),vertex_shader_.size()}; desc.PS={pixel_shader_.data(),pixel_shader_.size()};
    if (blend.mode==2) desc.PS={logic_pixel_.data(),logic_pixel_.size()};
    desc.InputLayout={input.data(),UINT(input.size())}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
    desc.PrimitiveTopologyType=lines?D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE:D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.CullMode=cull==1?D3D12_CULL_MODE_BACK:cull==2?D3D12_CULL_MODE_FRONT:D3D12_CULL_MODE_NONE;
    desc.RasterizerState.FrontCounterClockwise=FALSE; desc.RasterizerState.DepthClipEnable=TRUE;
    if (decal) { desc.RasterizerState.DepthBias=kDecalDepthBias; desc.RasterizerState.SlopeScaledDepthBias=kDecalSlopeBias; }
    desc.NumRenderTargets=1; desc.RTVFormats[0]=blend.mode==2?DXGI_FORMAT_R8G8B8A8_UINT:d3d_detail::color_format; desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
    desc.DepthStencilState.DepthEnable=(depth&1)!=0; desc.DepthStencilState.DepthWriteMask=(depth&16)?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
    desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC(((depth>>1)&7)+1);
    const D3D12_BLEND sources[]{D3D12_BLEND_ZERO,D3D12_BLEND_ONE,D3D12_BLEND_DEST_COLOR,D3D12_BLEND_INV_DEST_COLOR,D3D12_BLEND_SRC_ALPHA,D3D12_BLEND_INV_SRC_ALPHA,D3D12_BLEND_DEST_ALPHA,D3D12_BLEND_INV_DEST_ALPHA};
    const D3D12_BLEND destinations[]{D3D12_BLEND_ZERO,D3D12_BLEND_ONE,D3D12_BLEND_SRC_COLOR,D3D12_BLEND_INV_SRC_COLOR,D3D12_BLEND_SRC_ALPHA,D3D12_BLEND_INV_SRC_ALPHA,D3D12_BLEND_DEST_ALPHA,D3D12_BLEND_INV_DEST_ALPHA};
    const auto alpha_factor=[](D3D12_BLEND factor) { switch (factor) { case D3D12_BLEND_SRC_COLOR: return D3D12_BLEND_SRC_ALPHA; case D3D12_BLEND_INV_SRC_COLOR: return D3D12_BLEND_INV_SRC_ALPHA; case D3D12_BLEND_DEST_COLOR: return D3D12_BLEND_DEST_ALPHA; case D3D12_BLEND_INV_DEST_COLOR: return D3D12_BLEND_INV_DEST_ALPHA; default: return factor; } };
    const D3D12_LOGIC_OP logic[]{D3D12_LOGIC_OP_CLEAR,D3D12_LOGIC_OP_AND,D3D12_LOGIC_OP_AND_REVERSE,D3D12_LOGIC_OP_COPY,D3D12_LOGIC_OP_AND_INVERTED,D3D12_LOGIC_OP_NOOP,D3D12_LOGIC_OP_XOR,D3D12_LOGIC_OP_OR,D3D12_LOGIC_OP_NOR,D3D12_LOGIC_OP_EQUIV,D3D12_LOGIC_OP_INVERT,D3D12_LOGIC_OP_OR_REVERSE,D3D12_LOGIC_OP_COPY_INVERTED,D3D12_LOGIC_OP_OR_INVERTED,D3D12_LOGIC_OP_NAND,D3D12_LOGIC_OP_SET};
    auto& target=desc.BlendState.RenderTarget[0]; target.BlendEnable=blend.mode==1 || blend.mode==3; target.LogicOpEnable=blend.mode==2;
    target.SrcBlend=blend.mode==3?D3D12_BLEND_ONE:sources[blend.source]; target.DestBlend=blend.mode==3?D3D12_BLEND_ONE:destinations[blend.destination];
    target.SrcBlendAlpha=alpha_factor(target.SrcBlend); target.DestBlendAlpha=alpha_factor(target.DestBlend);
    target.BlendOp=target.BlendOpAlpha=blend.mode==3?D3D12_BLEND_OP_REV_SUBTRACT:D3D12_BLEND_OP_ADD; target.LogicOp=logic[blend.logic];
    target.RenderTargetWriteMask=(blend.color_write?7:0)|(blend.alpha_write?8:0);
    if (spec_code) {
        auto specialized=desc;
        specialized.VS={dxbc_vertex_.data(),dxbc_vertex_.size()}; specialized.PS={spec_code->data(),spec_code->size()};
        tev_->post([this,specialized,spec_key,spec_code,device=device_.Get()] {
            Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
            const HRESULT hr=device->CreateGraphicsPipelineState(&specialized,IID_PPV_ARGS(&state));
            if (FAILED(hr)) state.Reset();
            std::lock_guard lock(spec_mutex_); spec_done_.push_back({spec_key,std::move(state)});
        });
        if (tev_->blocking()) { drain_spec(); if (const auto found=spec_pipelines_.find(spec_key);found!=spec_pipelines_.end() && found->second) return found->second.Get(); }
    }
    if (uber) return uber;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
    const auto began=Clock::now();
    const auto created=device_->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&state));
    if (FAILED(created)) stats();
    d3d_detail::check(created,"Create GX DirectX PSO");
    if (const double ms=std::chrono::duration<double,std::milli>(Clock::now()-began).count(); ms>=2) std::fprintf(stderr,"[pipeline] new ubershader PSO compiled on the render thread: %.1f ms\n",ms);
    ++stats_.state_objects; return pipelines_.emplace(key,std::move(state)).first->second.Get();
}
inline void D3D12Renderer::blit(Slot& slot,Image& source,UINT source_mip,Image& destination,UINT destination_mip,const std::array<float,4>& uv,uint32_t channels,bool linear,gxr::RenderExtent area,uint32_t flags) {
    using namespace d3d_detail;
    const bool extended=channels>2 || (channels!=2 && (flags & gx::kCopyFlagEfb)!=0);
    auto& pipeline=extended?extended_blit_pipeline_:blit_pipeline_;
    const auto& vertex_shader=extended?extended_blit_vertex_:blit_vertex_;
    const auto& pixel_shader=extended?extended_blit_pixel_:blit_pixel_;
    if (extended && (vertex_shader.empty() || pixel_shader.empty())) throw std::runtime_error("DirectX extended blit shader unavailable");
    if (!pipeline) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{}; desc.pRootSignature=root_.Get(); desc.VS={vertex_shader.data(),vertex_shader.size()}; desc.PS={pixel_shader.data(),pixel_shader.size()};
        desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1; desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; desc.RasterizerState.DepthClipEnable=TRUE;
        desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        auto& target=desc.BlendState.RenderTarget[0]; target.SrcBlend=target.SrcBlendAlpha=D3D12_BLEND_ONE; target.DestBlend=target.DestBlendAlpha=D3D12_BLEND_ZERO;
        target.BlendOp=target.BlendOpAlpha=D3D12_BLEND_OP_ADD; target.LogicOp=D3D12_LOGIC_OP_NOOP; target.RenderTargetWriteMask=15;
        desc.NumRenderTargets=1; desc.RTVFormats[0]=color_format;
        check(device_->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline)),"Create DirectX blit PSO"); ++stats_.state_objects;
    }
    transition(slot,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,source_mip); transition(slot,destination,D3D12_RESOURCE_STATE_RENDER_TARGET,destination_mip);
    const auto target=rtv(destination,destination_mip); slot.command->OMSetRenderTargets(1,&target,FALSE,nullptr);
    const uint32_t width=area.width?area.width:std::max(1u,destination.width>>destination_mip),height=area.height?area.height:std::max(1u,destination.height>>destination_mip);
    const D3D12_VIEWPORT viewport{0,0,float(width),float(height),0,1}; const D3D12_RECT scissor{0,0,LONG(width),LONG(height)};
    slot.command->RSSetViewports(1,&viewport); slot.command->RSSetScissorRects(1,&scissor);
    struct BlitConstants { std::array<float,4> uv; uint32_t channels,flags,pad[2]; } constants{uv,channels,flags,{}};
    const auto offset=upload(slot,&constants,sizeof constants); slot.command->SetGraphicsRootConstantBufferView(0,slot.upload->GetGPUVirtualAddress()+offset);
    const UINT table=descriptors(slot); srv(slot,table,source,source_mip,1);
    std::array<uint16_t,8> modes{}; modes.fill(linear?256:0); const auto sampler=sampler_table(slot,modes);
    slot.command->SetGraphicsRootDescriptorTable(2,gpu(slot,table)); slot.command->SetGraphicsRootDescriptorTable(3,sampler);
    slot.command->SetPipelineState(pipeline.Get()); slot.command->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); slot.command->DrawInstanced(3,1,0,0);
    bound_.pso=nullptr; bound_.rasterizer_set=false;
}
inline void D3D12Renderer::draw(Slot& slot,const gx::DrawPacket& draw,const gx::FramePacket&,Image& target,Image& depth_target) {
    using namespace d3d_detail;
    const auto vertices=draw.vertex_view(); const auto indices=draw.index_view();
    if (indices.empty() || vertices.empty() || draw.state->cull==3) return;
    if (draw.material.stages>16) throw std::invalid_argument("DirectX TEV stage count exceeds 16");
    const bool indexed=draw.state->descriptors[0]!=gx::Mode::none;
    const size_t vertex_bytes=vertices.size()*sizeof(gx::GpuMeshVertex),index_bytes=indices.size()*sizeof(uint32_t);
    for (auto index:indices) if (index>=vertices.size()) throw std::invalid_argument("DirectX mesh index out of bounds");
    gx::validate_draw_rows(*draw.transforms,indexed,gx::used_rows(vertices),draw.callsite);
    const auto offset=upload(slot,nullptr,vertex_bytes,16); auto* dst=reinterpret_cast<gx::GpuMeshVertex*>(slot.mapped+offset);
    for (size_t i=0;i<vertices.size();++i) dst[i]=gx::mesh_vertex(vertices[i]);
    const D3D12_VERTEX_BUFFER_VIEW vertex_view{slot.upload->GetGPUVirtualAddress()+offset,UINT(vertex_bytes),sizeof(gx::GpuMeshVertex)};
    const auto index_offset=upload(slot,indices.data(),index_bytes,4);
    const D3D12_INDEX_BUFFER_VIEW index_view{slot.upload->GetGPUVirtualAddress()+index_offset,UINT(index_bytes),DXGI_FORMAT_R32_UINT};
    struct Constants { gx::DrawUniform draw; std::array<uint32_t,68> tev{}; } constants;
    static_assert(sizeof(Constants)==2112);
    constants.draw=*draw.uniforms; constants.tev[0]=draw.material.stages;
    { const auto copy_words=gx::copy_scale_words(draw,efb_->width/640.f,efb_->height/480.f); std::copy(copy_words.begin(),copy_words.end(),constants.draw.fog.begin()+gx::kCopyScaleFogWord); }
    for (size_t i=0;i<4;++i) constants.tev[1]|=uint32_t(draw.material.swaps[i])<<(8*i);
    for (size_t i=0;i<draw.material.stages;++i) { const auto& stage=draw.material.stage[i]; constants.tev[2+i*4]=stage.color; constants.tev[3+i*4]=stage.alpha; constants.tev[4+i*4]=stage.order; constants.tev[5+i*4]=stage.konst; }
    const auto constant_offset=upload(slot,&constants,sizeof constants);
    TevWords tev_words; std::copy_n(constants.tev.begin(),66,tev_words.begin()); tev_words[66]=0;
    const gx::Transforms* palette_key=&*draw.transforms;
    if (!slot.palette_cache_valid || slot.palette_cache_key!=palette_key) {
        auto palette=slot.palettes.find(palette_key);
        if (palette==slot.palettes.end()) {
            gx::PaletteBlock block{}; gx::fill_palette(block,*draw.transforms);
            const StructuredView view{upload(slot,&block,sizeof block,16),slot.source_used++}; structured(slot,view.descriptor,view.offset,129);
            palette=slot.palettes.emplace(palette_key,view).first;
        }
        slot.palette_cache_key=palette_key; slot.palette_cache_view=palette->second; slot.palette_cache_valid=true;
    }
    const StructuredView palette_view=slot.palette_cache_view;
    std::array<uint16_t,8> modes{};
    std::array<Image*,8> sampled{};
    std::array<const std::shared_ptr<const gx::TexturePixels>*,8> sampled_sources{};
    TextureTableKey table_key{};
    for (UINT map=0;map<8;++map) {
        const std::shared_ptr<const gx::TexturePixels>& source=map?draw.texture_maps[map-1]:draw.texture;
        sampled_sources[map]=&source;
        sampled[map]=texture(slot,source); transition(slot,*sampled[map],D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        table_key[map]=reinterpret_cast<uintptr_t>(sampled[map]);
        const auto wrap=draw.texture_wrap[map];
        if ((wrap&3)>2 || ((wrap>>2)&3)>2 || ((wrap>>5)&3)>2) throw std::invalid_argument("Invalid DirectX texture wrap");
        modes[map]=uint16_t(wrap);
    }
    const auto sampler=sampler_table(slot,modes);
    if (bound_.samplers.ptr!=sampler.ptr) { slot.command->SetGraphicsRootDescriptorTable(3,sampler); bound_.samplers=sampler; }
    DrawPush push; push.projection=draw.transforms->projection; push.current_row=draw.transforms->current; push.indexed=indexed;
    StructuredView bank_view=palette_view;
    if (gx::has_texture_matrix_index(*draw.state)) {
        if (!draw.texture_bank) throw std::invalid_argument("Indexed texture matrix has no bank");
        const gx::TextureBank* bank_key=draw.texture_bank.get();
        if (!slot.bank_cache_valid || slot.bank_cache_key!=bank_key) {
            auto bank=slot.banks.find(bank_key);
            if (bank==slot.banks.end()) {
                const StructuredView view{upload(slot,draw.texture_bank.get(),sizeof(gx::TextureBank),16),slot.source_used++}; structured(slot,view.descriptor,view.offset,378);
                bank=slot.banks.emplace(bank_key,view).first;
            }
            slot.bank_cache_key=bank_key; slot.bank_cache_view=bank->second; slot.bank_cache_valid=true;
        }
        bank_view=slot.bank_cache_view; push.bank=0;
    }
    table_key[8]=palette_view.offset; table_key[9]=bank_view.offset; table_key[10]=0;
    UINT table;
    if (slot.table_cache_valid && slot.table_cache_key==table_key) {
        table=slot.table_cache_index;
    } else {
        auto cached_table=slot.texture_tables.find(table_key);
        if (cached_table==slot.texture_tables.end()) {
            const UINT first=descriptors(slot),count=texture_registers;
            std::array<D3D12_CPU_DESCRIPTOR_HANDLE,texture_registers> sources{};
            for (UINT map=0;map<8;++map) {
                sources[map]=sampled_view(*sampled[map]);
                if (auto owner=image_owner(*sampled_sources[map])) slot.images.push_back(std::move(owner));
            }
            sources[8]=source_cpu(slot,palette_view.descriptor); sources[9]=source_cpu(slot,bank_view.descriptor); sources[10]=source_cpu(slot,palette_view.descriptor);
            const auto destination=cpu(slot,first);
            device_->CopyDescriptors(1,&destination,&count,count,sources.data(),nullptr,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            cached_table=slot.texture_tables.emplace(table_key,first).first;
        }
        table=cached_table->second;
        slot.table_cache_key=table_key; slot.table_cache_index=table; slot.table_cache_valid=true;
    }
    const auto v=draw.state->viewport.value_or(std::array<float,6>{0,0,640,480,0,1});
    if (!std::all_of(v.begin(),v.end(),[](float value) { return std::isfinite(value); }) || v[2]<=0 || v[3]<=0) throw std::invalid_argument("Invalid DirectX viewport");
    auto area=efb_viewport(v,target.width,target.height);
    D3D12_VIEWPORT viewport{area.x,area.y,area.width,area.height,std::clamp(v[4],0.f,1.f),std::clamp(v[5],0.f,1.f)};
    D3D12_RECT scissor{0,0,LONG(target.width),LONG(target.height)};
    if (draw.state->scissor) {
        const auto& s=*draw.state->scissor;
        scissor.left=LONG(std::clamp<int64_t>(int64_t(s[0])*target.width/640,0,target.width)); scissor.top=LONG(std::clamp<int64_t>(int64_t(s[1])*target.height/480,0,target.height));
        scissor.right=LONG(std::clamp<int64_t>((int64_t(s[0])+s[2])*target.width/640,scissor.left,target.width)); scissor.bottom=LONG(std::clamp<int64_t>((int64_t(s[1])+s[3])*target.height/480,scissor.top,target.height));
    }
    const auto adjusted=native_viewport({viewport.TopLeftX,viewport.TopLeftY,viewport.Width,viewport.Height},push.projection,push.shift);
    viewport.TopLeftX=adjusted.viewport.x; viewport.TopLeftY=adjusted.viewport.y; viewport.Width=adjusted.viewport.width; viewport.Height=adjusted.viewport.height;
    scissor.left=std::max(scissor.left,LONG(adjusted.clip[0])); scissor.top=std::max(scissor.top,LONG(adjusted.clip[1]));
    scissor.right=std::max(scissor.left,std::min(scissor.right,LONG(adjusted.clip[2]))); scissor.bottom=std::max(scissor.top,std::min(scissor.bottom,LONG(adjusted.clip[3])));
    push.viewport[0]=viewport.TopLeftX; push.viewport[1]=viewport.TopLeftY; push.viewport[2]=viewport.Width; push.viewport[3]=viewport.Height;
    const auto push_offset=upload(slot,&push,sizeof push);
    transition(slot,target,D3D12_RESOURCE_STATE_RENDER_TARGET); transition(slot,depth_target,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    const auto depth=depth_target.views->GetCPUDescriptorHandleForHeapStart();
    const auto color=draw.blend.mode==2?logic_rtv(target):rtv(target);
    bind_targets(slot,1,color,depth);
    if (!bound_.rasterizer_set || std::memcmp(&bound_.viewport,&viewport,sizeof viewport)) { slot.command->RSSetViewports(1,&viewport); bound_.viewport=viewport; }
    if (!bound_.rasterizer_set || std::memcmp(&bound_.scissor,&scissor,sizeof scissor)) { slot.command->RSSetScissorRects(1,&scissor); bound_.scissor=scissor; }
    bound_.rasterizer_set=true;
    slot.command->SetGraphicsRootConstantBufferView(0,slot.upload->GetGPUVirtualAddress()+constant_offset); slot.command->SetGraphicsRootConstantBufferView(1,slot.upload->GetGPUVirtualAddress()+push_offset);
    const auto textures=gpu(slot,table);
    if (bound_.textures.ptr!=textures.ptr) { slot.command->SetGraphicsRootDescriptorTable(2,textures); bound_.textures=textures; }
    if (std::memcmp(&bound_.vertex,&vertex_view,sizeof vertex_view)) { slot.command->IASetVertexBuffers(0,1,&vertex_view); bound_.vertex=vertex_view; }
    if (std::memcmp(&bound_.index,&index_view,sizeof index_view)) { slot.command->IASetIndexBuffer(&index_view); bound_.index=index_view; }
    const auto topology=draw.primitive==0xA8 || draw.primitive==0xB0?D3D_PRIMITIVE_TOPOLOGY_LINELIST:D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    if (bound_.topology!=topology) { slot.command->IASetPrimitiveTopology(topology); bound_.topology=topology; }
    const auto depth_bits=draw.uniforms->pixel[1]&31;
    bind_pso(slot,pipeline(draw,false,&tev_words)); slot.command->DrawIndexedInstanced(UINT(indices.size()),1,0,0,0);
    if ((draw.uniforms->pixel[2]&256) && draw.blend.alpha_write && !((depth_bits&1) && ((depth_bits>>1)&7)==0)) {
        if (draw.blend.mode==2) { const auto rt=rtv(target); bind_targets(slot,1,rt,depth); }
        push.alpha_pass=1; const auto alpha_offset=upload(slot,&push,sizeof push);
        slot.command->SetGraphicsRootConstantBufferView(1,slot.upload->GetGPUVirtualAddress()+alpha_offset); tev_words[66]=1; bind_pso(slot,pipeline(draw,true,&tev_words)); slot.command->DrawIndexedInstanced(UINT(indices.size()),1,0,0,0);
    }
}
inline void D3D12Renderer::clear(Slot& slot,const gx::FramePacket& packet,const D3D12_RECT* region) {
    transition(slot,*efb_,D3D12_RESOURCE_STATE_RENDER_TARGET);
    transition(slot,*depth_,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    float color[4]; for (size_t i=0;i<4;++i) color[i]=packet.clear_color[i]/255.f;
    slot.command->ClearRenderTargetView(rtv(*efb_),color,region?1:0,region);
    slot.command->ClearDepthStencilView(depth_->views->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,packet.clear_depth/float(0xFFFFFF),0,region?1:0,region);
    bound_.pso=nullptr; bound_.rasterizer_set=false;
}
inline bool D3D12Renderer::render(const gx::FramePacket& packet,bool display,uint64_t submission_serial) {
    using namespace d3d_detail;
    if (!initialized_) throw std::logic_error("DirectX renderer is not initialized");
    if (!width_ || !height_) return false;
    const uint64_t serial=submission_serial?submission_serial:packet.serial;
    if (!serial || serial<=last_serial_) throw std::invalid_argument("DirectX submission serial must increase");
    if (packet.clear_depth>0xFFFFFF) throw std::invalid_argument("Invalid DirectX EFB clear depth");
    const auto valid_region=[](const std::array<uint32_t,4>& r) { return r[2] && r[3] && r[0]<640 && r[1]<480 && r[2]<=640-r[0] && r[3]<=480-r[1]; };
    if ((packet.present || packet.clear_only) && !valid_region(packet.display_source)) throw std::invalid_argument("Invalid DirectX display copy rectangle");
    // GXSetTexCopySrc does not bounds-check; out-of-range origins/extents clamp to the EFB edge in the blit sampler (linear clamp).
    if (packet.texture_copy) {
        const auto& r=packet.texture_copy->source;
        if (!r[2] || !r[3]) throw std::invalid_argument("Invalid DirectX EFB copy rectangle");
    }
    if (output_dirty_) rebuild_output();
    const auto start=Clock::now();
    drain_spec();
    size_t bytes=16384;
    for (const auto& d:packet.draws) {
        const size_t geometry=d.vertex_view().size()*sizeof(gx::GpuMeshVertex)+d.index_view().size()*sizeof(uint32_t);
        if (geometry>256ull*1024*1024 || bytes>512ull*1024*1024-geometry) throw std::invalid_argument("DirectX packet geometry exceeds capacity");
        bytes+=geometry+16384;
    }
    if (packet.draws.size()>80000) throw std::invalid_argument("DirectX packet has too many draws");
    Slot* available=nullptr;
    available=begin(bytes,UINT((packet.draws.size()+64)*texture_registers));
    if (!available) { idle(); available=begin(bytes,UINT((packet.draws.size()+64)*texture_registers)); if (!available) return false; }
    Slot& slot=*available;
    try {
        if (!efb_initialized_) { clear(slot,packet,nullptr); efb_initialized_=true; }
        bound_={};
        for (const auto& d:packet.draws) draw(slot,d,packet,*efb_,*depth_);
        std::shared_ptr<Image> copy;
        if (packet.texture_copy) copy=copy_texture(slot,*packet.texture_copy);
        const bool copied=packet.present && display;
        const bool present=copied;
        if (copied) {
            const auto& r=packet.display_source;
            if (packet.black_output) { transition(slot,*output_,D3D12_RESOURCE_STATE_RENDER_TARGET); const float black[4]{}; slot.command->ClearRenderTargetView(rtv(*output_),black,0,nullptr); }
            else blit(slot,*efb_,0,*output_,0,copy_uv(r,efb_->width,efb_->height),0,false);
            const auto backbuffer=swapchain_->GetCurrentBackBufferIndex();
            transition(slot,*output_,D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; barrier.Transition={backbuffers_[backbuffer].Get(),0,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST}; slot.command->ResourceBarrier(1,&barrier);
            slot.command->CopyResource(backbuffers_[backbuffer].Get(),output_->resource.Get()); std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); slot.command->ResourceBarrier(1,&barrier);
        }
        if (packet.clear_after_copy && (packet.present || packet.texture_copy || packet.clear_only)) {
            const auto& r=packet.texture_copy?packet.texture_copy->source:packet.display_source;
            const LONG maxX=LONG(efb_->width),maxY=LONG(efb_->height);
            const LONG left=std::clamp<LONG>(LONG(uint64_t(r[0])*efb_->width/640),0,maxX-1),top=std::clamp<LONG>(LONG(uint64_t(r[1])*efb_->height/480),0,maxY-1);
            const D3D12_RECT rectangle{left,top,std::clamp<LONG>(LONG(uint64_t(r[0]+r[2])*efb_->width/640),left+1,maxX),std::clamp<LONG>(LONG(uint64_t(r[1]+r[3])*efb_->height/480),top+1,maxY)};
            clear(slot,packet,&rectangle);
        }
        uint64_t written=0; written=submit(slot,serial); if (copy) copy->written=written;
        last_serial_=serial; last_efb_=serial;
        if (copied) last_output_=serial;
        stats_.submit_ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        if (present) {
            const auto before=Clock::now();
            check(swapchain_->Present(0,tearing_?DXGI_PRESENT_ALLOW_TEARING:0),"Present DirectX frame");
            stats_.present_ms=std::chrono::duration<double,std::milli>(Clock::now()-before).count(); ++stats_.presentations; last_output_=serial;
        }
        return true;
    } catch (...) {
        // A mid-recording exception leaves the command list open; close it so the
        // allocator can be reset on the next packet instead of failing permanently.
        slot.command->Close();
        throw;
    }
}
inline bool D3D12Renderer::present_rgba(const gx::TexturePixels& pixels,uint64_t submission_serial) {
    using namespace d3d_detail;
    if (!initialized_) throw std::logic_error("DirectX renderer is not initialized");
    if (!width_ || !height_) return false;
    if (!submission_serial || submission_serial<=last_serial_) throw std::invalid_argument("DirectX submission serial must increase");
    if (pixels.gpu_only || pixels.channels!=gx::TextureChannels::rgba || pixels.levels.size()!=1 || !pixels.levels[0].width || !pixels.levels[0].height)
        throw std::invalid_argument("Invalid DirectX raw frame pixels");
    if (output_dirty_) rebuild_output();
    const auto start=Clock::now();
    Slot* available=begin(65536,texture_registers);
    if (!available) { idle(); available=begin(65536,texture_registers); if (!available) return false; }
    Slot& slot=*available;
    try {
        auto source=upload_texture(slot,&pixels);
        slot.images.push_back(source);
        blit(slot,*source,0,*output_,0,{0,0,1,1},0,false);
        const auto backbuffer=swapchain_->GetCurrentBackBufferIndex();
        transition(slot,*output_,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; barrier.Transition={backbuffers_[backbuffer].Get(),0,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST}; slot.command->ResourceBarrier(1,&barrier);
        slot.command->CopyResource(backbuffers_[backbuffer].Get(),output_->resource.Get()); std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); slot.command->ResourceBarrier(1,&barrier);
        submit(slot,submission_serial);
        last_serial_=submission_serial; last_output_=submission_serial;
        stats_.submit_ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        const auto before=Clock::now();
        check(swapchain_->Present(0,tearing_?DXGI_PRESENT_ALLOW_TEARING:0),"Present DirectX frame");
        stats_.present_ms=std::chrono::duration<double,std::milli>(Clock::now()-before).count(); ++stats_.presentations;
        return true;
    } catch (...) {
        slot.command->Close();
        throw;
    }
}
inline void D3D12Renderer::rebuild_output() {
    using namespace d3d_detail;
    if (!width_ || !height_) return;
    idle();
    for (auto& resource:backbuffers_) resource.Reset(); backbuffer_views_.Reset();
    check(swapchain_->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709),"Reset DirectX output color space");
    check(swapchain_->ResizeBuffers(2,width_,height_,color_format,tearing_?DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING:0),"Resize DirectX output");
    check(swapchain_->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709),"DirectX output color space");
    backbuffer_views_=heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,UINT(backbuffers_.size()));
    for (UINT i=0;i<backbuffers_.size();++i) {
        check(swapchain_->GetBuffer(i,IID_PPV_ARGS(&backbuffers_[i])),"DirectX output backbuffer");
        auto handle=backbuffer_views_->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=size_t(i)*rtv_stride_;
        device_->CreateRenderTargetView(backbuffers_[i].Get(),nullptr,handle);
    }
    if (!output_ || output_->width!=width_ || output_->height!=height_) output_=image(width_,height_,1,color_format,true);
    last_output_=0; output_dirty_=false;
}
inline void D3D12Renderer::resize(uint32_t width,uint32_t height) {
    if (width==width_ && height==height_) return;
    idle(); width_=width; height_=height; output_dirty_=true;
    if (!width || !height) return;
    rebuild_output();
}
inline void D3D12Renderer::set_render_scale(double scale) {
    scale=device_render_scale(scale,16384,aspect_);
    if (scale_==scale) return;
    idle(); scale_=scale;
    if (device_) {
        for (const auto& item:copies_) lost_.insert(item.first);
        copies_.clear(); aliases_.clear(); latest_copies_.clear();
        recycled_copies_.clear(); recycled_copy_bytes_=0;
        const auto extent=manual_render_extent(scale_,aspect_); const auto height=uint32_t(std::llround(960*scale_));
        efb_=image(extent.width,height,1,d3d_detail::color_format,true,false,true); depth_=image(extent.width,height,1,DXGI_FORMAT_D32_FLOAT,false,true); efb_initialized_=false; last_efb_=0;
        samplers();
    }
}
inline void D3D12Renderer::drain_spec() {
    std::lock_guard lock(spec_mutex_);
    for (auto& done:spec_done_) { spec_pipelines_[done.key]=std::move(done.state); ++stats_.state_objects; }
    spec_done_.clear();
}
inline std::vector<uint64_t> D3D12Renderer::poll_completions() { collect(); auto result=std::move(completed_); completed_.clear(); return result; }
inline bool D3D12Renderer::wait_for_pending(uint64_t timeout_ns) {
    collect(); uint64_t first=UINT64_MAX; for (const auto& slot:slots_) if (slot.fence) first=std::min(first,slot.fence);
    return first!=UINT64_MAX && wait(first,timeout_ns);
}
inline std::vector<std::byte> D3D12Renderer::readback(Image& target) {
    using namespace d3d_detail;
    idle();
    const auto desc=target.resource->GetDesc(); D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT rows=0; UINT64 row_bytes=0,total=0;
    device_->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&row_bytes,&total); auto staging=buffer(size_t(total),D3D12_HEAP_TYPE_READBACK);
    Slot* slot=begin(65536,texture_registers); if (!slot) throw std::logic_error("DirectX idle did not retire commands");
    transition(*slot,target,D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION source{}; source.pResource=target.resource.Get(); source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION destination{}; destination.pResource=staging.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; destination.PlacedFootprint=footprint;
    slot->command->CopyTextureRegion(&destination,0,0,0,&source,nullptr); wait(submit(*slot,0),UINT64_MAX);
    std::vector<std::byte> result(size_t(row_bytes)*rows);
    void* mapped=nullptr; D3D12_RANGE range{0,size_t(total)}; check(staging->Map(0,&range,&mapped),"Map DirectX readback");
    for (UINT row=0;row<rows;++row) std::memcpy(result.data()+size_t(row)*size_t(row_bytes),static_cast<std::byte*>(mapped)+footprint.Offset+size_t(row)*footprint.Footprint.RowPitch,size_t(row_bytes));
    D3D12_RANGE empty{}; staging->Unmap(0,&empty); return result;
}
inline gxr::RenderPixels D3D12Renderer::capture(uint64_t serial,bool efb) {
    using namespace d3d_detail;
    if (!serial || serial!=(efb?last_efb_:last_output_)) throw std::invalid_argument("DirectX capture serial is no longer retained");
    idle(); auto target=efb?efb_:output_;
    const auto desc=target->resource->GetDesc(); D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT rows=0; UINT64 row_bytes=0,total=0;
    device_->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&row_bytes,&total); auto readback_target=buffer(size_t(total),D3D12_HEAP_TYPE_READBACK);
    Slot* slot=begin(65536,texture_registers); if (!slot) throw std::logic_error("DirectX idle did not retire commands");
    transition(*slot,*target,D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION source{}; source.pResource=target->resource.Get(); source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION destination{}; destination.pResource=readback_target.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; destination.PlacedFootprint=footprint;
    slot->command->CopyTextureRegion(&destination,0,0,0,&source,nullptr); wait(submit(*slot,0),UINT64_MAX);
    gxr::RenderPixels pixels; pixels.serial=serial; pixels.width=target->width; pixels.height=target->height; pixels.rgba.resize(size_t(pixels.width)*pixels.height*4);
    void* mapped=nullptr; D3D12_RANGE range{0,size_t(total)}; check(readback_target->Map(0,&range,&mapped),"Map DirectX readback");
    for (UINT row=0;row<rows;++row) std::memcpy(pixels.rgba.data()+size_t(row)*pixels.width*4,static_cast<std::byte*>(mapped)+footprint.Offset+size_t(row)*footprint.Footprint.RowPitch,size_t(row_bytes));
    D3D12_RANGE empty{}; readback_target->Unmap(0,&empty); return pixels;
}
inline NativeStats D3D12Renderer::stats() const {
    NativeStats result=stats_;
    return result;
}
inline void D3D12Renderer::shutdown() {
    using namespace d3d_detail;
    if (!device_) return;
    idle(); initialized_=false;
    tev_.reset(); { std::lock_guard lock(spec_mutex_); spec_done_.clear(); } spec_pipelines_.clear(); spec_pending_.clear(); dxbc_vertex_.clear();
    for (auto& slot:slots_) { if (slot.upload) slot.upload->Unmap(0,nullptr); slot={}; }
    textures_.clear(); copies_.clear(); aliases_.clear(); latest_copies_.clear(); pipelines_.clear(); lost_.clear();
    recycled_copies_.clear(); recycled_copy_bytes_=0;
    efb_.reset(); depth_.reset(); output_.reset(); white_.reset(); black_.reset(); blit_pipeline_.Reset(); extended_blit_pipeline_.Reset();
    extended_blit_vertex_.clear(); extended_blit_pixel_.clear();
    for (auto& resource:backbuffers_) resource.Reset(); backbuffer_views_.Reset();
    output_dirty_=true;
    swapchain_.Reset();
    queries_.Reset(); root_.Reset(); samplers_.Reset(); queue_.Reset(); fence_.Reset();
    device_.Reset();
    if (event_) { CloseHandle(event_); event_=nullptr; }
    width_=height_=0; last_serial_=last_efb_=last_output_=0;
    std::lock_guard lock(spec_mutex_); spec_done_.clear();
}
} // namespace gxr
