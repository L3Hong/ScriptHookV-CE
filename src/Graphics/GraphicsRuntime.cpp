#include "GraphicsRuntime.h"
#include "Compositor.h"
#include "GraphicsImageLoader.h"
#include <wincodec.h>
#include <dxgi.h>
#include <algorithm>
#include <cmath>
#include <climits>
#include <cstring>
#include <chrono>
namespace scripthookv_ce::graphics {
using Microsoft::WRL::ComPtr;
thread_local unsigned Runtime::s_presentDepth{};
Runtime::Runtime(Admission admission, CallbackPolicy callbacks) noexcept
    : m_admission(admission), m_scriptOwner(GetCurrentThreadId()), m_callbackPolicy(callbacks) {}
Runtime::~Runtime() {
    // The session/hook owns Runtime through rundown. Public calls must already
    // be quiescent before destruction, just as for the original registry.
    auto *node = m_registrations.load();
    while (node) {
        auto *next = node->next;
        delete node;
        node = next;
    }
}
namespace {
bool ValidCode(PresentCallback callback, HMODULE module = nullptr) noexcept {
    if (!callback)
        return false;
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(reinterpret_cast<const void *>(callback), &info, sizeof info) != sizeof info ||
        info.State != MEM_COMMIT || info.Type != MEM_IMAGE || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto p = info.Protect & 0xffu;
    if (p != PAGE_EXECUTE && p != PAGE_EXECUTE_READ && p != PAGE_EXECUTE_READWRITE && p != PAGE_EXECUTE_WRITECOPY)
        return false;
    return !module || info.AllocationBase == module;
}
HMODULE Pin(PresentCallback callback) noexcept {
    if (!ValidCode(callback))
        return nullptr;
    HMODULE module{};
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(callback), &module)
               ? module
               : nullptr;
}
bool InvokeCpp(PresentCallback f, void *chain) noexcept {
    try {
        f(chain);
        return true;
    } catch (...) {
        return false;
    }
}
bool Invoke(PresentCallback f, void *chain) noexcept {
    __try {
        return InvokeCpp(f, chain);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool DecodeImage(std::vector<unsigned char> &encoded, std::vector<unsigned char> &pixels, UINT &width, UINT &height) {
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE)
        return false;
    struct ComScope {
        bool owned;
        ~ComScope() {
            if (owned)
                CoUninitialize();
        }
    } scope{SUCCEEDED(initialized)};
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IWICStream> stream;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(encoded.data(), static_cast<DWORD>(encoded.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) || !width || !height ||
        width > 8192 || height > 8192 || static_cast<std::uint64_t>(width) * height * 4 > 64u * 1024 * 1024 ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                     WICBitmapPaletteTypeCustom)))
        return false;
    pixels.resize(static_cast<std::size_t>(width) * height * 4);
    return SUCCEEDED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data()));
}
} // namespace
bool Runtime::Script() const noexcept {
    return !m_stopRequested.load(std::memory_order_acquire) && !m_stopped && !InsidePresent() &&
           GetCurrentThreadId() == m_scriptOwner && m_admission.script && m_admission.script(m_admission.context);
}
Runtime::Texture *Runtime::Find(int id, bool currentGeneration) noexcept {
    const auto generation = m_textureGeneration.load(std::memory_order_acquire);
    for (auto &t : m_textures)
        if (t->id == id && (!currentGeneration || t->generation == generation))
            return t.get();
    return nullptr;
}
int Runtime::Create(std::string_view filename) {
    std::lock_guard guard(m_mutex);
    if (!Script() || filename.empty() || filename.size() > 32767 || filename.find('\0') != std::string_view::npos ||
        m_nextId > INT_MAX)
        return -1;
    auto texture = std::make_unique<Texture>();
    texture->path = filename;
    texture->id = static_cast<int>(m_nextId);
    texture->generation = m_textureGeneration.load(std::memory_order_acquire);
    m_textures.push_back(std::move(texture));
    return static_cast<int>(m_nextId++);
}
bool Runtime::Draw(int id, int index, int level, int duration, const DrawParameters &p, std::uint32_t now) {
    std::lock_guard guard(m_mutex);
    if (!Script() || static_cast<unsigned>(index) >= 64)
        return false;
    auto *t = Find(id);
    if (!t || t->state != ResourceState::Ready || !t->gpu)
        return false;
    for (float value : p.values)
        if (!std::isfinite(value))
            return false;
    t->slots[static_cast<unsigned>(index)] = {level, now + static_cast<std::uint32_t>(duration), p};
    return true;
}
bool Runtime::Pump(ID3D11Device *device) {
    std::lock_guard guard(m_mutex);
    if (m_stopRequested.load() || m_stopped || InsidePresent() || !device || FAILED(device->GetDeviceRemovedReason()) ||
        (m_renderOwner && m_renderOwner != GetCurrentThreadId()))
        return false;
    if (m_device && m_device.Get() != device)
        return false; // explicit reset required; no stale device resource reuse
    m_renderOwner = GetCurrentThreadId();
    m_device = device;
    RetireReloadedTexturesLocked();
    // Blade retries unavailable files/resources during post-Present preparation.
    // Never fabricate readiness; a later valid file can satisfy the existing ID.
    for (auto &t : m_textures)
        if (t->state != ResourceState::Ready) {
            if (m_stopRequested.load(std::memory_order_acquire))
                return false;
            if (t->generation != m_textureGeneration.load(std::memory_order_acquire))
                continue;
            if (t->encoded.empty() && !image::Snapshot(t->path, t->encoded)) {
                t->state = ResourceState::Failed;
                continue;
            }
            if (image::Upload(device, t->encoded, t->gpu, t->view)) {
                D3D11_TEXTURE2D_DESC desc{};
                t->gpu->GetDesc(&desc);
                t->width = desc.Width;
                t->height = desc.Height;
                t->contentLoaded = true;
                t->state = ResourceState::Ready;
                continue;
            }
            if (image::Native().module) {
                if (!t->contentLoaded)
                    t->encoded.clear();
                t->state = ResourceState::Failed;
                continue; // preserve the available D3DX loader's rejection
            }
            if (t->pixels.empty() && !DecodeImage(t->encoded, t->pixels, t->width, t->height)) {
                if (!t->contentLoaded)
                    t->encoded.clear(); // retry a repaired file, not cached bad bytes
                t->pixels.clear();
                t->state = ResourceState::Failed;
                continue;
            }
            t->contentLoaded = true;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = t->width;
            desc.Height = t->height;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA data{t->pixels.data(), t->width * 4, 0};
            if (FAILED(device->CreateTexture2D(&desc, &data, &t->gpu)) ||
                FAILED(device->CreateShaderResourceView(t->gpu.Get(), nullptr, &t->view))) {
                t->view.Reset();
                t->gpu.Reset();
                t->state = ResourceState::Failed;
                continue;
            }
            t->state = ResourceState::Ready;
        }
    return true;
}
std::vector<Command> Runtime::Commands(std::uint32_t now) {
    std::lock_guard guard(m_mutex);
    return CommandsLocked(now);
}
std::vector<Command> Runtime::CommandsLocked(std::uint32_t now) {
    std::vector<Command> output;
    if (m_stopped || !m_renderOwner || m_renderOwner != GetCurrentThreadId() || InsidePresent())
        return output;
    const auto generation = m_textureGeneration.load(std::memory_order_acquire);
    for (const auto &t : m_textures)
        if (t->generation == generation && t->state == ResourceState::Ready)
            for (unsigned i = 0; i < 64; ++i)
                if (now < t->slots[i].deadline)
                    output.push_back({t->id, static_cast<int>(i), t->slots[i]});
    std::stable_sort(output.begin(), output.end(),
                     [](const Command &a, const Command &b) { return a.slot.level < b.slot.level; });
    return output;
}
ResourceState Runtime::State(int id) {
    std::lock_guard guard(m_mutex);
    auto *t = Find(id);
    return t ? t->state : ResourceState::Failed;
}
bool Runtime::Readback(int id, std::vector<unsigned char> &pixels, unsigned &width, unsigned &height) {
    std::lock_guard guard(m_mutex);
    pixels.clear();
    width = height = 0;
    auto *t = Find(id);
    if (m_stopped || InsidePresent() || m_renderOwner != GetCurrentThreadId() || !t || !t->gpu)
        return false;
    ComPtr<ID3D11DeviceContext> context;
    m_device->GetImmediateContext(&context);
    StateScope isolation(m_device.Get(), context.Get());
    if (!isolation)
        return false;
    D3D11_TEXTURE2D_DESC desc{};
    t->gpu->GetDesc(&desc);
    const auto w = desc.Width, h = desc.Height;
    // This debug helper returns RGBA8, not compressed blocks/native HDR bytes.
    if (desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
        return false;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(m_device->CreateTexture2D(&desc, nullptr, &staging)))
        return false;
    context->CopyResource(staging.Get(), t->gpu.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
        return false;
    try {
        pixels.resize(static_cast<std::size_t>(w) * h * 4);
    } catch (...) {
        context->Unmap(staging.Get(), 0);
        throw;
    }
    for (UINT row = 0; row < h; ++row)
        std::memcpy(pixels.data() + static_cast<std::size_t>(row) * w * 4,
                    static_cast<const unsigned char *>(mapped.pData) + static_cast<std::size_t>(row) * mapped.RowPitch,
                    w * 4);
    context->Unmap(staging.Get(), 0);
    width = w;
    height = h;
    return true;
}
bool Runtime::Register(PresentCallback callback) {
    if (m_stopRequested.load())
        return false;
    const auto module = Pin(callback);
    if (!module)
        return false;
    auto *node = new Registration;
    node->function = callback;
    node->module = module;
    auto *head = m_registrations.load(std::memory_order_acquire);
    do {
        node->next = head;
    } while (!m_registrations.compare_exchange_weak(head, node, std::memory_order_acq_rel, std::memory_order_acquire));
    // Loader callbacks never wait for the resource mutex. A published node is
    // a pending registration until an owner flush; nodes are never recycled.
    std::unique_lock guard(m_mutex, std::try_to_lock);
    if (!guard.owns_lock())
        return !m_stopRequested.load();
    FlushPending();
    return node->accepted;
}
bool Runtime::Insert(Registration &node) {
    if (m_stopRequested.load() || m_stopped || m_ticket == UINT64_MAX || node.retired.load())
        return false;
    for (auto denied : m_quarantined)
        if (denied == node.module)
            return false;
    for (auto &c : m_callbacks)
        if (c.function && c.registration->retired.load())
            c = {};
    for (const auto &c : m_callbacks)
        if (c.function == node.function)
            return false;
    const Callback callback{node.function, m_ticket + 1, node.module, &node};
    for (auto &c : m_callbacks)
        if (!c.function) {
            c = callback;
            ++m_ticket;
            return true;
        }
    m_callbacks.push_back(callback);
    ++m_ticket;
    return true;
}
void Runtime::FlushPending() {
    std::vector<Registration *> pending;
    for (auto *node = m_registrations.load(std::memory_order_acquire); node; node = node->next)
        if (!node->processed)
            pending.push_back(node);
    // Publication is LIFO; insertion/ticket assignment is oldest first.
    for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
        auto &node = **it;
        node.accepted = !node.retired.load() && ValidCode(node.function, node.module) && Insert(node);
        node.processed = true;
    }
}
void Runtime::RevokeModule(HMODULE module) {
    if (!module)
        return;
    std::lock_guard guard(m_mutex);
    RevokeModuleLocked(module);
}
void Runtime::RevokeModuleLocked(HMODULE module) {
    if (!module)
        return;
    for (auto &c : m_callbacks)
        if (c.module == module)
            c = {};
    for (auto denied : m_quarantined)
        if (denied == module)
            return;
    try {
        m_quarantined.push_back(module);
    } catch (...) {
        RequestStop();
    } // never lose quarantine on OOM
}
void Runtime::RejectInactiveModules() {
    std::lock_guard guard(m_mutex);
    FlushPending();
    if (!m_callbackPolicy.moduleActive)
        return;
    for (const auto &c : m_callbacks)
        if (c.function && !m_callbackPolicy.moduleActive(m_callbackPolicy.context, c.module))
            RevokeModuleLocked(c.module);
}
bool Runtime::Unregister(PresentCallback callback) {
    if (!RequestUnregister(callback))
        return false;
    std::unique_lock guard(m_mutex);
    bool removed{};
    for (auto &c : m_callbacks)
        if (c.function == callback && callback) {
            c = {};
            removed = true;
        }
    // Self-unregistration retires this ticket without waiting for itself.
    if (!InsidePresent())
        m_drained.wait(guard, [&] { return m_executing != callback; });
    return removed;
}
bool Runtime::RequestUnregister(PresentCallback callback) noexcept {
    if (!callback)
        return false;
    if (m_stopRequested.load())
        return true;
    bool found{};
    for (auto *node = m_registrations.load(std::memory_order_acquire); node; node = node->next)
        if (node->function == callback) {
            node->retired.store(true, std::memory_order_release);
            found = true;
        }
    return found;
}
void Runtime::EnablePresent(bool enabled) {
    std::lock_guard guard(m_mutex);
    m_enabled = enabled && !m_stopped && !m_stopRequested.load();
}
bool Runtime::Dispatch(void *swapChain, unsigned flags) {
    std::unique_lock guard(m_mutex);
    FlushPending();
    if (m_stopRequested.load() || !m_enabled || m_stopped || m_dispatching || !swapChain || (flags & DXGI_PRESENT_TEST))
        return false;
    auto callbacks = m_callbacks;
    std::sort(callbacks.begin(), callbacks.end(),
              [](const Callback &a, const Callback &b) { return a.ticket < b.ticket; });
    m_dispatching = true;
    ++s_presentDepth;
    bool success = true;
    for (const auto &candidate : callbacks)
        if (candidate.function) {
            if (m_stopRequested.load())
                break;
            if (candidate.registration->retired.load(std::memory_order_acquire))
                continue;
            bool current{};
            for (const auto &c : m_callbacks)
                if (c.function == candidate.function && c.ticket == candidate.ticket) {
                    current = true;
                    break;
                }
            if (current && (!ValidCode(candidate.function, candidate.module) ||
                            (m_callbackPolicy.moduleActive &&
                             !m_callbackPolicy.moduleActive(m_callbackPolicy.context, candidate.module)))) {
                // A still-loading ASI is not authorized, but is not quarantined
                // merely because its DllMain has not returned yet.
                if (!ValidCode(candidate.function, candidate.module))
                    RevokeModuleLocked(candidate.module);
                success = false;
                continue;
            }
            if (current) {
                m_executing = candidate.function;
                guard.unlock(); // neither registry nor resource lock crosses plugin code
                bool ok{};
                try {
                    ok = m_callbackPolicy.invoke
                             ? m_callbackPolicy.invoke(m_callbackPolicy.context, candidate.function, swapChain)
                             : Invoke(candidate.function, swapChain);
                } catch (...) {
                    ok = false;
                }
                guard.lock();
                m_executing = nullptr;
                m_drained.notify_all();
                if (!ok) {
                    RevokeModuleLocked(candidate.module);
                    success = false;
                    guard.unlock();
                    if (m_callbackPolicy.fault)
                        m_callbackPolicy.fault(m_callbackPolicy.context, candidate.module);
                    guard.lock();
                }
            }
            if (m_stopped || !m_enabled)
                break;
        }
    --s_presentDepth;
    m_dispatching = false;
    m_drained.notify_all();
    return success;
}
bool Runtime::ReloadTextures() {
    std::lock_guard guard(m_mutex);
    return ReloadTexturesLocked();
}
void Runtime::RequestScriptReload() noexcept {
    if (m_textureGeneration.fetch_add(1, std::memory_order_acq_rel) == UINT64_MAX)
        RequestStop();
}
void Runtime::RetireReloadedTexturesLocked() {
    const auto generation = m_textureGeneration.load(std::memory_order_acquire);
    std::erase_if(m_textures, [&](const auto &texture) { return texture->generation != generation; });
}
bool Runtime::ReloadTexturesLocked() {
    if (!ReleaseDeviceResourcesLocked())
        return false;
    m_textures.clear();
    return true;
}
bool Runtime::ReleaseDeviceResources() {
    std::lock_guard guard(m_mutex);
    return ReleaseDeviceResourcesLocked();
}
bool Runtime::ReleaseDeviceResourcesLocked() {
    if (m_rendering || InsidePresent() || (m_renderOwner && m_renderOwner != GetCurrentThreadId()))
        return false;
    for (auto &t : m_textures) {
        t->view.Reset();
        t->gpu.Reset();
        t->state = ResourceState::Pending;
    }
    m_compositor.reset();
    m_device.Reset();
    m_renderOwner = 0;
    return true;
}
bool Runtime::Render(ID3D11DeviceContext *context, ID3D11RenderTargetView *target, std::uint32_t now, void *chain,
                     unsigned flags) {
    std::unique_lock guard(m_mutex);
    if (m_rendering || m_stopRequested.load() || m_stopped || !m_enabled || InsidePresent() || !m_device ||
        !m_renderOwner || m_renderOwner != GetCurrentThreadId() || (flags & DXGI_PRESENT_TEST))
        return false;
    RetireReloadedTexturesLocked(); // owner only, before taking any draw snapshot
    std::vector<RenderQuad> quads;
    // CommandsLocked is the frame's generation snapshot. A concurrent atomic
    // reload may invalidate public IDs, but cannot invalidate this owned frame.
    for (const auto &command : CommandsLocked(now)) {
        auto *texture = Find(command.texture, false);
        if (!texture || !texture->view)
            return false;
        quads.push_back({texture->view, command.slot.parameters});
    }
    if (!m_compositor)
        m_compositor = std::make_unique<Compositor>();
    auto device = m_device;
    auto *compositor = m_compositor.get();
    m_rendering = true;
    struct DispatchArgs {
        Runtime *runtime;
        void *chain;
        unsigned flags;
    } args{this, chain, flags};
    guard.unlock();
    bool rendered{};
    try {
        rendered = compositor->Render(
            device.Get(), context, target, quads,
            [](void *argument) noexcept {
                auto &dispatch = *static_cast<DispatchArgs *>(argument);
                try {
                    return dispatch.runtime->Dispatch(dispatch.chain, dispatch.flags);
                } catch (...) {
                    return false;
                }
            },
            &args);
    } catch (...) {
        guard.lock();
        m_rendering = false;
        m_drained.notify_all();
        throw;
    }
    guard.lock();
    m_rendering = false;
    m_drained.notify_all();
    return rendered;
}
bool Runtime::Shutdown(DWORD timeoutMs) {
    RequestStop();
    std::unique_lock guard(m_mutex);
    if (InsidePresent() || (m_renderOwner && m_renderOwner != GetCurrentThreadId()))
        return false;
    if (!m_drained.wait_for(guard, std::chrono::milliseconds(timeoutMs),
                            [&] { return !m_dispatching && !m_rendering; }))
        return false;
    m_stopped = true;
    m_enabled = false;
    m_callbacks = {};
    return ReloadTexturesLocked();
}
bool Runtime::BindScriptOwner() {
    std::lock_guard guard(m_mutex);
    if (m_stopped || m_stopRequested.load() || InsidePresent() || !m_admission.script ||
        !m_admission.script(m_admission.context))
        return false;
    if (m_nextId && m_scriptOwner != GetCurrentThreadId())
        return false;
    m_scriptOwner = GetCurrentThreadId();
    return true;
}
} // namespace scripthookv_ce::graphics
