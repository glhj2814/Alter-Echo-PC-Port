// Shaders and pipelines built off the render thread.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcommon.h>
#include <wrl/client.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

#include "gpu/shader_store.h"

namespace gpu {

// longest a frame missing draws keeps the last whole frame on screen
constexpr auto kHoldMax = std::chrono::milliseconds(200);

// runs job on a build thread
void PostBuild(std::function<void()> job);
// the same for work no frame waits for: after every job of PostBuild, on half the threads
void PostBuildLater(std::function<void()> job);
// drops the jobs not started and waits for the running ones, before the renderer they reach goes
void DropBuilds();

// Shaders by source hash, any thread. Register keeps the source, Code compiles it the first time it is asked for, unless
// an earlier run did.
class ShaderBuilds {
public:
    // null with the errors when it fails
    using Compiler = Microsoft::WRL::ComPtr<ID3DBlob> (*)(const std::string& src, const std::string& entry,
                                                          const std::string& profile, std::string& errors);
    // renderer names its file of compiled shaders, compiler_dll is what makes them
    ShaderBuilds(const char* renderer, const wchar_t* compiler_dll, Compiler compiler = CompileDxbc)
        : renderer_(renderer), compiler_dll_(compiler_dll), compiler_(compiler) {}
    uint64_t Register(std::string src, const char* entry, const char* profile);
    ID3DBlob* Code(uint64_t hash);  // null when it does not compile, the errors logged once
    bool Ready(uint64_t hash);      // Code returns at once
    // the same for one that may not have been registered yet, taken from an earlier run's then
    bool Kept(uint64_t hash);
    // beside the compiled shaders, named as they are but for the ending
    std::filesystem::path File(const char* ending) const;
    struct Pair {
        ID3DBlob* vs;
        ID3DBlob* ps;
    };
    Pair Codes(uint64_t vs, uint64_t ps);  // both at the same time, null as Code's
    void Prepare(uint64_t hash);           // compiles it on a build thread, for a later Code

private:
    static Microsoft::WRL::ComPtr<ID3DBlob> CompileDxbc(const std::string& src, const std::string& entry,
                                                        const std::string& profile, std::string& errors);
    enum class State { Source, Compiling, Done };
    struct Shader {
        std::string text;
        std::string entry;
        std::string profile;
        Microsoft::WRL::ComPtr<ID3DBlob> code;
        State state = State::Source;
    };
    void OpenStore();
    const char* renderer_;
    const wchar_t* compiler_dll_;
    Compiler compiler_;
    ShaderStore store_;
    bool opened_ = false;
    std::unordered_map<uint64_t, Shader> shaders_;
    std::mutex lock_;
    std::condition_variable done_;
};

}  // namespace gpu
