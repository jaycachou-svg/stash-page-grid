#include "stash_early_draw.hpp"
#include "imgui.h"
#include "stash_early_shaders.hpp"
#include "stash_early_client.hpp"
#include <cmath>
#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <MinHook.h>
#include <intrin.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace StashEarly {
namespace {
using Microsoft::WRL::ComPtr;
using List = ID3D12GraphicsCommandList;
using Queue = ID3D12CommandQueue;
constexpr DXGI_FORMAT uiFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
using ClientBuild::cursorDraw;
constexpr int tileSize = 64;
constexpr size_t maxAtlasWords = 32 * 1024 * 1024 / sizeof(uint32_t);
constexpr size_t maxPending = 16;

using ResetFn = HRESULT(STDMETHODCALLTYPE*)(List*, ID3D12CommandAllocator*, ID3D12PipelineState*);
using ClearFn = void(STDMETHODCALLTYPE*)(List*, ID3D12PipelineState*);
using DrawFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, UINT, UINT);
using TopologyFn = void(STDMETHODCALLTYPE*)(List*, D3D12_PRIMITIVE_TOPOLOGY);
using ViewportFn = void(STDMETHODCALLTYPE*)(List*, UINT, const D3D12_VIEWPORT*);
using ScissorFn = void(STDMETHODCALLTYPE*)(List*, UINT, const D3D12_RECT*);
using PipelineFn = void(STDMETHODCALLTYPE*)(List*, ID3D12PipelineState*);
using HeapsFn = void(STDMETHODCALLTYPE*)(List*, UINT, ID3D12DescriptorHeap* const*);
using RootFn = void(STDMETHODCALLTYPE*)(List*, ID3D12RootSignature*);
using TableFn = void(STDMETHODCALLTYPE*)(List*, UINT, D3D12_GPU_DESCRIPTOR_HANDLE);
using AddressFn = void(STDMETHODCALLTYPE*)(List*, UINT, D3D12_GPU_VIRTUAL_ADDRESS);
using ConstantFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, UINT);
using ConstantsFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, const void*, UINT);
using TargetFn = void(STDMETHODCALLTYPE*)(List*, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*, BOOL,
    const D3D12_CPU_DESCRIPTOR_HANDLE*);
using MarkerFn = void(STDMETHODCALLTYPE*)(List*, UINT, const void*, UINT);
using BundleFn = void(STDMETHODCALLTYPE*)(List*, List*);
using ExecuteFn = void(STDMETHODCALLTYPE*)(Queue*, UINT, ID3D12CommandList* const*);
using RtvFn = void(STDMETHODCALLTYPE*)(ID3D12Device*, ID3D12Resource*, const D3D12_RENDER_TARGET_VIEW_DESC*,
    D3D12_CPU_DESCRIPTOR_HANDLE);

ResetFn realReset{};
ClearFn realClear{};
DrawFn realDraw{};
TopologyFn realTopology{};
ViewportFn realViewport{};
ScissorFn realScissor{};
PipelineFn realPipeline{};
HeapsFn realHeaps{};
RootFn realRoot{};
TableFn realTable{};
AddressFn realCbv{}, realSrv{}, realUav{};
ConstantFn realConstant{};
ConstantsFn realConstants{};
TargetFn realTargets{};
MarkerFn realMarker{};
BundleFn realBundle{};
ExecuteFn realExecute{};
RtvFn realRtv{};

struct Vertex { float x, y, u, v; ImU32 color; };
static_assert(sizeof(Vertex) == 20);
struct Range { UINT first, count; ImVec4 clip; };
struct CpuAtlas {
    const void* source{};
    ImTextureID texture{};
    int width{}, height{};
    std::vector<uint32_t> rgba;
};
struct Frame {
    std::shared_ptr<const CpuAtlas> atlas;
    std::vector<Vertex> vertices;
    std::vector<Range> ranges;
    UINT width{}, height{};
    ULONGLONG tick{}, epoch{};
};
struct Uploads {
    ComPtr<ID3D12Resource> mesh, atlas;
    UINT width{}, height{};
    ULONGLONG epoch{};
};
struct Recording { List* list{}; std::shared_ptr<Uploads> uploads; };
struct Retirement { UINT64 value{}; std::shared_ptr<Uploads> uploads; };
struct Target { SIZE_T handle{}; UINT64 width{}; UINT height{}; DXGI_FORMAT format{}; };

enum class Kind { None, Table, Cbv, Srv, Uav, Constants };
struct Binding {
    Kind kind{};
    UINT64 value{}, validWords{};
    std::array<UINT, 64> words{};
};
struct State {
    List* list{};
    ID3D12PipelineState* pipeline{};
    ID3D12RootSignature* root{};
    D3D12_PRIMITIVE_TOPOLOGY topology{};
    D3D12_VIEWPORT viewport{};
    D3D12_RECT scissor{};
    SIZE_T target{};
    bool haveViewport{}, haveScissor{}, marker{}, invalid{};
    std::array<Binding, 32> bindings{};
    ULONGLONG markerEpoch{};
};
std::atomic_bool enabled{}, holding{};
std::atomic<const char*> status{"Stash early: waiting for the native item marker."};
void Report(const char* detail) noexcept { status.store(detail, std::memory_order_relaxed); }
std::atomic_uint callbacks{};
std::atomic_uint64_t epoch{1};
std::mutex mutex;
uintptr_t imageBase{};
std::array<void*, 22> hooks{};
size_t hookCount{};
bool ownsMinHook{}, failed{}, drawn{};
UINT drawnWidth{}, drawnHeight{};
ULONGLONG drawnTime{};
std::array<Target, 4096> targets{};
size_t replacementTarget{};
std::array<Recording, maxPending> recorded{};
std::array<Retirement, maxPending> retired{};
std::shared_ptr<const Frame> pending;
std::shared_ptr<const CpuAtlas> latestAtlas, uploadedAtlas;
ComPtr<ID3D12Resource> atlasTexture;
ComPtr<ID3D12Device> gpu;
ComPtr<ID3D12RootSignature> gridRoot;
ComPtr<ID3D12PipelineState> gridPipeline;
ComPtr<ID3D12Fence> fence;
ComPtr<Queue> gameQueue;
UINT64 fenceValue{};
struct Activity {
    Activity() noexcept { callbacks.fetch_add(1, std::memory_order_acq_rel); }
    ~Activity() { callbacks.fetch_sub(1, std::memory_order_acq_rel); }
};

State& Snapshot(List* list) noexcept {
    struct Cache { std::array<State, 16> states{}; State* current{}; size_t next{}; };
    thread_local Cache cache;
    if (cache.current && cache.current->list == list) return *cache.current;
    for (auto& state : cache.states) if (state.list == list) {
        cache.current = &state;
        return state;
    }
    auto& state = cache.states[cache.next++ % cache.states.size()];
    state = {};
    state.list = list;
    cache.current = &state;
    return state;
}

void ResetSnapshot(List* list, ID3D12PipelineState* initial) noexcept {
    auto& state = Snapshot(list);
    state = {};
    state.list = list;
    state.pipeline = initial;
}

HRESULT STDMETHODCALLTYPE Reset(List* list, ID3D12CommandAllocator* allocator, ID3D12PipelineState* initial) {
    Activity activity;
    const auto result = realReset(list, allocator, initial);
    if (SUCCEEDED(result)) {
        ResetSnapshot(list, initial);
        std::lock_guard lock(mutex);
        if (!failed) for (auto& entry : recorded) if (entry.list == list) { entry = {}; break; }
    }
    return result;
}
void STDMETHODCALLTYPE Clear(List* list, ID3D12PipelineState* initial) {
    Activity activity;
    ResetSnapshot(list, initial);
    realClear(list, initial);
}
void STDMETHODCALLTYPE Topology(List* list, D3D12_PRIMITIVE_TOPOLOGY value) {
    Activity activity;
    Snapshot(list).topology = value; realTopology(list, value);
}
void STDMETHODCALLTYPE Viewport(List* list, UINT count, const D3D12_VIEWPORT* value) {
    Activity activity;
    auto& state = Snapshot(list);
    state.haveViewport = count == 1 && value;
    if (state.haveViewport) state.viewport = *value;
    realViewport(list, count, value);
}
void STDMETHODCALLTYPE Scissor(List* list, UINT count, const D3D12_RECT* value) {
    Activity activity;
    auto& state = Snapshot(list);
    state.haveScissor = count == 1 && value;
    if (state.haveScissor) state.scissor = *value;
    realScissor(list, count, value);
}
void STDMETHODCALLTYPE Pipeline(List* list, ID3D12PipelineState* value) {
    Activity activity;
    Snapshot(list).pipeline = value; realPipeline(list, value);
}
void STDMETHODCALLTYPE Heaps(List* list, UINT count, ID3D12DescriptorHeap* const* values) {
    Activity activity;
    for (auto& binding : Snapshot(list).bindings) if (binding.kind == Kind::Table) binding.kind = Kind::None;
    realHeaps(list, count, values);
}
void STDMETHODCALLTYPE Root(List* list, ID3D12RootSignature* value) {
    Activity activity;
    auto& state = Snapshot(list);
    if (state.root != value) {
        state.root = value;
        for (auto& binding : state.bindings) binding.kind = Kind::None;
    }
    realRoot(list, value);
}
void Address(List* list, UINT slot, UINT64 value, Kind kind) noexcept {
    auto& state = Snapshot(list);
    if (slot >= state.bindings.size()) { state.invalid = true; return; }
    state.bindings[slot].kind = kind;
    state.bindings[slot].value = value;
}
void STDMETHODCALLTYPE Table(List* list, UINT slot, D3D12_GPU_DESCRIPTOR_HANDLE value) {
    Activity activity;
    Address(list, slot, value.ptr, Kind::Table); realTable(list, slot, value);
}
void STDMETHODCALLTYPE Cbv(List* list, UINT slot, UINT64 value) {
    Activity activity;
    Address(list, slot, value, Kind::Cbv); realCbv(list, slot, value);
}
void STDMETHODCALLTYPE Srv(List* list, UINT slot, UINT64 value) {
    Activity activity;
    Address(list, slot, value, Kind::Srv); realSrv(list, slot, value);
}
void STDMETHODCALLTYPE Uav(List* list, UINT slot, UINT64 value) {
    Activity activity;
    Address(list, slot, value, Kind::Uav); realUav(list, slot, value);
}
void SaveConstants(List* list, UINT slot, UINT count, const void* values, UINT offset) noexcept {
    auto& state = Snapshot(list);
    if (slot >= state.bindings.size() || !values || offset >= 64 || count > 64 - offset) {
        state.invalid = true;
        return;
    }
    auto& binding = state.bindings[slot];
    if (binding.kind != Kind::Constants) { binding.kind = Kind::Constants; binding.validWords = 0; }
    std::memcpy(binding.words.data() + offset, values, count * sizeof(UINT));
    for (UINT n = 0; n < count; ++n) binding.validWords |= UINT64{1} << (offset + n);
}
void STDMETHODCALLTYPE Constant(List* list, UINT slot, UINT value, UINT offset) {
    Activity activity;
    SaveConstants(list, slot, 1, &value, offset); realConstant(list, slot, value, offset);
}
void STDMETHODCALLTYPE Constants(List* list, UINT slot, UINT count, const void* values, UINT offset) {
    Activity activity;
    SaveConstants(list, slot, count, values, offset); realConstants(list, slot, count, values, offset);
}
void STDMETHODCALLTYPE Targets(List* list, UINT count, const D3D12_CPU_DESCRIPTOR_HANDLE* values,
                               BOOL range, const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    Activity activity;
    Snapshot(list).target = count == 1 && values && !depth ? values[0].ptr : 0;
    realTargets(list, count, values, range, depth);
}
void STDMETHODCALLTYPE Rtv(ID3D12Device* device, ID3D12Resource* resource,
                           const D3D12_RENDER_TARGET_VIEW_DESC* view, D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    Activity activity;
    realRtv(device, resource, view, handle);
    Target target{handle.ptr};
    if (resource) {
        const auto desc = resource->GetDesc();
        target = {handle.ptr, desc.Width, desc.Height, view && view->Format != DXGI_FORMAT_UNKNOWN ? view->Format : desc.Format};
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.SampleDesc.Count != 1 ||
            (view && (view->ViewDimension != D3D12_RTV_DIMENSION_TEXTURE2D || view->Texture2D.MipSlice != 0)))
            target.format = DXGI_FORMAT_UNKNOWN;
    }
    std::lock_guard lock(mutex);
    for (auto& known : targets) if (known.handle == handle.ptr) { known = target; return; }
    targets[replacementTarget++ % targets.size()] = target;
}
bool CursorMarker(const void* data, UINT count) noexcept {
    constexpr char narrow[] = "ProgressionHelper";
    constexpr wchar_t wide[] = L"ProgressionHelper";
    constexpr size_t n = sizeof(narrow) - 1, w = sizeof(wide) - sizeof(wchar_t);
    if (!data || count < n) return false;
    const auto* bytes = static_cast<const unsigned char*>(data);
    const auto size = std::min(count, 512u);
    for (size_t i = 0; i + n <= size; ++i)
        if (!std::memcmp(bytes + i, narrow, n) || (i + w <= size && !std::memcmp(bytes + i, wide, w))) return true;
    return false;
}
void STDMETHODCALLTYPE Marker(List* list, UINT metadata, const void* data, UINT count) {
    Activity activity;
    if (holding.load(std::memory_order_relaxed)) {
        auto& state = Snapshot(list);
        state.marker = CursorMarker(data, count);
        state.markerEpoch = epoch.load(std::memory_order_relaxed);
    }
    realMarker(list, metadata, data, count);
}
void STDMETHODCALLTYPE Bundle(List* list, List* nested) {
    Activity activity;
    Snapshot(list).invalid = true;
    realBundle(list, nested);
}

bool ExpectedBindings(const State& state) noexcept {
    for (const auto index : {0, 1, 8, 9, 19, 22})
        if (state.bindings[index].kind != Kind::Cbv) return false;
    for (const auto index : {3, 10, 13, 15})
        if (state.bindings[index].kind != Kind::Table) return false;
    return true;
}
void RestoreGraphics(List* list, const State& state) noexcept {
    realPipeline(list, state.pipeline);
    realRoot(list, state.root);
    realTopology(list, state.topology);
    for (UINT index = 0; index < state.bindings.size(); ++index) {
        const auto& binding = state.bindings[index];
        switch (binding.kind) {
        case Kind::Table: realTable(list, index, {binding.value}); break;
        case Kind::Cbv: realCbv(list, index, binding.value); break;
        case Kind::Srv: realSrv(list, index, binding.value); break;
        case Kind::Uav: realUav(list, index, binding.value); break;
        case Kind::Constants:
            for (UINT word = 0; word < binding.words.size(); ++word) {
                if (binding.validWords & (UINT64{1} << word))
                    realConstant(list, index, binding.words[word], word);
            }
            break;
        default: break;
        }
    }
}

bool PreparePipeline(List* list) {
    ComPtr<ID3D12Device> device;
    if (FAILED(list->GetDevice(IID_PPV_ARGS(&device)))) return false;
    if (gridPipeline) return device.Get() == gpu.Get();
    D3D12_ROOT_PARAMETER slots[4]{};
    slots[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    slots[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    slots[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    slots[1].Descriptor.ShaderRegister = 1;
    slots[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    slots[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    slots[2].Constants.Num32BitValues = 6;
    slots[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    slots[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    slots[3].Constants.ShaderRegister = 1;
    slots[3].Constants.Num32BitValues = 1;
    slots[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_ROOT_SIGNATURE_DESC signature{};
    signature.NumParameters = 4;
    signature.pParameters = slots;
    ComPtr<ID3DBlob> rootBlob, vertex, pixel;
    ComPtr<ID3D12RootSignature> root;
    const auto runtime = GetModuleHandleW(L"d3d12.dll");
    const auto serialize = runtime ? reinterpret_cast<PFN_D3D12_SERIALIZE_ROOT_SIGNATURE>(
        GetProcAddress(runtime, "D3D12SerializeRootSignature")) : nullptr;
    if (!serialize || FAILED(serialize(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &rootBlob, nullptr))
        || FAILED(device->CreateRootSignature(0, rootBlob->GetBufferPointer(), rootBlob->GetBufferSize(), IID_PPV_ARGS(&root)))
        || FAILED(D3DCompile(vertexShader, sizeof(vertexShader) - 1, nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &vertex, nullptr))
        || FAILED(D3DCompile(pixelShader, sizeof(pixelShader) - 1, nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &pixel, nullptr))) return false;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root.Get();
    pso.VS = {vertex->GetBufferPointer(), vertex->GetBufferSize()};
    pso.PS = {pixel->GetBufferPointer(), pixel->GetBufferSize()};
    pso.SampleMask = UINT_MAX;
    pso.SampleDesc.Count = 1;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = uiFormat;
    auto& blend = pso.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    // 320 stores remaining background coverage in UI target alpha. Its
    // stencil keeps alpha <= 1/255, so preserve the native blend equation.
    blend.SrcBlendAlpha = D3D12_BLEND_ZERO;
    blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.LogicOp = D3D12_LOGIC_OP_NOOP;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12Fence> completed;
    if (FAILED(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline)))
        || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&completed)))) return false;
    gpu = std::move(device);
    gridRoot = std::move(root);
    gridPipeline = std::move(pipeline);
    fence = std::move(completed);
    return true;
}

ComPtr<ID3D12Resource> Upload(const void* bytes, size_t size) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC description{};
    description.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    description.Width = size;
    description.Height = description.DepthOrArraySize = description.MipLevels = 1;
    description.SampleDesc.Count = 1;
    description.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> resource;
    if (FAILED(gpu->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &description,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&resource)))) return {};
    void* memory{};
    const D3D12_RANGE noRead{};
    if (FAILED(resource->Map(0, &noRead, &memory))) return {};
    std::memcpy(memory, bytes, size);
    resource->Unmap(0, nullptr);
    return resource;
}

void Reclaim() noexcept {
    if (!fence || failed) return;
    const auto completed = fence->GetCompletedValue();
    if (completed == UINT64_MAX) { failed = true; return; }
    for (auto& item : retired) if (item.value && item.value <= completed) item = {};
}

bool CoversTarget(const State& state, const Frame& frame) noexcept {
    const auto target = std::find_if(targets.begin(), targets.end(),
        [&](const Target& value) { return value.handle == state.target; });
    return target != targets.end() && target->format == uiFormat && target->width == frame.width && target->height == frame.height
        && state.haveViewport && state.haveScissor && state.viewport.TopLeftX == 0 && state.viewport.TopLeftY == 0
        && state.viewport.Width == frame.width && state.viewport.Height == frame.height
        && state.viewport.MinDepth == 0 && state.viewport.MaxDepth == 1
        && state.scissor.left == 0 && state.scissor.top == 0
        && state.scissor.right == LONG(frame.width) && state.scissor.bottom == LONG(frame.height);
}

void Insert(List* list, const State& state) {
    if (state.invalid || !state.pipeline || !state.root || !state.target
        || state.topology != D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP || !ExpectedBindings(state)) {
        Report("Stash early: native graphics state incomplete; used the existing overlay.");
        return;
    }
    std::lock_guard lock(mutex);
    if (!enabled.load(std::memory_order_relaxed) || failed) {
        Report("Stash early: disabled after a GPU submission failure; used the existing overlay.");
        return;
    }
    if (!pending) { Report("Stash early: waiting for the next grid packet."); return; }
    const auto& frame = *pending;
    if (frame.epoch != epoch.load(std::memory_order_relaxed)
        || GetTickCount64() - frame.tick > 125) {
        Report("Stash early: grid packet expired before the native draw.");
        return;
    }
    if (!CoversTarget(state, frame)) {
        Report("Stash early: HDR target or viewport unverified; used the existing overlay.");
        return;
    }
    if (std::any_of(recorded.begin(), recorded.end(), [=](const Recording& entry) { return entry.list == list; })) return;
    auto available = std::find_if(recorded.begin(), recorded.end(), [](const Recording& entry) { return !entry.list; });
    Reclaim();
    if (failed || available == recorded.end() ||
        std::none_of(retired.begin(), retired.end(), [](const Retirement& entry) { return !entry.uploads; })
        || !PreparePipeline(list)) {
        Report("Stash early: graphics pipeline or upload queue unavailable; used the existing overlay.");
        return;
    }

    if (uploadedAtlas != frame.atlas) {
        auto uploaded = Upload(frame.atlas->rgba.data(), frame.atlas->rgba.size() * sizeof(uint32_t));
        if (!uploaded) { Report("Stash early: could not upload the font atlas."); return; }
        atlasTexture = std::move(uploaded);
        uploadedAtlas = frame.atlas;
    }
    auto data = std::make_shared<Uploads>();
    data->width = frame.width; data->height = frame.height; data->epoch = frame.epoch;
    data->atlas = atlasTexture;
    data->mesh = Upload(frame.vertices.data(), frame.vertices.size() * sizeof(Vertex));
    if (!data->mesh) { Report("Stash early: could not upload the mesh."); return; }
    *available = {list, data};

    realPipeline(list, gridPipeline.Get());
    realRoot(list, gridRoot.Get());
    realTopology(list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    realSrv(list, 0, data->mesh->GetGPUVirtualAddress());
    realSrv(list, 1, data->atlas->GetGPUVirtualAddress());
    for (const auto& range : frame.ranges) {
        struct ConstantsData { ImVec4 clip; int width, height; };
        const ConstantsData values{range.clip, frame.atlas->width, frame.atlas->height};
        realConstants(list, 2, 6, &values, 0);
        realConstant(list, 3, range.first, 0);
        realDraw(list, range.count, 1, 0, 0);
    }
    RestoreGraphics(list, state);
    pending.reset();
    Report("Stash early: native item layer recorded; waiting for queue submission.");
}

void STDMETHODCALLTYPE Draw(List* list, UINT vertices, UINT instances, UINT firstVertex, UINT firstInstance) {
    Activity activity;
    if (enabled.load(std::memory_order_acquire) && holding.load(std::memory_order_relaxed)
        && vertices == 4 && instances == 1 && !firstVertex && !firstInstance
        && reinterpret_cast<uintptr_t>(_ReturnAddress()) == imageBase + cursorDraw) {
        auto& state = Snapshot(list);
        if (state.marker && state.markerEpoch == epoch.load(std::memory_order_relaxed)) {
            state.marker = false;
            try { Insert(list, state); } catch (...) { }
        }
    }
    realDraw(list, vertices, instances, firstVertex, firstInstance);
}

void STDMETHODCALLTYPE Execute(Queue* queue, UINT count, ID3D12CommandList* const* lists) {
    Activity activity;
    std::array<Retirement*, maxPending> tracked{};
    size_t used = 0;
    {
        std::lock_guard lock(mutex);
        if (!failed && fence) {
            Reclaim();
            for (UINT index = 0; !failed && index < count; ++index) {
                const auto record = std::find_if(recorded.begin(), recorded.end(), [&](const Recording& entry) {
                    return entry.list && static_cast<ID3D12CommandList*>(entry.list) == lists[index];
                });
                if (record == recorded.end()) continue;
                auto slot = std::find_if(retired.begin(), retired.end(), [](const Retirement& entry) { return !entry.uploads; });
                if (slot == retired.end() || (gameQueue && gameQueue.Get() != queue) ||
                    queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) {
                    failed = true;
                    break;
                }
                if (!gameQueue) gameQueue = queue;
                slot->uploads = record->uploads;
                tracked[used++] = &*slot;
            }
        }
    }
    realExecute(queue, count, lists);
    if (!used) return;
    std::lock_guard lock(mutex);
    if (failed) return;
    const auto value = ++fenceValue;
    if (FAILED(queue->Signal(fence.Get(), value))) { failed = true; return; }
    const auto now = GetTickCount64();
    for (size_t index = 0; index < used; ++index) {
        auto& entry = *tracked[index];
        entry.value = value;
        if (entry.uploads->epoch == epoch.load(std::memory_order_relaxed)) {
            Report("Stash early: layered frame submitted.");
            drawn = true;
            drawnWidth = entry.uploads->width;
            drawnHeight = entry.uploads->height;
            drawnTime = now;
        }
    }
}

// Store only the font and material tiles sampled by the current grid. The
// table at the start of the GPU buffer maps original atlas coordinates to tiles.
std::vector<unsigned char> ReferencedTiles(const Frame& frame, int width, int height) {
    const int columns = (width + tileSize - 1) / tileSize;
    const int rows = (height + tileSize - 1) / tileSize;
    std::vector<unsigned char> used(size_t(columns) * rows);
    if (frame.vertices.size() % 3 != 0) return {};
    const auto coordinate = [](float normalized, int size, int extra) {
        const float texel = std::clamp(normalized, 0.0f, 1.0f) * size - 0.5f;
        return std::clamp(static_cast<int>(std::floor(texel)) + extra, 0, size - 1) / tileSize;
    };
    for (size_t i = 0; i < frame.vertices.size(); i += 3) {
        const auto& a = frame.vertices[i];
        const auto& b = frame.vertices[i + 1];
        const auto& c = frame.vertices[i + 2];
        if (!std::isfinite(a.u) || !std::isfinite(b.u) || !std::isfinite(c.u)
            || !std::isfinite(a.v) || !std::isfinite(b.v) || !std::isfinite(c.v)) return {};
        const int left = coordinate(std::min({a.u, b.u, c.u}), width, 0);
        const int right = coordinate(std::max({a.u, b.u, c.u}), width, 1);
        const int top = coordinate(std::min({a.v, b.v, c.v}), height, 0);
        const int bottom = coordinate(std::max({a.v, b.v, c.v}), height, 1);
        for (int y = top; y <= bottom; ++y)
            for (int x = left; x <= right; ++x) used[size_t(y) * columns + x] = 1;
    }
    return used;
}

bool CoversTiles(const CpuAtlas& atlas, const std::vector<unsigned char>& used) noexcept {
    if (atlas.rgba.size() < used.size()) return false;
    for (size_t i = 0; i < used.size(); ++i) if (used[i] && !atlas.rgba[i]) return false;
    return true;
}

std::shared_ptr<CpuAtlas> PackAtlas(const unsigned char* pixels, ImTextureID texture,
    int width, int height, const std::vector<unsigned char>& used) {
    constexpr size_t wordsPerTile = tileSize * tileSize;
    const auto tiles = static_cast<size_t>(std::count(used.begin(), used.end(), 1));
    const size_t words = used.size() + tiles * wordsPerTile;
    if (!tiles || words > maxAtlasWords) return {};
    auto result = std::make_shared<CpuAtlas>();
    result->source = pixels;
    result->texture = texture;
    result->width = width;
    result->height = height;
    result->rgba.resize(words);
    const int columns = (width + tileSize - 1) / tileSize;
    size_t next = used.size();
    for (size_t tile = 0; tile < used.size(); ++tile) {
        if (!used[tile]) continue;
        result->rgba[tile] = static_cast<uint32_t>(next);
        const int x = static_cast<int>(tile % columns) * tileSize;
        const int y = static_cast<int>(tile / columns) * tileSize;
        const int copiedWidth = std::min(tileSize, width - x);
        const int copiedHeight = std::min(tileSize, height - y);
        for (int row = 0; row < copiedHeight; ++row) {
            const auto* src = pixels + (size_t(y + row) * width + x) * 4;
            std::memcpy(result->rgba.data() + next + row * tileSize, src, copiedWidth * 4);
        }
        next += wordsPerTile;
    }
    return result;
}

bool MatchClient() noexcept {
    const auto* module = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    if (!ClientBuild::MatchesHeader(module, 1024)) return false;
    const auto* site = module + ClientBuild::drawSiteOffset;
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(site, &region, sizeof(region)) || region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    const auto protection = region.Protect & 0xff;
    if (protection != PAGE_EXECUTE_READ && protection != PAGE_EXECUTE_READWRITE
        && protection != PAGE_EXECUTE_WRITECOPY) return false;
    const auto offset = static_cast<size_t>(site - static_cast<const BYTE*>(region.BaseAddress));
    if (offset > region.RegionSize || region.RegionSize - offset < ClientBuild::drawSite.size()
        || !ClientBuild::MatchesDrawSite(site)) return false;
    imageBase = reinterpret_cast<uintptr_t>(module);
    return true;
}

template<class Function>
bool Hook(void* address, void* detour, Function& original) {
    if (hookCount >= hooks.size() || MH_CreateHook(address, detour, reinterpret_cast<void**>(&original)) != MH_OK) return false;
    hooks[hookCount++] = address;
    return MH_QueueEnableHook(address) == MH_OK;
}
}  // namespace

bool Start() noexcept {
    if (enabled.load(std::memory_order_acquire)) return true;
    if (hookCount || !MatchClient()) {
        Report("Stash early: verified runtime draw site not available.");
        return false;
    }
    const auto runtime = GetModuleHandleW(L"d3d12.dll");
    const auto create = runtime ? reinterpret_cast<decltype(&D3D12CreateDevice)>(
        GetProcAddress(runtime, "D3D12CreateDevice")) : nullptr;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    ComPtr<Queue> queue;
    const D3D12_COMMAND_QUEUE_DESC desc{};
    if (!create || FAILED(create(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))) ||
        FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list))) ||
        FAILED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)))) {
        Report("Stash early: Direct3D 12 initialization failed.");
        return false;
    }
    const auto result = MH_Initialize();
    if (result != MH_OK && result != MH_ERROR_ALREADY_INITIALIZED) {
        Report("Stash early: graphics hook initialization failed.");
        return false;
    }
    ownsMinHook = result == MH_OK;
    auto** listMethods = *reinterpret_cast<void***>(list.Get());
    auto** queueMethods = *reinterpret_cast<void***>(queue.Get());
    auto** deviceMethods = *reinterpret_cast<void***>(device.Get());
#define LIST_HOOK(slot, detour, original) Hook(listMethods[slot], reinterpret_cast<void*>(detour), original)
    const bool installed = LIST_HOOK(10, Reset, realReset) && LIST_HOOK(11, Clear, realClear) &&
        LIST_HOOK(12, Draw, realDraw) && LIST_HOOK(20, Topology, realTopology) &&
        LIST_HOOK(21, Viewport, realViewport) && LIST_HOOK(22, Scissor, realScissor) &&
        LIST_HOOK(25, Pipeline, realPipeline) && LIST_HOOK(27, Bundle, realBundle) &&
        LIST_HOOK(28, Heaps, realHeaps) && LIST_HOOK(30, Root, realRoot) &&
        LIST_HOOK(32, Table, realTable) && LIST_HOOK(34, Constant, realConstant) &&
        LIST_HOOK(36, Constants, realConstants) && LIST_HOOK(38, Cbv, realCbv) &&
        LIST_HOOK(40, Srv, realSrv) && LIST_HOOK(42, Uav, realUav) &&
        LIST_HOOK(46, Targets, realTargets) && LIST_HOOK(57, Marker, realMarker) &&
        Hook(queueMethods[10], reinterpret_cast<void*>(Execute), realExecute) &&
        Hook(deviceMethods[20], reinterpret_cast<void*>(Rtv), realRtv);
#undef LIST_HOOK
    if (!installed || MH_ApplyQueued() != MH_OK) {
        Stop();
        Report("Stash early: graphics hook registration failed.");
        return false;
    }
    Report("Stash early: waiting for the native item marker.");
    enabled.store(true, std::memory_order_release);
    return true;
}

void Stop() noexcept {
    enabled.store(false, std::memory_order_release);
    holding.store(false, std::memory_order_relaxed);
    for (size_t index = 0; index < hookCount; ++index) MH_DisableHook(hooks[index]);
    while (callbacks.load(std::memory_order_acquire)) Sleep(0);
    for (size_t index = 0; index < hookCount; ++index) MH_RemoveHook(hooks[index]);
    hookCount = 0;
    if (ownsMinHook) { MH_Uninitialize(); ownsMinHook = false; }
    std::lock_guard lock(mutex);
    if (fence && fenceValue && !failed && fence->GetCompletedValue() < fenceValue) {
        if (const auto event = CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
            if (SUCCEEDED(fence->SetEventOnCompletion(fenceValue, event))) WaitForSingleObject(event, 3000);
            CloseHandle(event);
        }
    }
    const bool unknownGpuUse = failed || (fence && fence->GetCompletedValue() < fenceValue);
    // An unreset list still names its upload resources even if its last submitted fence finished.
    bool retained = false;
    for (auto& entry : recorded) if (entry.uploads) {
        if (entry.uploads->mesh) { entry.uploads->mesh.Detach(); entry.uploads->atlas.Detach(); }
        retained = true;
    }
    if (unknownGpuUse) {
        for (auto& entry : retired) if (entry.uploads && entry.uploads->mesh) {
            entry.uploads->mesh.Detach(); entry.uploads->atlas.Detach();
            retained = true;
        }
    }
    if (retained) { gridRoot.Detach(); gridPipeline.Detach(); }
    recorded = {};
    retired = {};
    targets = {};
    replacementTarget = 0;
    pending.reset();
    latestAtlas.reset();
    uploadedAtlas.reset();
    atlasTexture.Reset(); gridRoot.Reset(); gridPipeline.Reset();
    fence.Reset(); gameQueue.Reset(); gpu.Reset();
    fenceValue = 0;
    drawn = false;
    failed = false;
    epoch.fetch_add(1, std::memory_order_relaxed);
}

bool Available() noexcept { return enabled.load(std::memory_order_acquire); }
const char* Status() noexcept { return status.load(std::memory_order_relaxed); }

void SetHolding(bool value) noexcept {
    if (holding.exchange(value, std::memory_order_relaxed) != value) {
        epoch.fetch_add(1, std::memory_order_relaxed);
        if (value) Report("Stash early: waiting for the native item marker.");
    }
}

void Invalidate() noexcept {
    holding.store(false, std::memory_order_relaxed);
    epoch.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(mutex);
    pending.reset(); latestAtlas.reset(); drawn = false;
}

bool Consume(float width, float height) noexcept {
    std::lock_guard lock(mutex);
    const bool present = drawn && drawnWidth == width && drawnHeight == height && GetTickCount64() - drawnTime < 125;
    drawn = false;
    return present;
}

void Publish(const ImDrawList& list, ImFontAtlas& fonts, float width, float height) noexcept {
    if (!Available() || list.IdxBuffer.Size < 1 || list.IdxBuffer.Size > 240000 ||
        !(width >= 1 && width <= 16384 && height >= 1 && height <= 16384)) return;
    try {
        const auto current = epoch.load(std::memory_order_relaxed);
        auto next = std::make_shared<Frame>();
        next->width = static_cast<UINT>(width);
        next->height = static_cast<UINT>(height);
        next->vertices.reserve(list.IdxBuffer.Size);
        for (const auto& command : list.CmdBuffer) {
            if (!command.ElemCount) continue;
            if (command.UserCallback || command.GetTexID() != fonts.TexID ||
                command.IdxOffset > UINT(list.IdxBuffer.Size) || command.ElemCount > UINT(list.IdxBuffer.Size) - command.IdxOffset)
                return;
            next->ranges.push_back({static_cast<UINT>(next->vertices.size()), command.ElemCount, command.ClipRect});
            for (UINT index = 0; index < command.ElemCount; ++index) {
                const auto vertex = size_t(list.IdxBuffer[command.IdxOffset + index]) + command.VtxOffset;
                if (vertex >= size_t(list.VtxBuffer.Size)) return;
                const auto& v = list.VtxBuffer[static_cast<int>(vertex)];
                next->vertices.push_back({v.pos.x * (2 / width) - 1, 1 - v.pos.y * (2 / height), v.uv.x, v.uv.y, v.col});
            }
        }
        if (next->ranges.empty()) return;
        unsigned char* pixels{};
        int w{}, h{};
        fonts.GetTexDataAsRGBA32(&pixels, &w, &h);
        if (!pixels || w < 1 || h < 1 || w > 16384 || h > 16384) return;
        const auto used = ReferencedTiles(*next, w, h);
        if (used.empty()) return;
        std::lock_guard lock(mutex);
        if (current != epoch.load(std::memory_order_relaxed) || failed) return;
        if (!latestAtlas || latestAtlas->source != pixels || latestAtlas->texture != fonts.TexID ||
            latestAtlas->width != w || latestAtlas->height != h || !CoversTiles(*latestAtlas, used)) {
            auto compact = PackAtlas(pixels, fonts.TexID, w, h, used);
            if (!compact) {
                Report("Stash early: sampled atlas tiles exceed the upload limit; used the existing overlay.");
                return;
            }
            latestAtlas = std::move(compact);
        }
        next->atlas = latestAtlas;
        next->tick = GetTickCount64();
        next->epoch = current;
        pending = std::move(next);
    } catch (...) { }
}
}  // namespace StashEarly
