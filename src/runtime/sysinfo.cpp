// The session log's start lines the port rules ask for, beyond the header (main.cpp) and what
// Aurora logs itself (CPU model, OS, the graphics API and adapter): the build's commit and
// package, how the game was started, the CPU's cores and AVX2, memory, the GPU's driver and video
// memory (Windows: DXGI, the adapter Aurora asks for: high performance), a Steam Deck, and once
// the window is up the display it is on.
#include "sysinfo.h"

#include <SDL3/SDL_video.h>
#include <aurora/aurora.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi1_6.h>
#include <intrin.h>
#include <tlhelp32.h>
#else
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif
#ifdef __APPLE__
// macOS: memory and the model through sysctl / the Mach host statistics, the parent through libproc
#include <libproc.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#else
#include <sys/sysinfo.h>
#endif
#include <unistd.h>
#endif

#include "build_info.h"
#include "mods.h"
#include "runtime.h"
#include "settings.h"
#include "update.h"

namespace rt::sysinfo {
namespace {

bool hasAvx2() {
#ifdef _WIN32
    int r[4];
    __cpuidex(r, 7, 0);
    return (r[1] >> 5) & 1;
#elif defined(__x86_64__) || defined(__i386__)
    unsigned a, b, c, d;
    return __get_cpuid_count(7, 0, &a, &b, &c, &d) && ((b >> 5) & 1);
#else
    return false;  // (ARM: no AVX2; the build is for the baseline)
#endif
}

#ifdef __APPLE__
std::string sysctlText(const char* name) {
    char b[256] = "";
    size_t len = sizeof b - 1;
    if (sysctlbyname(name, b, &len, nullptr, 0) != 0) return {};
    b[len < sizeof b ? len : sizeof b - 1] = 0;
    return b;
}
#endif

// the program that started this one (its executable's name)
std::string parentName() {
#ifdef _WIN32
    const DWORD me = GetCurrentProcessId();
    DWORD parent = 0;
    std::string name;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return {};
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
        if (e.th32ProcessID == me) parent = e.th32ParentProcessID;
    e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(snap, &e); ok && parent; ok = Process32NextW(snap, &e))
        if (e.th32ProcessID == parent) {
            char b[MAX_PATH * 3];
            WideCharToMultiByte(CP_UTF8, 0, e.szExeFile, -1, b, sizeof b, nullptr, nullptr);
            name = b;
            break;
        }
    CloseHandle(snap);
    return name;
#elif defined(__APPLE__)
    char b[2 * MAXCOMLEN + 1] = "";
    return proc_name(int(getppid()), b, sizeof b) > 0 ? std::string(b) : std::string();
#else
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/comm", int(getppid()));
    std::string name;
    if (FILE* f = fopen(path, "r")) {
        char b[256] = "";
        if (fgets(b, sizeof b, f)) name = b;
        fclose(f);
        while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) name.pop_back();
    }
    return name;
#endif
}

bool contains(const std::string& s, const char* w) {
    std::string a = s;
    for (char& ch : a) ch = char(tolower(static_cast<unsigned char>(ch)));
    return a.find(w) != std::string::npos;
}

// An environment variable's value for the log: short, printable (RecompLauncher's version and mode)
std::string envText(const char* name) {
    std::string v;
    if (const char* e = getenv(name))
        for (const char* p = e; *p && v.size() < 40; p++) v += (*p >= 0x20 && *p < 0x7F) ? *p : '?';
    return v;
}

std::string startedBy() {
    const std::string parent = parentName();
    const bool steam = getenv("SteamGameId") || getenv("SteamAppId") || getenv("SteamClientLaunch") || contains(parent, "steam");
    // RecompLauncher sets RECOMPLAUNCHER=1 for what it starts (with its version and desktop / bigpicture
    // mode), also when it runs from Steam itself
    std::string how;
    if (getenv("RECOMPLAUNCHER") || contains(parent, "recomplauncher")) {
        how = "through RecompLauncher";
        if (const std::string v = envText("RECOMPLAUNCHER_VERSION"); !v.empty()) how += " " + v;
        if (const std::string m = envText("RECOMPLAUNCHER_MODE"); !m.empty()) how += ", " + m + " mode";
        if (steam) how += ", itself started through Steam (Steam Input may sit between the controllers and the game)";
    } else {
        how = steam ? "through Steam (Steam Input may sit between the controllers and the game)" : "directly";
    }
    if (!parent.empty()) how += " (parent " + parent + ")";
    return how;
}

#ifdef _WIN32
// The adapter Aurora asks Dawn for (high performance): its name, driver and video memory.
std::string gpuLine() {
    IDXGIFactory1* f1 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f1)))) return "GPU: DXGI not available";
    IDXGIAdapter1* ad = nullptr;
    IDXGIFactory6* f6 = nullptr;
    if (SUCCEEDED(f1->QueryInterface(__uuidof(IDXGIFactory6), reinterpret_cast<void**>(&f6)))) {
        f6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1),
                                       reinterpret_cast<void**>(&ad));
        f6->Release();
    }
    if (!ad) f1->EnumAdapters1(0, &ad);
    f1->Release();
    if (!ad) return "GPU: no adapter";
    DXGI_ADAPTER_DESC1 d{};
    ad->GetDesc1(&d);
    LARGE_INTEGER umd{};
    const bool haveVer = SUCCEEDED(ad->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd));
    ad->Release();
    char name[256];
    WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, nullptr, nullptr);
    char ver[96] = "?";
    if (haveVer) {
        const unsigned p1 = HIWORD(umd.HighPart), p2 = LOWORD(umd.HighPart), p3 = HIWORD(umd.LowPart), p4 = LOWORD(umd.LowPart);
        if (d.VendorId == 0x10DE)  // NVIDIA's own numbering: the last five digits, e.g. 32.0.16.1088 = 610.88
            snprintf(ver, sizeof ver, "%u.%u.%u.%u (NVIDIA %u.%02u)", p1, p2, p3, p4, ((p3 % 10) * 10000 + p4) / 100,
                     ((p3 % 10) * 10000 + p4) % 100);
        else
            snprintf(ver, sizeof ver, "%u.%u.%u.%u", p1, p2, p3, p4);
    }
    char b[512];
    snprintf(b, sizeof b, "GPU: %s (vendor %04X, device %04X), driver %s, %llu MiB video memory, %llu MiB shared", name,
             d.VendorId, d.DeviceId, ver, (unsigned long long)(d.DedicatedVideoMemory >> 20),
             (unsigned long long)(d.SharedSystemMemory >> 20));
    return b;
}
#endif

}  // namespace

void logStart() {
    // (R2_RELEASE_BUILD reaches update.cpp only: asked from there)
    const char* package = update::releaseBuild() ? "release" : "built from source";
#ifdef _WIN32
    const std::string pkg = std::string(package) + (mods::dataDirGiven() ? ", its data in the folder given (--data or RecompLauncher's)"
                                                     : mods::portable() ? ", portable (user folder next to the program)"
                                                                        : ", installed");
#elif defined(__APPLE__)
    const std::string pkg = std::string(package) + ", macOS app";
#else
    const std::string pkg = getenv("APPIMAGE") ? std::string(package) + ", AppImage" : std::string(package);
#endif
    logf("session", "build %s of %s, %s; started %s", R2_GIT_COMMIT, R2_GIT_DATE, pkg.c_str(), startedBy().c_str());

    const unsigned cores = std::thread::hardware_concurrency();
#ifdef _WIN32
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof ms;
    GlobalMemoryStatusEx(&ms);
    logf("pc", "%u hardware threads, AVX2 %s; RAM %llu MiB, %llu MiB free", cores, hasAvx2() ? "yes" : "no",
         (unsigned long long)(ms.ullTotalPhys >> 20), (unsigned long long)(ms.ullAvailPhys >> 20));
    logf("pc", "%s", gpuLine().c_str());
#elif defined(__APPLE__)
    u64 total = 0;
    size_t len = sizeof total;
    sysctlbyname("hw.memsize", &total, &len, nullptr, 0);
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t n = HOST_VM_INFO64_COUNT;
    vm_size_t page = 0;
    host_page_size(mach_host_self(), &page);
    u64 avail = 0;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &n) == KERN_SUCCESS)
        avail = (u64(vm.free_count) + u64(vm.inactive_count) + u64(vm.purgeable_count)) * u64(page);
    logf("pc", "%u hardware threads; RAM %llu MiB, %llu MiB free or reclaimable", cores, (unsigned long long)(total >> 20),
         (unsigned long long)(avail >> 20));
    const std::string model = sysctlText("hw.model"), chip = sysctlText("machdep.cpu.brand_string"),
                      os = sysctlText("kern.osproductversion");
    logf("pc", "Mac %s, %s, macOS %s", model.empty() ? "?" : model.c_str(), chip.empty() ? "?" : chip.c_str(),
         os.empty() ? "?" : os.c_str());
#else
    struct ::sysinfo si{};
    ::sysinfo(&si);
    logf("pc", "%u hardware threads, AVX2 %s; RAM %llu MiB, %llu MiB free", cores, hasAvx2() ? "yes" : "no",
         (unsigned long long)(u64(si.totalram) * si.mem_unit >> 20), (unsigned long long)(u64(si.freeram) * si.mem_unit >> 20));
#endif
    if (const char* deck = getenv("SteamDeck"); deck && *deck == '1') logf("pc", "a Steam Deck");
}

void logDisplay() {
    SDL_Window* w = aurora_get_window();
    if (!w) return;
    const SDL_DisplayID id = SDL_GetDisplayForWindow(w);
    int count = 0;
    if (SDL_DisplayID* all = SDL_GetDisplays(&count)) SDL_free(all);
    const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(id);
    const char* name = SDL_GetDisplayName(id);
    const bool hdr = SDL_GetBooleanProperty(SDL_GetDisplayProperties(id), SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false);
    int ww = 0, wh = 0, pw = 0, ph = 0;
    SDL_GetWindowSize(w, &ww, &wh);
    SDL_GetWindowSizeInPixels(w, &pw, &ph);
    const bool full = SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN;
    logf("display", "%s: %dx%d at %.2f Hz, scale %.2f, HDR %s at the display; %d display%s", name ? name : "?",
         m ? m->w : 0, m ? m->h : 0, m ? double(m->refresh_rate) : 0.0, double(SDL_GetWindowDisplayScale(w)), hdr ? "on" : "off",
         count, count == 1 ? "" : "s");
    // fullscreen: SDL's borderless window over the desktop, unless a display mode was set (exclusive)
    const SDL_DisplayMode* fm = full ? SDL_GetWindowFullscreenMode(w) : nullptr;
    char kind[96];
    if (!full) snprintf(kind, sizeof kind, "windowed");
    else if (!fm) snprintf(kind, sizeof kind, "fullscreen (borderless, over the desktop)");
    else snprintf(kind, sizeof kind, "fullscreen (exclusive, %dx%d at %.2f Hz)", fm->w, fm->h, double(fm->refresh_rate));
    const int vs = settings::get().vsync;
    logf("display", "window %dx%d (%dx%d pixels), %s; V-Sync %s%s", ww, wh, pw, ph, kind, vsyncOn() ? "on" : "off",
         vs < 0 ? " (setting Auto)" : "");
}

#ifdef _WIN32
namespace {
int s_cross = -1;              // framesCrossGpus' answer (-1: not asked yet)
SDL_DisplayID s_crossFor = 0;  // for the window on this display (0: before the window)

std::string adapterName(IDXGIAdapter1* a) {
    DXGI_ADAPTER_DESC1 d{};
    a->GetDesc1(&d);
    char name[256];
    WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, nullptr, nullptr);
    return name;
}

// The adapter's outputs: has it one on that monitor (or any, without a monitor)?
bool drives(IDXGIAdapter1* a, HMONITOR mon) {
    IDXGIOutput* o = nullptr;
    bool found = false;
    for (UINT i = 0; !found && a->EnumOutputs(i, &o) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_OUTPUT_DESC od{};
        if (SUCCEEDED(o->GetDesc(&od))) found = !mon || od.Monitor == mon;
        o->Release();
    }
    return found;
}
}  // namespace
#endif

bool framesCrossGpus() {
#ifdef _WIN32
    SDL_Window* w = aurora_get_window();
    const SDL_DisplayID id = w ? SDL_GetDisplayForWindow(w) : 0;
    if (s_cross >= 0 && id == s_crossFor) return s_cross > 0;
    HMONITOR mon = nullptr;
    if (w)
        if (void* hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(w), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr))
            mon = MonitorFromWindow(static_cast<HWND>(hwnd), MONITOR_DEFAULTTONEAREST);
    IDXGIFactory6* f6 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory6), reinterpret_cast<void**>(&f6)))) return false;
    IDXGIAdapter1* render = nullptr;  // the adapter Aurora asks for (high performance)
    // R2_CROSS_TEST=1 (tests): the low-power adapter taken as the one rendering, to see the check
    // find another adapter driving the display on a desktop
    static const bool lowPowerTest = envFlag("R2_CROSS_TEST");
    f6->EnumAdapterByGpuPreference(0, lowPowerTest ? DXGI_GPU_PREFERENCE_MINIMUM_POWER : DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                   __uuidof(IDXGIAdapter1), reinterpret_cast<void**>(&render));
    bool cross = false;
    std::string why;
    if (render && !drives(render, mon)) {
        // another hardware adapter drives that monitor (none: a remote or virtual display - not said)
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; !cross && f6->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
            DXGI_ADAPTER_DESC1 d{};
            a->GetDesc1(&d);
            if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && drives(a, mon)) {
                cross = true;
                why = "the display is driven by " + adapterName(a) + " while the game renders on " + adapterName(render);
            }
            a->Release();
        }
    }
    if (render) render->Release();
    f6->Release();
    const bool changed = s_cross != int(cross);
    s_cross = int(cross);
    s_crossFor = id;
    if (changed && (cross || id)) {
        static int lines = 0;
        if (lines++ < 10)
            logf("display", "%s%s", cross ? why.c_str() : "the display is driven by the adapter the game renders on",
                 settings::get().vsync < 0 ? (cross ? ": V-Sync on (setting Auto: every frame crosses between the two)"
                                                    : ": V-Sync off (setting Auto)")
                                           : "");
    }
    return cross;
#else
    return false;
#endif
}

bool vsyncOn() {
    const int v = settings::get().vsync;
    return v > 0 || (v < 0 && framesCrossGpus());
}

}  // namespace rt::sysinfo
