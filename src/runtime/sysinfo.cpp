// The session log's start lines the port rules ask for, beyond the header (main.cpp) and what
// Aurora logs itself (CPU model, OS, the graphics API and adapter): the build's commit and
// package, how the game was started, the CPU's cores and AVX2, memory, the GPU's driver and video
// memory (Windows: DXGI, the adapter Aurora asks for: high performance), a Steam Deck, and once
// the window is up the display it is on.
#include "sysinfo.h"

#include <SDL3/SDL_video.h>
#include <aurora/aurora.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi1_6.h>
#include <intrin.h>
#include <psapi.h>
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
#include <dirent.h>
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
// The adapter Aurora asks Dawn for (high performance), the caller's to release; nullptr: none
IDXGIAdapter1* renderAdapter() {
    IDXGIFactory1* f1 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f1)))) return nullptr;
    IDXGIAdapter1* ad = nullptr;
    IDXGIFactory6* f6 = nullptr;
    if (SUCCEEDED(f1->QueryInterface(__uuidof(IDXGIFactory6), reinterpret_cast<void**>(&f6)))) {
        f6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1),
                                       reinterpret_cast<void**>(&ad));
        f6->Release();
    }
    if (!ad) f1->EnumAdapters1(0, &ad);
    f1->Release();
    return ad;
}

// its name, driver and video memory
std::string gpuLine() {
    IDXGIAdapter1* ad = renderAdapter();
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

#if !defined(_WIN32) && !defined(__APPLE__)
// A "<name>: <n> kB" (or KiB, MiB, plain bytes) line's value in MiB, from a /proc text; -1 without one
double procMiB(const std::string& text, const char* name) {
    const std::string key = std::string(name) + ":";
    for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + 1)) {
        if (at && text[at - 1] != '\n') continue;
        char unit[8] = "";
        unsigned long long n = 0;
        if (sscanf(text.c_str() + at + key.size(), " %llu %7s", &n, unit) < 1) return -1;
        const double v = double(n);
        return unit[0] == 'k' || unit[0] == 'K' ? v / 1024 : unit[0] == 'M' ? v : unit[0] == 'G' ? v * 1024 : v / 1048576;
    }
    return -1;
}
std::string procText(const char* path) {
    std::string s;
    if (FILE* f = fopen(path, "r")) {
        char b[1024];
        for (size_t n; s.size() < 32768 && (n = fread(b, 1, sizeof b, f)) > 0;) s.append(b, n);
        fclose(f);
    }
    return s;
}

// The video memory the kernel's graphics driver counts for this program (its DRM files' fdinfo; amdgpu,
// i915, xe, nouveau...): on the card, and in the PC's own memory (a Steam Deck uses both, and neither is
// counted with the program's). Two files of one client are the same memory. False: the driver tells none
// (NVIDIA's own, Android's).
bool drmMemory(double& card, double& shared) {
    card = shared = 0;
    bool any = false;
    std::vector<std::string> clients;
    DIR* d = opendir("/proc/self/fd");
    if (!d) return false;
    while (const dirent* e = readdir(d)) {
        char path[64], link[64];
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        snprintf(path, sizeof path, "/proc/self/fd/%.10s", e->d_name);
        const ssize_t n = readlink(path, link, sizeof link - 1);
        if (n <= 0) continue;
        link[n] = 0;
        if (strncmp(link, "/dev/dri/", 9) != 0) continue;
        snprintf(path, sizeof path, "/proc/self/fdinfo/%.10s", e->d_name);
        const std::string t = procText(path);
        const size_t at = t.find("drm-client-id:");
        const std::string id = at == std::string::npos ? path : t.substr(at, t.find('\n', at) - at);
        if (std::find(clients.begin(), clients.end(), id) != clients.end()) continue;
        clients.push_back(id);
        const auto value = [&](const char* region) {  // (resident: the newer name for what "memory" was)
            const double m = procMiB(t, (std::string("drm-memory-") + region).c_str());
            return m >= 0 ? m : procMiB(t, (std::string("drm-resident-") + region).c_str());
        };
        for (const char* region : {"vram", "vram0", "local0"})
            if (const double m = value(region); m >= 0) card += m, any = true;
        for (const char* region : {"gtt", "system", "system0"})
            if (const double m = value(region); m >= 0) shared += m, any = true;
    }
    closedir(d);
    return any;
}
#endif

}  // namespace

// With each perf line (issue #79: does the program's memory grow while it runs? no log could say). What
// counts is the memory that is the program's own - a leak shows there - not files mapped or shared.
void logMemory() {
    std::string s;
    char b[192];
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm)) return;
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof ms;
    GlobalMemoryStatusEx(&ms);
    snprintf(b, sizeof b, "the program's own %llu MiB (most %llu), %llu MiB in RAM with shared memory",
             (unsigned long long)(pm.PrivateUsage >> 20), (unsigned long long)(pm.PeakPagefileUsage >> 20),
             (unsigned long long)(pm.WorkingSetSize >> 20));
    s = b;
    static IDXGIAdapter3* const adapter = [] {  // (kept: finding it takes milliseconds)
        IDXGIAdapter3* a3 = nullptr;
        if (IDXGIAdapter1* a = renderAdapter()) {
            a->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&a3));
            a->Release();
        }
        return a3;
    }();
    DXGI_QUERY_VIDEO_MEMORY_INFO own{}, pc{};
    if (adapter && SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &own))) {
        adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &pc);
        snprintf(b, sizeof b, "; video memory %llu MiB (of the %llu it may use), %llu MiB of the PC's",
                 (unsigned long long)(own.CurrentUsage >> 20), (unsigned long long)(own.Budget >> 20),
                 (unsigned long long)(pc.CurrentUsage >> 20));
        s += b;
    }
    snprintf(b, sizeof b, "; the PC has %llu MiB free", (unsigned long long)(ms.ullAvailPhys >> 20));
    s += b;
#elif defined(__APPLE__)
    task_vm_info_data_t vm{};
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vm), &n) != KERN_SUCCESS) return;
    static u64 most = 0;  // (as seen here, every 30 s)
    most = std::max(most, u64(vm.phys_footprint));
    snprintf(b, sizeof b, "the program's own %llu MiB (most %llu), its graphics included", (unsigned long long)(vm.phys_footprint >> 20),
             (unsigned long long)(most >> 20));
    s = b;
#else
    const std::string st = procText("/proc/self/status"), mi = procText("/proc/meminfo");
    const double anon = procMiB(st, "RssAnon"), rss = procMiB(st, "VmRSS");
    if (rss < 0) return;
    static double most = 0;  // (as seen here, every 30 s: the kernel's VmHWM counts mapped files too)
    const double own = anon >= 0 ? anon : rss, swap = procMiB(st, "VmSwap");
    most = std::max(most, own);
    snprintf(b, sizeof b, "the program's own %.0f MiB (most %.0f), %.0f MiB in RAM with files and shared memory", own, most, rss);
    s = b;
    if (swap >= 1) {
        snprintf(b, sizeof b, ", %.0f MiB swapped out", swap);
        s += b;
    }
    double card = 0, shared = 0;
    if (drmMemory(card, shared)) {
        snprintf(b, sizeof b, "; video memory %.0f MiB, %.0f MiB of the PC's", card, shared);
        s += b;
    }
    if (const double free = procMiB(mi, "MemAvailable"); free >= 0) {
        snprintf(b, sizeof b, "; the PC has %.0f MiB free", free);
        s += b;
    }
#endif
    logf("mem", "%s", s.c_str());
}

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
