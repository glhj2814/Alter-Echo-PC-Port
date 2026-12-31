#include "gpu/shader_builds.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <thread>

#include "app/app.h"
#include "core/log.h"
#include "gpu/shaders.h"

using Microsoft::WRL::ComPtr;

namespace gpu {

namespace {

struct Pool {
    std::mutex lock;
    std::condition_variable wake;
    std::condition_variable idle;  // running fell to 0
    std::deque<std::function<void()>> jobs;
    std::deque<std::function<void()>> later;
    bool started = false;
    int running = 0;
    int running_later = 0;
    int most_later = 1;
};

// never freed: build threads may still run when the process exits
Pool& Builds() {
    static Pool* p = new Pool;
    return *p;
}

void Run() {
    Pool& p = Builds();
    for (;;) {
        std::function<void()> job;
        bool late;
        {
            std::unique_lock lock(p.lock);
            p.wake.wait(lock, [&] { return !p.jobs.empty() || (!p.later.empty() && p.running_later < p.most_later); });
            late = p.jobs.empty();
            auto& from = late ? p.later : p.jobs;
            job = std::move(from.front());
            from.pop_front();
            p.running++;
            p.running_later += late;
        }
        job();
        std::lock_guard lock(p.lock);
        p.running_later -= late;
        if (--p.running == 0) p.idle.notify_all();
    }
}

void StartThreads() {
    // the title's thread, the render thread and audio keep theirs
    int cores = int(std::thread::hardware_concurrency());
    int n = std::clamp(cores - 3, 1, 8);
    Builds().most_later = std::max(n / 2, 1);
    for (int i = 0; i < n; i++) std::thread(Run).detach();
    LOGR("Shader build threads: %d", n);
}

void Post(std::deque<std::function<void()>> Pool::*to, std::function<void()> job) {
    Pool& p = Builds();
    {
        std::lock_guard lock(p.lock);
        (p.*to).push_back(std::move(job));
        if (!p.started) StartThreads();
        p.started = true;
    }
    p.wake.notify_one();
}

}  // namespace

void PostBuild(std::function<void()> job) { Post(&Pool::jobs, std::move(job)); }
void PostBuildLater(std::function<void()> job) { Post(&Pool::later, std::move(job)); }

void DropBuilds() {
    Pool& p = Builds();
    std::unique_lock lock(p.lock);
    p.jobs.clear();
    p.later.clear();
    p.idle.wait(lock, [&] { return p.running == 0; });
}

ComPtr<ID3DBlob> ShaderBuilds::CompileDxbc(const std::string& src, const std::string& entry,
                                           const std::string& profile, std::string& errors) {
    ComPtr<ID3DBlob> code;
    ComPtr<ID3DBlob> err;
    HRESULT hr = D3DCompile(src.data(), src.size(), nullptr, nullptr, nullptr, entry.c_str(), profile.c_str(),
                            D3DCOMPILE_OPTIMIZATION_LEVEL1, 0, &code, &err);
    if (SUCCEEDED(hr)) return code;
    if (err) errors = static_cast<const char*>(err->GetBufferPointer());
    return nullptr;
}

std::filesystem::path ShaderBuilds::File(const char* ending) const {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::filesystem::path name = std::filesystem::path(exe).stem();
    name += std::string("_") + renderer_ + ending;
    return app::ExeDir() / "shadercache" / name;
}

void ShaderBuilds::OpenStore() {
    opened_ = true;
    store_.Open(File(".shaders"), DllStamp(compiler_dll_));
    LOGR("Shaders kept from earlier runs: %zu", store_.Count());
}

uint64_t ShaderBuilds::Register(std::string src, const char* entry, const char* profile) {
    // one source can hold several entry points
    uint64_t profile_seed = Hash(profile, std::strlen(profile));
    uint64_t entry_seed = Hash(entry, std::strlen(entry), profile_seed);
    uint64_t hash = Hash(src.data(), src.size(), entry_seed);
    std::lock_guard lock(lock_);
    auto [it, fresh] = shaders_.try_emplace(hash);
    if (!fresh) return hash;
    if (!opened_) OpenStore();
    it->second.code = store_.Find(hash, uint32_t(src.size()));
    if (it->second.code) {
        it->second.state = State::Done;
    } else {
        it->second.text = std::move(src);
        it->second.entry = entry;
        it->second.profile = profile;
    }
    return hash;
}

bool ShaderBuilds::Ready(uint64_t hash) {
    std::lock_guard lock(lock_);
    return shaders_[hash].state == State::Done;
}

bool ShaderBuilds::Kept(uint64_t hash) {
    std::lock_guard lock(lock_);
    if (auto it = shaders_.find(hash); it != shaders_.end()) return it->second.state == State::Done;
    if (!opened_) OpenStore();
    ComPtr<ID3DBlob> code = store_.Find(hash);
    if (!code) return false;
    Shader& s = shaders_[hash];
    s.code = std::move(code);
    s.state = State::Done;
    return true;
}

void ShaderBuilds::Prepare(uint64_t hash) {
    if (!Ready(hash)) PostBuild([this, hash] { Code(hash); });
}

// one no build thread came to yet is compiled here, so build threads can wait on each other's
ShaderBuilds::Pair ShaderBuilds::Codes(uint64_t vs, uint64_t ps) {
    if (!Ready(ps)) Prepare(vs);
    ID3DBlob* p = Code(ps);
    return {Code(vs), p};
}

ID3DBlob* ShaderBuilds::Code(uint64_t hash) {
    std::unique_lock lock(lock_);
    Shader& s = shaders_[hash];
    done_.wait(lock, [&] { return s.state != State::Compiling; });
    if (s.state == State::Done) return s.code.Get();
    s.state = State::Compiling;
    lock.unlock();
    std::string errors;
    ComPtr<ID3DBlob> code = compiler_(s.text, s.entry, s.profile, errors);
    if (!code) {
        LOGE("%s compile failed: %s", s.profile.c_str(), errors.c_str());
        LOGE("%s", s.text.c_str());
    }
    lock.lock();
    if (code) store_.Add(hash, uint32_t(s.text.size()), code.Get());
    s.code = std::move(code);
    s.text = {};
    s.state = State::Done;
    done_.notify_all();
    return s.code.Get();
}

}  // namespace gpu
