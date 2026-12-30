#include "core/pc_check.h"

#include <windows.h>
#include <d3d11_2.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <future>
#include <iterator>
#include <sstream>
#include <thread>

namespace ae::pc {

using Microsoft::WRL::ComPtr;
using renderers::Id;

namespace {

constexpr uint32_t kTimeout = 15000;

// ---- the processes that ask

void Say(const std::string& line) {
    std::string s = line + "\n";
    DWORD n = 0;
    ::WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s.data(), DWORD(s.size()), &n, nullptr);
}

// fastest first, as the game's renderers take them; without the software one
std::vector<ComPtr<IDXGIAdapter1>> Adapters(LUID& usual) {
    std::vector<ComPtr<IDXGIAdapter1>> list;
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIFactory6> ranked;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return list;
    factory.As(&ranked);
    ComPtr<IDXGIAdapter1> a;
    DXGI_ADAPTER_DESC1 d{};
    if (SUCCEEDED(factory->EnumAdapters1(0, &a)) && SUCCEEDED(a->GetDesc1(&d))) usual = d.AdapterLuid;
    for (UINT i = 0; i < 16; i++) {
        a.Reset();
        HRESULT hr = ranked ? ranked->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a))
                            : factory->EnumAdapters1(i, &a);
        if (FAILED(hr)) break;
        if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) list.push_back(a);
    }
    return list;
}

// 0xb100 to 111
int Level(D3D_FEATURE_LEVEL l) { return int(l >> 12) * 10 + int(l >> 8 & 0xF); }

int ProbeD3D11() {
    LUID usual{};
    for (auto& a : Adapters(usual)) {
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        LARGE_INTEGER v{};
        a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &v);
        ComPtr<ID3D11Device> dev;
        D3D_FEATURE_LEVEL got{};
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                            D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3};
        // an older Windows knows only the lower ones and refuses the list
        HRESULT hr = E_FAIL;
        for (UINT skip : {0u, 2u, 3u}) {
            hr = D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels + skip, UINT(std::size(levels)) - skip,
                                   D3D11_SDK_VERSION, &dev, &got, nullptr);
            if (hr != E_INVALIDARG) break;
        }
        D3D11_FEATURE_DATA_D3D11_OPTIONS2 o{};
        if (SUCCEEDED(hr)) dev->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &o, sizeof(o));
        bool first = d.AdapterLuid.LowPart == usual.LowPart && d.AdapterLuid.HighPart == usual.HighPart;
        char line[256];
        std::snprintf(line, sizeof(line), "card %u %u %llu %d %d %d %u.%u.%u.%u ", d.VendorId, d.DeviceId, (unsigned long long)d.DedicatedVideoMemory,
                      int(o.UnifiedMemoryArchitecture), int(first), SUCCEEDED(hr) ? Level(got) : 0, HIWORD(v.HighPart), LOWORD(v.HighPart),
                      HIWORD(v.LowPart), LOWORD(v.LowPart));
        Say(line + Utf8(std::wstring_view(d.Description)));
    }
    Say("done");
    return 0;
}

int ProbeD3D12() {
    HMODULE lib = LoadLibraryExW(L"d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create = lib ? reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(reinterpret_cast<void*>(GetProcAddress(lib, "D3D12CreateDevice"))) : nullptr;
    LUID usual{};
    if (create)
        for (auto& a : Adapters(usual)) {
            DXGI_ADAPTER_DESC1 d{};
            a->GetDesc1(&d);
            ComPtr<ID3D12Device> dev;
            if (FAILED(create(a.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) continue;
            const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1,
                                                D3D_FEATURE_LEVEL_11_0};
            D3D12_FEATURE_DATA_FEATURE_LEVELS f{};
            f.MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_11_0;
            for (UINT skip : {0u, 1u}) {
                f.NumFeatureLevels = UINT(std::size(levels)) - skip;
                f.pFeatureLevelsRequested = levels + skip;
                if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &f, sizeof(f)))) break;
            }
            int model = 51;
            for (int m = 0x68; m >= 0x60; m--) {
                D3D12_FEATURE_DATA_SHADER_MODEL s{D3D_SHADER_MODEL(m)};
                if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &s, sizeof(s)))) continue;  // unknown to this Windows
                model = int(s.HighestShaderModel >> 4) * 10 + int(s.HighestShaderModel & 0xF);
                break;
            }
            char line[128];
            std::snprintf(line, sizeof(line), "d3d12 %u %u %d %d", d.VendorId, d.DeviceId, Level(f.MaxSupportedFeatureLevel), model);
            Say(line);
        }
    Say("done");
    return 0;
}

// what sdk/runtime/gpu/vulkan.cpp asks of a device (Usable there), but in words
std::string Lacks(PFN_vkGetInstanceProcAddr get, VkInstance inst, VkPhysicalDevice pd, const VkPhysicalDeviceProperties& p) {
#define GET(f) auto f = reinterpret_cast<PFN_##f>(get(inst, #f))
    GET(vkEnumerateDeviceExtensionProperties);
    GET(vkGetPhysicalDeviceFormatProperties);
    GET(vkGetPhysicalDeviceQueueFamilyProperties);
    GET(vkGetPhysicalDeviceWin32PresentationSupportKHR);
    GET(vkGetPhysicalDeviceFeatures2);
    if (p.apiVersion < VK_API_VERSION_1_3) return "Vulkan 1.3";
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> ext(n);
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, ext.data());
    for (const char* need : {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME})
        if (std::none_of(ext.begin(), ext.end(), [&](const VkExtensionProperties& e) { return !std::strcmp(e.extensionName, need); })) return need;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, families.data());
    bool shows = false;
    for (uint32_t i = 0; i < n; i++)
        shows |= (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (!vkGetPhysicalDeviceWin32PresentationSupportKHR || vkGetPhysicalDeviceWin32PresentationSupportKHR(pd, i));
    if (!shows) return "showing pictures in a window";
    constexpr VkFormatFeatureFlags depth = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_D32_SFLOAT_S8_UINT, &fp);
    if ((fp.optimalTilingFeatures & depth) != depth) return "a 32 bit depth format";
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13};
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
    vkGetPhysicalDeviceFeatures2(pd, &f);
    if (!f.features.textureCompressionBC) return "compressed textures (BC)";
    if (!f.features.geometryShader) return "geometry shaders";
    if (!f12.timelineSemaphore) return "timeline semaphores";
    if (!f13.dynamicRendering) return "dynamic rendering";
    if (!f13.synchronization2) return "synchronization 2";
    return {};
}

int ProbeVulkan() {
    HMODULE lib = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto get = lib ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(lib, "vkGetInstanceProcAddr"))) : nullptr;
    VkInstance inst = VK_NULL_HANDLE;
    if (get) {
        auto version = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(get(nullptr, "vkEnumerateInstanceVersion"));
        auto create = reinterpret_cast<PFN_vkCreateInstance>(get(nullptr, "vkCreateInstance"));
        uint32_t v = 0;
        const char* names[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
        VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        ai.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo = &ai;
        ci.enabledExtensionCount = 2;
        ci.ppEnabledExtensionNames = names;
        if (!version || !create || version(&v) != VK_SUCCESS || v < VK_API_VERSION_1_3 || create(&ci, nullptr, &inst) != VK_SUCCESS)
            inst = VK_NULL_HANDLE;
    }
    if (inst) {
        GET(vkEnumeratePhysicalDevices);
        GET(vkGetPhysicalDeviceProperties);
        uint32_t n = 0;
        vkEnumeratePhysicalDevices(inst, &n, nullptr);
        std::vector<VkPhysicalDevice> devices(n);
        vkEnumeratePhysicalDevices(inst, &n, devices.data());
        for (VkPhysicalDevice pd : devices) {
            VkPhysicalDeviceProperties p{};
            vkGetPhysicalDeviceProperties(pd, &p);
            std::ostringstream line;
            line << "vulkan " << p.vendorID << ' ' << p.deviceID << ' ' << VK_API_VERSION_MAJOR(p.apiVersion) << ' ' << VK_API_VERSION_MINOR(p.apiVersion)
                 << ' ' << int(p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) << ' ' << p.deviceName << '\t' << Lacks(get, inst, pd, p);
            Say(line.str());
        }
    }
    Say("done");  // before the driver is put away: some crash there
    return 0;
#undef GET
}

// ---- the launcher's side

std::string Rest(std::istringstream& s) {
    std::string t;
    std::getline(s >> std::ws, t);
    return t;
}

bool Done(const std::string& answer) { return answer == "done\n" || answer.ends_with("\ndone\n"); }

const Card* Game(const Pc& pc) { return pc.cards.empty() ? nullptr : &pc.cards[0]; }
const VulkanCard* GameVulkan(const Pc& pc) {
    for (const VulkanCard& v : pc.vulkan)
        if (!v.cpu && v.lacks.empty()) return &v;
    return nullptr;
}
bool Can(const Pc& pc, Id id) { return Runs(pc, id).runs; }
constexpr uint64_t kGiB = 1ull << 30;

std::string LevelText(int l) { return std::to_string(l / 10) + "_" + std::to_string(l % 10); }

}  // namespace

int Probe(const std::wstring& what) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    int result = 2;
    if (what == L"d3d11") result = ProbeD3D11();
    if (what == L"d3d12") result = ProbeD3D12();
    if (what == L"vulkan") result = ProbeVulkan();
    // without the drivers' own ending
    TerminateProcess(GetCurrentProcess(), UINT(result));
    return result;
}

Ask AskWith(const fs::path& exe) {
    return [exe](const std::wstring& what, std::string& answer) {
        RunResult r;
        bool ran = Run(exe, L"--probe " + what, exe.parent_path(), r, kTimeout);
        answer = r.output;
        return ran && r.code == 0;
    };
}

Pc Check(const Ask& ask) {
    Pc pc;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    pc.wine = GetProcAddress(ntdll, "wine_get_version") != nullptr;
    RTL_OSVERSIONINFOW os{sizeof(os)};
    if (auto version = reinterpret_cast<LONG(WINAPI*)(RTL_OSVERSIONINFOW*)>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")))) version(&os);
    pc.windows = os.dwMajorVersion;
    pc.build = os.dwBuildNumber;

    struct Answer {
        std::string text;
        bool ok = false;
    };
    auto start = [&](const wchar_t* what) {
        return std::async(std::launch::async, [&ask, what] {
            Answer a;
            a.ok = ask(what, a.text);
            // an answer that is whole counts, however the process ended
            a.text.erase(std::remove(a.text.begin(), a.text.end(), '\r'), a.text.end());
            a.ok = Done(a.text);
            return a;
        });
    };
    auto j11 = start(L"d3d11"), j12 = start(L"d3d12"), jvk = start(L"vulkan");
    Answer a11 = j11.get(), a12 = j12.get(), avk = jvk.get();
    pc.d3d11 = a11.ok ? Asked::Answered : Asked::Failed;
    pc.d3d12 = a12.ok ? Asked::Answered : Asked::Failed;
    pc.vk = avk.ok ? Asked::Answered : Asked::Failed;
    std::istringstream lines(a11.text + "\n" + (a12.ok ? a12.text : "") + "\n" + (avk.ok ? avk.text : ""));
    for (std::string line; std::getline(lines, line);) {
        std::istringstream s(line);
        std::string kind;
        s >> kind;
        if (kind == "card") {
            Card c;
            s >> c.vendor >> c.device >> c.memory >> c.integrated >> c.usual >> c.d3d11 >> c.driver;
            if (!s) continue;
            c.name = Rest(s);
            pc.cards.push_back(c);
        } else if (kind == "d3d12") {
            uint32_t vendor = 0, device = 0;
            int level = 0, model = 0;
            s >> vendor >> device >> level >> model;
            if (!s) continue;
            for (Card& c : pc.cards)
                if (c.vendor == vendor && c.device == device) c.d3d12 = level, c.shader_model = model;
        } else if (kind == "vulkan") {
            VulkanCard v;
            s >> v.vendor >> v.device >> v.major >> v.minor >> v.cpu;
            if (!s) continue;
            std::string rest = Rest(s);
            size_t tab = rest.find('\t');
            v.name = rest.substr(0, tab);
            if (tab != std::string::npos) v.lacks = rest.substr(tab + 1);
            pc.vulkan.push_back(v);
        }
    }
    return pc;
}

Fit Runs(const Pc& pc, Id id) {
    const Card* card = Game(pc);
    switch (id) {
        case Id::D3D11: {
            if (pc.d3d11 == Asked::Failed) return {true, {}};  // not known; it is the one that runs nearly everywhere
            if (!card) return {false, "Windows shows no graphics card. Install the driver from its maker."};
            for (const Card& c : pc.cards)
                if ((&c == card || c.usual) && c.d3d11 >= 110) return {true, {}};
            return {false, card->name + " is too old: it lacks DirectX feature level 11_0."};
        }
        case Id::D3D12:
            if (pc.windows && pc.windows < 10) return {false, "It needs Windows 10 or newer."};
            if (pc.d3d12 == Asked::Failed) return {false, "The graphics driver stopped working when asked about DirectX 12. A new driver may help."};
            if (!card) return {false, "Windows shows no graphics card with DirectX 12."};
            if (card->d3d12 < 110) return {false, card->name + " or its driver has no DirectX 12."};
            return {true, {}};
        case Id::Vulkan: {
            if (pc.vk == Asked::Failed) return {false, "The graphics driver stopped working when asked about Vulkan. A new driver may help."};
            if (GameVulkan(pc)) return {true, {}};
            for (const VulkanCard& v : pc.vulkan)
                if (!v.cpu) return {false, v.name + " or its driver lacks " + v.lacks + ", which this renderer needs."};
            return {false, "No graphics driver with Vulkan 1.3 was found."};
        }
    }
    return {};
}

const std::vector<Rule>& Rules() {
    static const std::vector<Rule> rules = {
        {"wine", [](const Pc& pc) { return pc.wine && Can(pc, Id::Vulkan); }, Id::Vulkan,
         "Linux runs Vulkan directly, while DirectX has to be translated first."},
        {"no-d3d12", [](const Pc& pc) { return !Can(pc, Id::D3D12) && Can(pc, Id::D3D11); }, Id::D3D11,
         "It runs on the widest range of graphics cards, and DirectX 12 does not run on this one."},
        {"no-directx", [](const Pc& pc) { return !Can(pc, Id::D3D12) && Can(pc, Id::Vulkan); }, Id::Vulkan,
         "It is the only one that runs on this PC."},
        {"integrated", [](const Pc& pc) { return Game(pc) && Game(pc)->integrated && Can(pc, Id::D3D11); }, Id::D3D11,
         "It was faster than DirectX 12 in our test with graphics built into the processor."},
        {"old-card", [](const Pc& pc) { return Game(pc) && Game(pc)->d3d12 < 120 && Can(pc, Id::D3D11); }, Id::D3D11,
         "Your graphics card is from before DirectX 12, and its driver does DirectX 11 best."},
        {"little-memory", [](const Pc& pc) { return Game(pc) && Game(pc)->memory < 3 * kGiB / 2 && Can(pc, Id::D3D11); }, Id::D3D11,
         "It copes best with a graphics card that has little memory."},
        {"modern", [](const Pc& pc) { return Can(pc, Id::D3D12); }, Id::D3D12,
         "Your graphics card is made for it, and it was the fastest of the three in our test with such a card."},
    };
    return rules;
}

const Rule* Recommend(const Pc& pc) {
    for (const Rule& r : Rules())
        if (r.applies(pc)) return &r;
    return nullptr;
}

app::presets::Pc ForPresets(const Pc& pc, const display::Mode& mode, uint32_t hz) {
    app::presets::Pc p;
    if (const Card* card = Game(pc)) {
        p.card = card->name;
        p.integrated = card->integrated;
        p.memory = card->memory;
        p.level = card->d3d11;
    }
    p.threads = std::thread::hardware_concurrency();
    p.width = mode.width;
    p.height = mode.height;
    p.hz = hz;
    return p;
}

std::string Summary(const Pc& pc) {
    std::string s;
    for (const Card& c : pc.cards) {
        s += c.name + (&c == &pc.cards[0] && pc.cards.size() > 1 ? " (used for the game)" : "") + ": ";
        s += c.integrated ? "part of the processor" : SizeText(c.memory) + " of its own memory";
        s += ", driver " + c.driver;
        if (c.d3d12) s += ", DirectX 12 level " + LevelText(c.d3d12);
        else if (c.d3d11) s += ", DirectX 11 level " + LevelText(c.d3d11);
        for (const VulkanCard& v : pc.vulkan)
            if (v.vendor == c.vendor && v.device == c.device) {
                s += ", Vulkan " + std::to_string(v.major) + "." + std::to_string(v.minor);
                break;
            }
        s += "\n";
    }
    if (pc.cards.empty()) s += pc.d3d11 == Asked::Failed ? "The graphics card could not be checked.\n" : "No graphics card was found.\n";
    if (pc.wine) s += "Wine or Proton";
    else if (pc.build >= 22000) s += "Windows 11 (build " + std::to_string(pc.build) + ")";
    else s += "Windows " + std::to_string(pc.windows) + " (build " + std::to_string(pc.build) + ")";
    return s;
}

}  // namespace ae::pc
