// NVIDIA DLSS (discussion #69): Windows with Direct3D 12 and an RTX GPU. This program uses NVIDIA's DLSS
// SDK (NVIDIA RTX SDKs license; nvngx_dlss.dll ships next to the program, the SDK itself is fetched at
// build time and never committed).
//
// Aurora (aurora/temporal.hpp) finds the game's 3D scene in each frame, moves it by a subpixel offset and
// works out how every pixel moved since the frame before. Here its color, depth and motion go through
// DLSS on the Direct3D 12 device and queue Dawn renders with, in textures both can use
// (wgpu::SharedTextureMemory); the HUD and text are drawn over the result.
#include "dlss.h"

#include "runtime.h"
#include "settings.h"

#include <aurora/aurora.h>
#include <aurora/gfx.hpp>
#include <aurora/temporal.hpp>

#ifdef R2_DLSS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <dawn/native/D3D12Backend.h>
#include <dawn/webgpu_cpp.h>
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rt::gfx::dlss {
namespace {
std::mutex s_statusMutex;
std::string s_status = "off";

void setStatus(std::string text) {
    std::lock_guard lock{s_statusMutex};
    s_status = std::move(text);
}

#ifdef R2_DLSS
using Microsoft::WRL::ComPtr;

enum class Stage { Idle, Starting, Ready, Failed };
std::atomic<Stage> s_stage{Stage::Idle};
std::mutex s_ngx;  // (NGX is not thread-safe: the game's thread asks for sizes, the renderer's evaluates)
ComPtr<ID3D12Device> s_device;
ComPtr<ID3D12CommandQueue> s_queue;
NVSDK_NGX_Parameter* s_caps = nullptr;
std::string s_failed;  // why not (Stage::Failed)

// A project ID of the port's own (NGX with a custom engine asks for one; any GUID)
constexpr const char* kProjectId = "6b1f3c2e-8d4a-4f7b-9e21-5c7a0d93b4e6";

const char* resultText(NVSDK_NGX_Result r) {
    switch (r) {
    case NVSDK_NGX_Result_Success: return "success";
    case NVSDK_NGX_Result_FAIL_FeatureNotSupported: return "this graphics card does not support it";
    case NVSDK_NGX_Result_FAIL_PlatformError: return "platform error";
    case NVSDK_NGX_Result_FAIL_FeatureAlreadyExists: return "feature already exists";
    case NVSDK_NGX_Result_FAIL_FeatureNotFound: return "nvngx_dlss.dll not found";
    case NVSDK_NGX_Result_FAIL_InvalidParameter: return "invalid parameter";
    case NVSDK_NGX_Result_FAIL_ScratchBufferTooSmall: return "scratch buffer too small";
    case NVSDK_NGX_Result_FAIL_NotInitialized: return "not initialized";
    case NVSDK_NGX_Result_FAIL_UnsupportedInputFormat: return "unsupported input format";
    case NVSDK_NGX_Result_FAIL_RWFlagMissing: return "read/write flag missing";
    case NVSDK_NGX_Result_FAIL_MissingInput: return "missing input";
    case NVSDK_NGX_Result_FAIL_UnableToInitializeFeature: return "unable to initialize the feature";
    case NVSDK_NGX_Result_FAIL_OutOfDate: return "the graphics driver is too old";
    case NVSDK_NGX_Result_FAIL_OutOfGPUMemory: return "out of GPU memory";
    case NVSDK_NGX_Result_FAIL_UnsupportedFormat: return "unsupported format";
    case NVSDK_NGX_Result_FAIL_UnableToWriteToAppDataPath: return "unable to write to the app data path";
    case NVSDK_NGX_Result_FAIL_UnsupportedParameter: return "unsupported parameter";
    case NVSDK_NGX_Result_FAIL_Denied: return "denied";
    case NVSDK_NGX_Result_FAIL_NotImplemented: return "not implemented";
    default: return "failed";
    }
}

NVSDK_NGX_PerfQuality_Value quality(int mode) {
    switch (mode) {
    case 2: return NVSDK_NGX_PerfQuality_Value_MaxQuality;
    case 3: return NVSDK_NGX_PerfQuality_Value_Balanced;
    case 4: return NVSDK_NGX_PerfQuality_Value_MaxPerf;
    case 5: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
    default: return NVSDK_NGX_PerfQuality_Value_DLAA;
    }
}

bool nvidiaDevice(ID3D12Device* device) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
        FAILED(factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&adapter))) || FAILED(adapter->GetDesc1(&desc)))
        return false;
    return desc.VendorId == 0x10DE;
}

void fail(std::string why) {
    logf("dlss", "DLSS: not available: %s", why.c_str());
    s_failed = why;
    setStatus("not available: " + std::move(why));
    s_stage = Stage::Failed;
}

// NGX takes about a second and a half to start: on a thread of its own
void startNgx() {
    std::error_code ec;
    // NGX's own logs and caches: the system's temporary folder (nothing of the player's)
    const std::filesystem::path data = std::filesystem::temp_directory_path(ec) / "TwinSnakesRecomp-ngx";
    std::filesystem::create_directories(data, ec);
    std::lock_guard lock{s_ngx};
    const NVSDK_NGX_Result r = NVSDK_NGX_D3D12_Init_with_ProjectID(kProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0",
                                                                   data.wstring().c_str(), s_device.Get());
    if (NVSDK_NGX_FAILED(r)) {
        char code[32];
        snprintf(code, sizeof code, " (0x%08X)", unsigned(r));
        fail(std::string(resultText(r)) + code);
        return;
    }
    if (NVSDK_NGX_FAILED(NVSDK_NGX_D3D12_GetCapabilityParameters(&s_caps)) || !s_caps) {
        fail("NGX gave no capability parameters");
        return;
    }
    int available = 0, needsDriver = 0;
    unsigned minMajor = 0, minMinor = 0;
    NVSDK_NGX_Result featureInit = NVSDK_NGX_Result_Fail;
    s_caps->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &available);
    s_caps->Get(NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needsDriver);
    s_caps->Get(NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMajor, &minMajor);
    s_caps->Get(NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMinor, &minMinor);
    s_caps->Get(NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult, reinterpret_cast<int*>(&featureInit));
    if (needsDriver) {
        fail("it needs the NVIDIA driver " + std::to_string(minMajor) + "." + std::to_string(minMinor) + " or newer");
        return;
    }
    if (!available) {
        fail(resultText(featureInit));
        return;
    }
    logf("dlss", "DLSS: available");
    s_stage = Stage::Ready;
}

// --- Direct3D 12 work between Dawn's submissions, on Dawn's queue
struct CommandSlot {
    ComPtr<ID3D12CommandAllocator> allocator;
    UINT64 fence = 0;
};
std::array<CommandSlot, 4> s_slots;
size_t s_slot = 0;
ComPtr<ID3D12GraphicsCommandList> s_list;
ComPtr<ID3D12Fence> s_fence;
UINT64 s_fenceValue = 0;

void waitFor(UINT64 value) {
    if (!s_fence || s_fence->GetCompletedValue() >= value) return;
    if (HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
        if (SUCCEEDED(s_fence->SetEventOnCompletion(value, e))) WaitForSingleObject(e, 5000);
        CloseHandle(e);
    }
}

ID3D12GraphicsCommandList* beginList() {
    if (!s_fence && FAILED(s_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&s_fence)))) return nullptr;
    auto& slot = s_slots[s_slot = (s_slot + 1) % s_slots.size()];
    waitFor(slot.fence);
    if (!slot.allocator) {
        if (FAILED(s_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator)))) return nullptr;
    } else if (FAILED(slot.allocator->Reset())) {
        return nullptr;
    }
    if (!s_list) {
        if (FAILED(s_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator.Get(), nullptr, IID_PPV_ARGS(&s_list))))
            return nullptr;
    } else if (FAILED(s_list->Reset(slot.allocator.Get(), nullptr))) {
        return nullptr;
    }
    return s_list.Get();
}

void submitList() {
    if (FAILED(s_list->Close())) return;
    ID3D12CommandList* lists[] = {s_list.Get()};
    s_queue->ExecuteCommandLists(1, lists);
    s_queue->Signal(s_fence.Get(), ++s_fenceValue);
    s_slots[s_slot].fence = s_fenceValue;
}

// --- the textures DLSS and Dawn share, for one pair of sizes
struct SharedTexture {
    ComPtr<ID3D12Resource> resource;
    wgpu::SharedTextureMemory memory;
    wgpu::Texture texture;
    bool written = false, open = false;

    bool create(const char* label, uint32_t w, uint32_t h, DXGI_FORMAT format, wgpu::TextureFormat wf, D3D12_RESOURCE_FLAGS flags) {
        const D3D12_HEAP_PROPERTIES heap{.Type = D3D12_HEAP_TYPE_DEFAULT};
        const D3D12_RESOURCE_DESC desc{
            .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
            .Width = w,
            .Height = h,
            .DepthOrArraySize = 1,
            .MipLevels = 1,
            .Format = format,
            .SampleDesc = {1, 0},
            .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
            .Flags = flags | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS,  // (Dawn asks for it)
        };
        HRESULT hr = s_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                       IID_PPV_ARGS(&resource));
        if (FAILED(hr)) {
            logf("dlss", "DLSS: no %s texture (%ux%u): 0x%08X", label, w, h, unsigned(hr));
            return false;
        }
        dawn::native::d3d12::SharedTextureMemoryD3D12ResourceDescriptor shared;
        shared.resource = resource;
        wgpu::SharedTextureMemoryDescriptor memoryDesc;
        memoryDesc.nextInChain = &shared;
        memoryDesc.label = label;
        const wgpu::Device device = aurora::gfx::device();
        memory = device.ImportSharedTextureMemory(&memoryDesc);
        wgpu::SharedTextureMemoryProperties properties;
        if (!memory || memory.GetProperties(&properties) != wgpu::Status::Success || properties.format != wf) {
            logf("dlss", "DLSS: Dawn does not take the %s texture", label);
            return false;
        }
        wgpu::TextureDescriptor textureDesc;
        textureDesc.label = label;
        textureDesc.size = {w, h, 1};
        textureDesc.format = wf;
        textureDesc.usage = properties.usage & (wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::CopySrc |
                                                wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding);
        texture = memory.CreateTexture(&textureDesc);
        return bool(texture);
    }
    // Dawn's use of it, between its submissions (the same queue as ours: no fences to wait for)
    bool begin() {
        wgpu::SharedTextureMemoryBeginAccessDescriptor desc{};
        desc.concurrentRead = false;
        desc.initialized = written;
        desc.fenceCount = 0;
        open = memory.BeginAccess(texture, &desc) == wgpu::Status::Success;
        return open;
    }
    void end() {
        if (!open) return;
        wgpu::SharedTextureMemoryEndAccessState state;
        memory.EndAccess(texture, &state);
        open = false;
        written = true;
    }
};

struct Textures {
    uint32_t renderWidth = 0, renderHeight = 0, outputWidth = 0, outputHeight = 0;
    SharedTexture color, depth, motion, output;

    bool create(uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh) {
        renderWidth = rw, renderHeight = rh, outputWidth = ow, outputHeight = oh;
        const wgpu::TextureFormat cf = aurora::gfx::color_format();
        const DXGI_FORMAT cd = cf == wgpu::TextureFormat::RGBA8Unorm ? DXGI_FORMAT_R8G8B8A8_UNORM
                               : cf == wgpu::TextureFormat::BGRA8Unorm ? DXGI_FORMAT_B8G8R8A8_UNORM
                                                                       : DXGI_FORMAT_UNKNOWN;
        if (cd == DXGI_FORMAT_UNKNOWN) {
            logf("dlss", "DLSS: the frame buffer's format %u is not handled", unsigned(cf));
            return false;
        }
        constexpr auto rt = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        return color.create("DLSS color", rw, rh, cd, cf, rt) &&
               depth.create("DLSS depth", rw, rh, DXGI_FORMAT_R32_FLOAT, wgpu::TextureFormat::R32Float, rt) &&
               motion.create("DLSS motion", rw, rh, DXGI_FORMAT_R16G16_FLOAT, wgpu::TextureFormat::RG16Float, rt) &&
               output.create("DLSS output", ow, oh, DXGI_FORMAT_R16G16B16A16_FLOAT, wgpu::TextureFormat::RGBA16Float,
                             D3D12_RESOURCE_FLAGS(rt | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS));
    }
};

// --- the DLSS feature (renderer's thread), made again when a size or the mode changes
NVSDK_NGX_Handle* s_feature = nullptr;
NVSDK_NGX_Parameter* s_params = nullptr;
uint32_t s_featureSizes[4]{};
int s_featureMode = -1;
std::atomic<int> s_mode{0};       // settings::Settings::dlss as applied
std::atomic<bool> s_broken{false};  // an evaluation failed: off for the session

void releaseFeature() {
    if (!s_feature) return;
    waitFor(s_fenceValue);
    NVSDK_NGX_D3D12_ReleaseFeature(s_feature);
    s_feature = nullptr;
}

bool makeFeature(ID3D12GraphicsCommandList* list, const Textures& t, int mode) {
    const uint32_t sizes[4] = {t.renderWidth, t.renderHeight, t.outputWidth, t.outputHeight};
    if (s_feature && s_featureMode == mode && std::equal(sizes, sizes + 4, s_featureSizes)) return true;
    releaseFeature();
    if (!s_params && NVSDK_NGX_FAILED(NVSDK_NGX_D3D12_AllocateParameters(&s_params))) return false;
    NVSDK_NGX_DLSS_Create_Params create{};
    create.Feature.InWidth = t.renderWidth;
    create.Feature.InHeight = t.renderHeight;
    create.Feature.InTargetWidth = t.outputWidth;
    create.Feature.InTargetHeight = t.outputHeight;
    create.Feature.InPerfQualityValue = quality(mode);
    // (the game's picture is SDR: its colors go in as they are)
    create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted;
    const NVSDK_NGX_Result r = NGX_D3D12_CREATE_DLSS_EXT(list, 1, 1, &s_feature, s_params, &create);
    if (NVSDK_NGX_FAILED(r)) {
        s_feature = nullptr;
        logf("dlss", "DLSS: %ux%u -> %ux%u: %s (0x%08X)", sizes[0], sizes[1], sizes[2], sizes[3], resultText(r), unsigned(r));
        return false;
    }
    std::copy(sizes, sizes + 4, s_featureSizes);
    s_featureMode = mode;
    logf("dlss", "DLSS %s: the 3D picture is drawn at %ux%u and shown at %ux%u", settings::dlssName(mode), sizes[0], sizes[1], sizes[2],
         sizes[3]);
    return true;
}

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    return b;
}

// R2_DLSS_DUMP=<folder>:<seconds since DLSS started>:<count> (tests): the frames from then on - color, depth, motion and output as
// <folder>/<n>_<name>.bin ("DLS1", width, height, bytes a pixel, then the rows) and their offsets in jitter.txt
struct Dump {
    std::string dir;
    double at = 0.0;
    uint64_t count = 0;
};
const Dump& dump() {
    static const Dump d = [] {
        Dump v;
        if (const char* e = getenv("R2_DLSS_DUMP")) {
            const std::string s = e;
            const size_t b = s.rfind(':'), a = b == std::string::npos || b == 0 ? b : s.rfind(':', b - 1);
            if (a != std::string::npos && a != b) {
                v.dir = s.substr(0, a);
                v.at = strtod(s.c_str() + a + 1, nullptr);
                v.count = strtoull(s.c_str() + b + 1, nullptr, 10);
            }
        }
        return v;
    }();
    return d;
}

void dumpTexture(const char* name, uint64_t n, ID3D12Resource* r, uint32_t pixelBytes) {
    const D3D12_RESOURCE_DESC desc = r->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot{};
    UINT64 total = 0;
    s_device->GetCopyableFootprints(&desc, 0, 1, 0, &foot, nullptr, nullptr, &total);
    const D3D12_HEAP_PROPERTIES heap{.Type = D3D12_HEAP_TYPE_READBACK};
    const D3D12_RESOURCE_DESC bufferDesc{.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, .Width = total, .Height = 1,
                                         .DepthOrArraySize = 1, .MipLevels = 1, .SampleDesc = {1, 0},
                                         .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
    ComPtr<ID3D12Resource> buffer;
    if (FAILED(s_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                 IID_PPV_ARGS(&buffer))))
        return;
    auto* list = beginList();
    if (!list) return;
    auto b = transition(r, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->ResourceBarrier(1, &b);
    const D3D12_TEXTURE_COPY_LOCATION dst{.pResource = buffer.Get(), .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = foot};
    const D3D12_TEXTURE_COPY_LOCATION src{.pResource = r, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = 0};
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    list->ResourceBarrier(1, &b);
    submitList();
    waitFor(s_fenceValue);
    void* data = nullptr;
    if (FAILED(buffer->Map(0, nullptr, &data))) return;
    const std::string path = dump().dir + "/" + std::to_string(n) + "_" + name + ".bin";
    if (FILE* f = fopen(path.c_str(), "wb")) {
        const uint32_t head[4] = {0x31534C44u, uint32_t(desc.Width), desc.Height, pixelBytes};
        fwrite(head, sizeof head, 1, f);
        for (UINT y = 0; y < desc.Height; y++)
            fwrite(static_cast<const char*>(data) + size_t(y) * foot.Footprint.RowPitch, size_t(desc.Width) * pixelBytes, 1, f);
        fclose(f);
    }
    buffer->Unmap(0, nullptr);
}

class Frame final : public aurora::gfx::TemporalFrame {
public:
    Frame(std::shared_ptr<Textures> textures, int mode) : t_(std::move(textures)), mode_(mode) {
        color = t_->color.texture;
        depth = t_->depth.texture;
        motion = t_->motion.texture;
        output = t_->output.texture;
    }
    void open() override {
        for (auto* t : {&t_->color, &t_->depth, &t_->motion}) t->begin();
    }
    void evaluate(const aurora::gfx::TemporalFrameInfo& info) override {
        for (auto* t : {&t_->color, &t_->depth, &t_->motion}) t->end();
        if (!run(info) && !s_broken.exchange(true)) setStatus("off after an error (see the log)");
        t_->output.written = true;
        t_->output.begin();
    }
    void close() override { t_->output.end(); }

private:
    bool run(const aurora::gfx::TemporalFrameInfo& info) {
        std::lock_guard lock{s_ngx};
        if (s_stage != Stage::Ready) return false;
        auto* list = beginList();
        if (!list) return false;
        if (!makeFeature(list, *t_, mode_)) {
            submitList();
            return false;
        }
        constexpr auto kCommon = D3D12_RESOURCE_STATE_COMMON;
        constexpr auto kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        constexpr auto kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        D3D12_RESOURCE_BARRIER barriers[4] = {
            transition(t_->color.resource.Get(), kCommon, kRead), transition(t_->depth.resource.Get(), kCommon, kRead),
            transition(t_->motion.resource.Get(), kCommon, kRead), transition(t_->output.resource.Get(), kCommon, kWrite)};
        list->ResourceBarrier(4, barriers);
        NVSDK_NGX_D3D12_DLSS_Eval_Params eval{};
        eval.Feature.pInColor = t_->color.resource.Get();
        eval.Feature.pInOutput = t_->output.resource.Get();
        eval.pInDepth = t_->depth.resource.Get();
        eval.pInMotionVectors = t_->motion.resource.Get();
        // (as the picture moved, right and down. Checked against a reference made from the inputs, in a still
        // picture: error on edges 1.6 so, 7.8 with both signs the other way)
        eval.InJitterOffsetX = info.jitterX;
        eval.InJitterOffsetY = info.jitterY;
        eval.InRenderSubrectDimensions = {info.renderWidth, info.renderHeight};
        eval.InReset = info.reset ? 1 : 0;
        eval.InMVScaleX = eval.InMVScaleY = 1.f;  // (from a pixel to where it was, in pixels as drawn)
        const NVSDK_NGX_Result r = NGX_D3D12_EVALUATE_DLSS_EXT(list, s_feature, s_params, &eval);
        for (auto& b : barriers) std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(4, barriers);
        submitList();
        if (NVSDK_NGX_FAILED(r)) {
            logf("dlss", "DLSS: evaluation failed: %s (0x%08X); off for this session", resultText(r), unsigned(r));
            return false;
        }
        static uint64_t n = 0;
        const uint64_t at = n++;
        static const u64 start = tbNow();
        static uint64_t dumped = 0;
        if (const auto& d = dump(); dumped < d.count && double(tbNow() - start) >= d.at * double(kTbClock)) {
            ++dumped;
            dumpTexture("color", at, t_->color.resource.Get(), 4);
            dumpTexture("depth", at, t_->depth.resource.Get(), 4);
            dumpTexture("motion", at, t_->motion.resource.Get(), 4);
            dumpTexture("output", at, t_->output.resource.Get(), 8);
            if (FILE* f = fopen((d.dir + "/jitter.txt").c_str(), "a")) {
                fprintf(f, "%llu %.6f %.6f %d\n", (unsigned long long)at, info.jitterX, info.jitterY, int(info.reset));
                fclose(f);
            }
        }
        return true;
    }
    std::shared_ptr<Textures> t_;
    int mode_;
};

class Upscaler final : public aurora::gfx::TemporalUpscaler {
public:
    bool render_size(uint32_t outputWidth, uint32_t outputHeight, uint32_t& renderWidth, uint32_t& renderHeight) override {
        if (s_stage != Stage::Ready || s_broken) return false;
        const int mode = s_mode;
        if (mode == 0 || outputWidth < 128 || outputHeight < 128) return false;
        if (mode == 1) {  // (DLAA: the same size)
            renderWidth = outputWidth;
            renderHeight = outputHeight;
            return true;
        }
        if (mode != mode_ || outputWidth != outputWidth_ || outputHeight != outputHeight_) {
            mode_ = mode;
            outputWidth_ = outputWidth;
            outputHeight_ = outputHeight;
            renderWidth_ = renderHeight_ = 0;
            unsigned w = 0, h = 0, maxW = 0, maxH = 0, minW = 0, minH = 0;
            float sharpness = 0.f;
            std::lock_guard lock{s_ngx};
            const NVSDK_NGX_Result r = NGX_DLSS_GET_OPTIMAL_SETTINGS(s_caps, outputWidth, outputHeight, quality(mode), &w, &h, &maxW,
                                                                     &maxH, &minW, &minH, &sharpness);
            if (NVSDK_NGX_FAILED(r) || w == 0 || h == 0) {
                logf("dlss", "DLSS %s: not for %ux%u", settings::dlssName(mode), outputWidth, outputHeight);
            } else {
                renderWidth_ = std::min<uint32_t>(w, outputWidth);
                renderHeight_ = std::min<uint32_t>(h, outputHeight);
            }
        }
        renderWidth = renderWidth_;
        renderHeight = renderHeight_;
        return renderWidth_ != 0;
    }
    std::shared_ptr<aurora::gfx::TemporalFrame> begin(const aurora::gfx::TemporalFrameInfo& info) override {
        if (s_broken) return nullptr;
        if (!textures_ || textures_->renderWidth != info.renderWidth || textures_->renderHeight != info.renderHeight ||
            textures_->outputWidth != info.outputWidth || textures_->outputHeight != info.outputHeight) {
            auto t = std::make_shared<Textures>();
            if (!t->create(info.renderWidth, info.renderHeight, info.outputWidth, info.outputHeight)) {
                s_broken = true;
                setStatus("off after an error (see the log)");
                return nullptr;
            }
            retire();
            textures_ = std::move(t);
        }
        return std::make_shared<Frame>(textures_, s_mode);
    }
    // The textures of another size, or of DLSS turned off: kept a few seconds more, until the frames on their
    // way and the GPU are done with them
    void retire() {
        if (textures_) retired_.push_back({std::move(textures_), tbNow()});
        textures_.reset();
    }
    void clean() {
        while (!retired_.empty() && tbNow() - retired_.front().since > 3 * u64(kTbClock)) retired_.erase(retired_.begin());
    }
    void drop() {
        textures_.reset();
        retired_.clear();
    }

private:
    struct Retired {
        std::shared_ptr<Textures> textures;
        u64 since;
    };
    std::shared_ptr<Textures> textures_;
    std::vector<Retired> retired_;
    int mode_ = 0;
    uint32_t outputWidth_ = 0, outputHeight_ = 0, renderWidth_ = 0, renderHeight_ = 0;
};
// R2_D3D12_DEBUG=1 (tests): Direct3D's debug layer (Windows' "Graphics Tools"), its messages in the log
void logDebugMessages() {
    static const bool on = getenv("R2_D3D12_DEBUG") != nullptr;
    if (!on) return;
    static ComPtr<ID3D12InfoQueue> queue;
    if (!queue) {
        const bool ok = SUCCEEDED(s_device.As(&queue));
        static bool told = false;
        if (!told) logf("d3d12", ok ? "its messages: on" : "its messages cannot be read");
        told = true;
        if (!ok) return;
    }
    static int logged = 0;
    static UINT64 seen = 0;
    const UINT64 n = queue->GetNumStoredMessages();
    if (seen == 0 && n != 0) logf("d3d12", "%llu messages so far (of any kind)", (unsigned long long)n);
    seen += n;
    for (UINT64 i = 0; i < n && logged < 60; i++) {
        SIZE_T size = 0;
        queue->GetMessage(i, nullptr, &size);
        std::vector<char> buffer(size);
        auto* m = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
        if (FAILED(queue->GetMessage(i, m, &size)) || m->Severity > D3D12_MESSAGE_SEVERITY_WARNING) continue;
        logged++;
        logf("d3d12", "%s: %.*s", m->Severity <= D3D12_MESSAGE_SEVERITY_ERROR ? "error" : "warning", int(m->DescriptionByteLength),
             m->pDescription);
    }
    queue->ClearStoredMessages();
}

Upscaler s_upscaler;
bool s_set = false;
bool s_capable = false;
#endif
}  // namespace

void beforeDevice() {
#ifdef R2_DLSS
    if (getenv("R2_D3D12_DEBUG")) {
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) {
            debug->EnableDebugLayer();
            logf("d3d12", "debug layer on");
        } else {
            logf("d3d12", "no debug layer (Windows' Graphics Tools are not installed)");
        }
    }
#endif
}

void init() {
#ifdef R2_DLSS
    if (s_device) return;
    if (aurora_get_backend() != BACKEND_D3D12) {
        setStatus("it needs Direct3D 12 (Windows' usual choice)");
        return;
    }
    const wgpu::Device device = aurora::gfx::device();
    s_device = dawn::native::d3d12::GetD3D12Device(device.Get());
    s_queue = dawn::native::d3d12::GetD3D12CommandQueue(device.Get());
    s_capable = s_device && s_queue && nvidiaDevice(s_device.Get());
    if (!s_capable) {
        setStatus("it needs an NVIDIA GeForce RTX graphics card");
    } else if (!device.HasFeature(wgpu::FeatureName::SharedTextureMemoryD3D12Resource) ||
               !device.HasFeature(wgpu::FeatureName::SharedFenceDXGISharedHandle)) {
        s_capable = false;
        setStatus("not available with this graphics driver");
    }
    update();
#endif
}

void update() {
#ifdef R2_DLSS
    if (!s_capable) return;
    // R2_DLSS_CYCLE=<seconds> (tests): the next mode every so often, through off
    static const double cycle = getenv("R2_DLSS_CYCLE") ? atof(getenv("R2_DLSS_CYCLE")) : 0.0;
    if (cycle > 0.0) settings::get().dlss = int(double(tbNow()) / double(kTbClock) / cycle) % settings::kDlssModes;
    logDebugMessages();
    const int wanted = aurora::gfx::sample_count() == 1 ? settings::get().dlss : 0;
    if (wanted && s_stage == Stage::Idle) {
        s_stage = Stage::Starting;
        setStatus("starting");
        std::thread(startNgx).detach();
    }
    const bool on = wanted && s_stage == Stage::Ready && !s_broken;
    if (on) s_mode = wanted;
    static u64 offSince = 0;
    s_upscaler.clean();
    if (!on && offSince && tbNow() - offSince > 3 * u64(kTbClock)) {  // (no frame uses it any more: its video memory back)
        std::lock_guard lock{s_ngx};
        releaseFeature();
        offSince = 0;
    }
    if (on != s_set) {
        s_set = on;
        aurora::gfx::set_temporal_upscaler(on ? &s_upscaler : nullptr);
        offSince = on ? 0 : tbNow();
        if (!on) s_upscaler.retire();
        if (on)
            setStatus("on");
        else if (s_stage == Stage::Ready && !s_broken)
            setStatus("off");
        logf("dlss", "DLSS %s", on ? settings::dlssName(wanted) : "off");
    }
#endif
}

void shutdown() {
#ifdef R2_DLSS
    if (!s_device || s_stage == Stage::Starting) return;
    if (s_set) {
        aurora::gfx::set_temporal_upscaler(nullptr);
        s_set = false;
    }
    std::lock_guard lock{s_ngx};
    releaseFeature();
    s_upscaler.drop();
    if (s_params) NVSDK_NGX_D3D12_DestroyParameters(s_params);
    if (s_caps) NVSDK_NGX_D3D12_DestroyParameters(s_caps);
    s_params = s_caps = nullptr;
    if (s_stage == Stage::Ready) NVSDK_NGX_D3D12_Shutdown1(s_device.Get());
    s_stage = Stage::Idle;
    s_list.Reset();
    for (auto& slot : s_slots) slot = {};
    s_fence.Reset();
    s_queue.Reset();
    s_device.Reset();
    s_capable = false;
#endif
}

bool built() {
#ifdef R2_DLSS
    return true;
#else
    return false;
#endif
}

bool capable() {
#ifdef R2_DLSS
    return s_capable && s_stage != Stage::Failed && !s_broken;
#else
    return false;
#endif
}

std::string status() {
    std::lock_guard lock{s_statusMutex};
    return s_status;
}

std::string perfText() {
#ifdef R2_DLSS
    if (!s_set) return {};
    const auto st = aurora::gfx::temporal_stats();
    static uint64_t frames = 0;
    static uint32_t resets = 0;
    char text[220];
    snprintf(text, sizeof text, "DLSS %s: %llu frames, %ux%u -> %ux%u; last frame %u draws, %u paired, %u moving; %u cuts",
             settings::dlssName(s_mode), (unsigned long long)(st.frames - frames), st.renderWidth, st.renderHeight, st.outputWidth,
             st.outputHeight, st.draws, st.paired, st.moving, st.resets - resets);
    frames = st.frames;
    resets = st.resets;
    return text;
#else
    return {};
#endif
}

}  // namespace rt::gfx::dlss
