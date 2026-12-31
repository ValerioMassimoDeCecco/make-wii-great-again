#pragma once
// Derived from GPL-3.0-or-later D3D12 renderer sources (commit d5b1cc6dd7b72499a075814f61c52c39cec92f74).
// Native TEV shader compilation; see LICENSE.
// Trimmed for Make Wii Great Again: one variant (scene-less DirectX packets), embedded HLSL
// from gx_d3d12_shaders_data.hpp, in-memory shader cache only.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include "gx_d3d12_types.hpp"
#include "gx_d3d12_shaders_data.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace gxr {
using TevWords=std::array<uint32_t,67>;
class TevShaders {
public:
    static constexpr size_t kVariants=1;
    using Bytecode=std::shared_ptr<const std::vector<std::byte>>;
    struct Entry { Bytecode code; std::shared_ptr<void> object; };
    using Finish=std::function<std::shared_ptr<void>(const Bytecode&)>;
    explicit TevShaders(Finish finish={},bool blocking=false) : finish_(std::move(finish)), blocking_(blocking) {
        sources_.emplace_back(shaders::kSmokeSpecHlsl());
        if (sources_.back().empty()) sources_.clear();
        const unsigned threads=blocking_ ? 0u : std::clamp(std::thread::hardware_concurrency()/4,2u,4u);
        for (unsigned i=0;i<threads;++i) workers_.emplace_back([this] { run(); });
    }
    ~TevShaders() {
        { std::lock_guard lock(mutex_); stop_=true; queue_.clear(); }
        wake_.notify_all();
        for (auto& worker:workers_) worker.join();
    }
    bool available() const { return !sources_.empty(); }
    bool blocking() const { return blocking_; }
    const Entry* get(size_t variant,const TevWords& words);
    void post(std::function<void()> task);
    size_t compiled() const { std::lock_guard lock(mutex_); return compiled_; }
    size_t pending() const { std::lock_guard lock(mutex_); return queue_.size()+running_; }
    static std::string prelude(const TevWords& words) {
        std::string text="static const uint uc_tev[67]={";
        char number[16];
        for (size_t i=0;i<words.size();++i) { std::snprintf(number,sizeof number,"%s%uu",i?",":"",words[i]); text+=number; }
        return text+"};\n#define UC_TEV(i) uc_tev[i]\n";
    }
private:
    struct Key {
        uint32_t variant; TevWords words;
        bool operator==(const Key&) const=default;
    };
    struct KeyHash {
        size_t operator()(const Key& key) const {
            uint64_t hash=14695981039346656037ull;
            const auto mix=[&](uint32_t word) { hash^=word; hash*=1099511628211ull; };
            mix(key.variant);
            for (uint32_t word:key.words) mix(word);
            return size_t(hash);
        }
    };
    struct Slot { Entry entry; bool ready=false; };
    struct Job { Key key{}; Bytecode code; bool seed=false; std::function<void()> task; };
    Bytecode compile(const Key& key,std::string& error) const {
        std::string source=prelude(key.words)+sources_[key.variant];
        Microsoft::WRL::ComPtr<ID3DBlob> code,messages;
        const HRESULT result=D3DCompile(source.data(),source.size(),"smoke.spec.hlsl",nullptr,nullptr,"fragmentMain","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&messages);
        if (FAILED(result) || !code) {
            error=messages ? std::string(static_cast<const char*>(messages->GetBufferPointer()),messages->GetBufferSize()) : "D3DCompile failed";
            return nullptr;
        }
        const auto* bytes=static_cast<const std::byte*>(code->GetBufferPointer());
        return std::make_shared<const std::vector<std::byte>>(bytes,bytes+code->GetBufferSize());
    }
    void finish(const Key& key,Bytecode code) {
        Entry entry{code,{}};
        if (code && finish_) entry.object=finish_(code);
        if (code && !entry.object && finish_) code=entry.code=nullptr;
        std::lock_guard lock(mutex_);
        auto& slot=entries_[key];
        slot.entry=std::move(entry); slot.ready=true; ++compiled_;
    }
    void run() {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            Job job;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock,[this] { return stop_ || !queue_.empty(); });
                if (stop_) return;
                job=std::move(queue_.front()); queue_.pop_front();
                if (!job.task && job.seed) {
                    const auto [slot,added]=entries_.try_emplace(job.key);
                    (void)slot;
                    if (!added) continue;
                }
                ++running_;
            }
            if (job.task) { try { job.task(); } catch (const std::exception& error) { std::fprintf(stderr,"[pipeline] background task failed: %s\n",error.what()); } }
            else {
                Bytecode code=job.code;
                const auto began=std::chrono::steady_clock::now();
                if (!code) {
                    std::string error; code=compile(job.key,error);
                    if (!code) std::fprintf(stderr,"[pipeline] TEV pixel shader failed to compile: %s\n",error.c_str());
                }
                finish(job.key,std::move(code));
                const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
                std::lock_guard lock(mutex_);
                compile_ms_+=ms;
            }
            std::lock_guard lock(mutex_);
            --running_;
            if (queue_.empty() && running_==0 && (compile_ms_>0 || demanded_)) {
                std::fprintf(stderr,"[pipeline] TEV background compile idle: %zu shaders ready, %zu requested by the game before ready, %.0f ms of compile work\n",compiled_,demanded_,compile_ms_);
                demanded_=0; compile_ms_=0;
            }
        }
    }
    std::vector<std::string> sources_;
    uint64_t instance_=[] { static std::atomic<uint64_t> next{1}; return next.fetch_add(1,std::memory_order_relaxed); }();
    Finish finish_;
    bool blocking_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::unordered_map<Key,Slot,KeyHash> entries_;
    std::deque<Job> queue_;
    std::vector<std::thread> workers_;
    size_t compiled_=0,running_=0,demanded_=0;
    double compile_ms_=0;
    bool stop_=false;
};
inline const TevShaders::Entry* TevShaders::get(size_t variant,const TevWords& words) {
    if (sources_.empty() || variant>=kVariants) return nullptr;
    struct Cache { const TevShaders* self=nullptr; uint64_t instance=0; size_t variant=0; TevWords words{}; const Entry* entry=nullptr; };
    thread_local Cache cache;
    if (cache.entry && cache.self==this && cache.instance==instance_ && cache.variant==variant &&
        std::memcmp(cache.words.data(),words.data(),sizeof(TevWords))==0) return cache.entry;
    const auto remember=[&](const Entry* entry) -> const Entry* {
        if (!entry) return nullptr;
        cache.self=this; cache.instance=instance_; cache.variant=variant; cache.words=words; cache.entry=entry;
        return entry;
    };
    const Key key{uint32_t(variant),words};
    {
        std::unique_lock lock(mutex_);
        const auto found=entries_.find(key);
        if (found!=entries_.end()) return found->second.ready && found->second.entry.code ? remember(&found->second.entry) : nullptr;
        entries_.emplace(key,Slot{});
        if (!blocking_) { queue_.push_front({key,{},false,{}}); ++demanded_; lock.unlock(); wake_.notify_one(); return nullptr; }
    }
    std::string error;
    auto code=compile(key,error);
    if (!code) std::fprintf(stderr,"[pipeline] TEV pixel shader failed to compile: %s\n",error.c_str());
    finish(key,std::move(code));
    std::lock_guard lock(mutex_);
    const auto& slot=entries_.at(key);
    return slot.entry.code ? remember(&slot.entry) : nullptr;
}
inline void TevShaders::post(std::function<void()> task) {
    if (blocking_) { task(); return; }
    { std::lock_guard lock(mutex_); if (stop_) return; queue_.push_front({{},{},false,std::move(task)}); }
    wake_.notify_one();
}
} // namespace gxr
