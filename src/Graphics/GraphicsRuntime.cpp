#include "GraphicsRuntime.h"
#include "Compositor.h"
#include "GraphicsImageLoader.h"
#include "../Engine/MemoryValidation.h"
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
    return memory::IsExecutableImageCode(reinterpret_cast<const void *>(callback), module, false);
}
HMODULE Pin(PresentCallback callback) noexcept {
    HMODULE module{};
    return memory::IsPinnedExecutableImageCode(reinterpret_cast<const void *>(callback), &module, false) ? module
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
    m_commandScratch.reserve(m_textures.size() * 64);
    m_quadScratch.reserve(m_textures.size() * 64);
    m_resourceWork.store(true, std::memory_order_release);
    return static_cast<int>(m_nextId++);
}
bool Runtime::Draw(int id, int index, int level, int duration, const DrawParameters &p, std::uint32_t now) {
    std::lock_guard guard(m_mutex);
    if (!Script() || static_cast<unsigned>(index) >= 64)
        return false;
    auto *t = Find(id);
    if (!t) return false;
    if (t->state != ResourceState::Ready || !t->gpu) {
        // A new explicit request retries failed preparation; idle frames never
        // reopen files or repeatedly initialize failed resources.
        m_resourceWork.store(true, std::memory_order_release);
        return false;
    }
    for (float value : p.values)
        if (!std::isfinite(value))
            return false;
    const auto deadline = now + static_cast<std::uint32_t>(duration);
    t->slots[static_cast<unsigned>(index)] = {level, deadline, p};
    if (deadline > m_drawDeadline.load(std::memory_order_relaxed))
        m_drawDeadline.store(deadline, std::memory_order_release);
    return true;
}
Runtime::FrameWork Runtime::Work(std::uint32_t now) {
    if (m_stopRequested.load(std::memory_order_acquire) || m_stopped.load() ||
        !m_enabled.load() || InsidePresent()) return FrameWork::Blocked;
    if (m_textureGeneration.load(std::memory_order_acquire) == m_preparedGeneration.load(std::memory_order_acquire) &&
        !m_resourceWork.load(std::memory_order_acquire) &&
        now >= m_drawDeadline.load(std::memory_order_acquire))
        return m_callbackRequests.load(std::memory_order_acquire)
            ? FrameWork::CallbacksOnly : FrameWork::Idle;
    std::lock_guard guard(m_mutex);
    if (m_renderOwner && m_renderOwner != GetCurrentThreadId()) return FrameWork::Blocked;
    if (m_resourceWork.load(std::memory_order_acquire) ||
        m_textureGeneration.load(std::memory_order_acquire) != m_preparedGeneration.load(std::memory_order_acquire))
        return FrameWork::Required;
    const auto generation = m_textureGeneration.load(std::memory_order_acquire);
    for (const auto &t : m_textures)
        if (t->generation == generation && t->state == ResourceState::Ready)
            for (const auto &slot : t->slots)
                if (now < slot.deadline) return FrameWork::Required;
    m_drawDeadline.store(0, std::memory_order_release);
    return m_callbackRequests.load(std::memory_order_acquire)
        ? FrameWork::CallbacksOnly : FrameWork::Idle;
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
    const auto preparingGeneration = m_textureGeneration.load(std::memory_order_acquire);
    RetireReloadedTexturesLocked();
    // Explicit requests retry unavailable files/resources during post-Present preparation.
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
    m_preparedGeneration.store(preparingGeneration, std::memory_order_release);
    m_resourceWork.store(false, std::memory_order_release);
    return true;
}
std::vector<Command> Runtime::Commands(std::uint32_t now) {
    std::lock_guard guard(m_mutex);
    return CommandsLocked(now);
}
std::vector<Command> Runtime::CommandsLocked(std::uint32_t now) {
    std::vector<Command> output;
    FillCommandsLocked(now, output);
    return output;
}
void Runtime::FillCommandsLocked(std::uint32_t now, std::vector<Command> &output) {
    output.clear();
    if (m_stopped || !m_renderOwner || m_renderOwner != GetCurrentThreadId() || InsidePresent())
        return;
    const auto generation = m_textureGeneration.load(std::memory_order_acquire);
    for (const auto &t : m_textures)
        if (t->generation == generation && t->state == ResourceState::Ready)
            for (unsigned i = 0; i < 64; ++i)
                if (now < t->slots[i].deadline)
                    output.push_back({t->id, static_cast<int>(i), t->slots[i]});
    std::sort(output.begin(), output.end(), [](const Command &a, const Command &b) {
        if (a.slot.level != b.slot.level) return a.slot.level < b.slot.level;
        return a.texture != b.texture ? a.texture < b.texture : a.index < b.index;
    });
    return;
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
    m_callbackRequests.fetch_add(1, std::memory_order_release);
    auto *head = m_registrations.load(std::memory_order_acquire);
    do {
        node->next = head;
    } while (!m_registrations.compare_exchange_weak(head, node, std::memory_order_acq_rel, std::memory_order_acquire));
    m_hasPendingRegistrations.store(true, std::memory_order_release);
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
    std::erase_if(m_callbacks, [](const Callback &c) {
        return !c.function || (c.registration && c.registration->retired.load(std::memory_order_acquire));
    });
    for (const auto &c : m_callbacks)
        if (c.function == node.function)
            return false;
    // Append in monotonically increasing ticket order so Dispatch needs no sort.
    m_callbacks.push_back(Callback{node.function, ++m_ticket, node.module, &node});
    return true;
}
void Runtime::FlushPending() {
    if (!m_hasPendingRegistrations.exchange(false, std::memory_order_acq_rel))
        return;
    std::vector<Registration *> pending;
    for (auto *node = m_registrations.load(std::memory_order_acquire); node; node = node->next)
        if (!node->processed)
            pending.push_back(node);
    // Publication is LIFO; insertion/ticket assignment is oldest first.
    for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
        auto &node = **it;
        node.accepted = !node.retired.load() && ValidCode(node.function, node.module) && Insert(node);
        node.processed = true;
        if (!node.accepted && !node.retired.exchange(true, std::memory_order_acq_rel))
            m_callbackRequests.fetch_sub(1, std::memory_order_release);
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
        if (c.module == module) {
            if (c.registration && !c.registration->retired.exchange(true, std::memory_order_acq_rel))
                m_callbackRequests.fetch_sub(1, std::memory_order_release);
            c = {};
        }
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
            if (!node->retired.exchange(true, std::memory_order_acq_rel))
                m_callbackRequests.fetch_sub(1, std::memory_order_release);
            found = true;
        }
    return found;
}
void Runtime::EnablePresent(bool enabled) {
    std::lock_guard guard(m_mutex);
    m_enabled = enabled && !m_stopped && !m_stopRequested.load();
}
bool Runtime::ConfigurePresentAdmission(Admission admission) {
    std::lock_guard guard(m_mutex);
    if (!admission.script || m_stopped || m_stopRequested.load())
        return false;
    if (m_presentAdmission.script)
        return m_presentAdmission.script == admission.script && m_presentAdmission.context == admission.context;
    if (m_renderOwner || m_rendering || m_dispatching)
        return false;
    m_presentAdmission = admission;
    return true;
}
bool Runtime::Dispatch(void *swapChain, unsigned flags) {
    if (m_stopRequested.load(std::memory_order_acquire) || !m_enabled.load() ||
        !swapChain || (flags & DXGI_PRESENT_TEST)) return false;
    if (!m_callbackRequests.load(std::memory_order_acquire)) return true;
    std::unique_lock guard(m_mutex);
    FlushPending();
    if (m_stopRequested.load() || !m_enabled || m_stopped || m_dispatching || !swapChain || (flags & DXGI_PRESENT_TEST))
        return false;
    // Reuse persistent scratch buffer (m_callbacks is already maintained in ticket order).
    m_dispatchScratch.clear();
    for (const auto &c : m_callbacks)
        if (c.function && !c.registration->retired.load(std::memory_order_acquire))
            m_dispatchScratch.push_back(c);
    m_dispatching = true;
    ++s_presentDepth;
    bool success = true;
    for (const auto &candidate : m_dispatchScratch)
        if (candidate.function) {
            if (m_presentAdmission.script && !m_presentAdmission.script(m_presentAdmission.context)) {
                success = false;
                break;
            }
            if (m_stopRequested.load())
                break;
            if (candidate.registration->retired.load(std::memory_order_acquire))
                continue;
            const bool codeValid = true; // Registration verified and pinned; retirement is event-driven.
            if (!codeValid ||
                (m_callbackPolicy.moduleActive &&
                 !m_callbackPolicy.moduleActive(m_callbackPolicy.context, candidate.module))) {
                // A still-loading ASI is not authorized, but is not quarantined
                // merely because its DllMain has not returned yet.
                if (!codeValid)
                    RevokeModuleLocked(candidate.module);
                success = false;
                continue;
            }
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
            if (m_stopped || !m_enabled)
                break;
        }
    m_dispatchScratch.clear();
    --s_presentDepth;
    m_dispatching = false;
    m_drained.notify_all();
    return success;
}
bool Runtime::DispatchIsolated(ID3D11Device *device, ID3D11DeviceContext *context, void *chain, unsigned flags) {
    if (!m_callbackRequests.load(std::memory_order_acquire)) return true;
    std::unique_lock guard(m_mutex);
    if (m_rendering || InsidePresent() || m_stopRequested.load() || m_stopped.load() || !m_enabled.load())
        return false;
    if (!m_compositor) m_compositor = std::make_unique<Compositor>();
    auto *compositor = m_compositor.get();
    m_rendering = true;
    struct Args { Runtime *runtime; void *chain; unsigned flags; } args{this, chain, flags};
    guard.unlock();
    bool result{};
    try {
        result = compositor->DispatchOnly(device, context, [](void *raw) noexcept {
            auto &a = *static_cast<Args *>(raw);
            try { return a.runtime->Dispatch(a.chain, a.flags); } catch (...) { return false; }
        }, &args);
    } catch (...) {
        guard.lock(); m_rendering = false; m_drained.notify_all(); throw;
    }
    guard.lock(); m_rendering = false; m_drained.notify_all();
    return result;
}
bool Runtime::ReloadTextures() {
    std::lock_guard guard(m_mutex);
    return ReloadTexturesLocked();
}
void Runtime::RequestScriptReload() noexcept {
    m_resourceWork.store(true, std::memory_order_release);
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
    m_resourceWork.store(false, std::memory_order_release);
    m_drawDeadline.store(0, std::memory_order_release);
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
    m_resourceWork.store(!m_textures.empty(), std::memory_order_release);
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
    m_quadScratch.clear();
    // CommandsLocked is the frame's generation snapshot. A concurrent atomic
    // reload may invalidate public IDs, but cannot invalidate this owned frame.
    FillCommandsLocked(now, m_commandScratch);
    for (const auto &command : m_commandScratch) {
        auto *texture = Find(command.texture, false);
        if (!texture || !texture->view)
            return false;
        m_quadScratch.push_back({texture->view, command.slot.parameters});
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
            device.Get(), context, target, m_quadScratch,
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
