#include "D3D12Renderer.h"
#include <limits>

namespace scripthookv_ce::graphics {
namespace {
bool SameDevice(ID3D12Device *a, ID3D12Device *b) noexcept {
    Microsoft::WRL::ComPtr<IUnknown> x, y;
    return a && b && SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&x))) && SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&y))) &&
           x.Get() == y.Get();
}
} // namespace
bool D3D12Renderer::Owner() const noexcept {
    return owner_ && owner_ == GetCurrentThreadId();
}
D3D12Renderer::Ptr<ID3D12CommandQueue> D3D12Renderer::SinglePresentQueue(UINT count, IUnknown *const *queues) noexcept {
    Ptr<ID3D12CommandQueue> selected;
    Ptr<IUnknown> identity;
    if (!queues || count < 2 || count > 16)
        return {};
    for (UINT i = 0; i < count; ++i) {
        Ptr<ID3D12CommandQueue> queue;
        Ptr<IUnknown> candidate;
        if (!queues[i] || FAILED(queues[i]->QueryInterface(IID_PPV_ARGS(&queue))) ||
            queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT || FAILED(queue.As(&candidate)))
            return {};
        if (!selected) {
            selected = std::move(queue);
            identity = std::move(candidate);
        } else if (identity.Get() != candidate.Get())
            return {};
    }
    return selected;
}
bool D3D12Renderer::DeviceLost() const noexcept {
    return device_ && FAILED(device_->GetDeviceRemovedReason());
}
D3D12Renderer::~D3D12Renderer() {
    // Keep in-flight GPU references alive if the owner could not finish rundown.
    // Production retries Shutdown on its render owner instead of destroying it.
    if (submitted_ && (!Owner() || !BeforeResize(100))) {
        for (auto &f : frames_) {
            f.buffer.Detach();
            f.allocator.Detach();
            f.wrapped.Detach();
            f.target.Detach();
        }
        chain_.Detach();
        device_.Detach();
        queue_.Detach();
        fence_.Detach();
        commands_.Detach();
        interop_.Detach();
        interopContext_.Detach();
        interopDevice_.Detach();
        event_ = nullptr;
    }
    if (event_)
        CloseHandle(event_);
}
bool D3D12Renderer::Wait(UINT64 value, DWORD timeout) noexcept {
    if (!value)
        return true;
    if (!fence_ || !event_)
        return false;
    const auto completed = fence_->GetCompletedValue();
    if (completed == UINT64_MAX)
        return DeviceLost();
    if (completed >= value)
        return true;
    if (FAILED(fence_->SetEventOnCompletion(value, event_)))
        return DeviceLost();
    const auto started = GetTickCount64();
    for (;;) {
        const auto now = fence_->GetCompletedValue();
        if (now == UINT64_MAX)
            return DeviceLost();
        if (now >= value)
            return true;
        const auto elapsed = GetTickCount64() - started;
        if (elapsed >= timeout || WaitForSingleObject(event_, static_cast<DWORD>(timeout - elapsed)) != WAIT_OBJECT_0)
            return DeviceLost();
        // A previously timed-out completion can signal this same auto-reset
        // event. Only the fence value authorizes release or allocator reuse.
    }
}
bool D3D12Renderer::Buffers() {
    if (!Owner() || !chain_ || !interop_ || commands_ || count_)
        return false;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    if (FAILED(chain_->GetDesc1(&desc)) || desc.BufferCount < 2 || desc.BufferCount > frames_.size() ||
        desc.SampleDesc.Count != 1 ||
        (desc.SwapEffect != DXGI_SWAP_EFFECT_FLIP_DISCARD && desc.SwapEffect != DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL))
        return false;
    for (unsigned i = 0; i < desc.BufferCount; ++i) {
        auto &frame = frames_[i];
        if (FAILED(chain_->GetBuffer(i, IID_PPV_ARGS(&frame.buffer))) ||
            FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocator)))) {
            ReleaseBuffers();
            return false;
        }
        const auto resource = frame.buffer->GetDesc();
        if (resource.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || resource.SampleDesc.Count != 1 ||
            !(resource.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) {
            ReleaseBuffers();
            return false;
        }
        D3D11_RESOURCE_FLAGS flags{};
        flags.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(interop_->CreateWrappedResource(frame.buffer.Get(), &flags, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                   D3D12_RESOURCE_STATE_PRESENT, IID_PPV_ARGS(&frame.wrapped))) ||
            FAILED(interopDevice_->CreateRenderTargetView(frame.wrapped.Get(), nullptr, &frame.target))) {
            ReleaseBuffers();
            return false;
        }
    }
    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frames_[0].allocator.Get(), nullptr,
                                          IID_PPV_ARGS(&commands_))) ||
        FAILED(commands_->Close())) {
        ReleaseBuffers();
        return false;
    }
    count_ = desc.BufferCount;
    ready_ = true;
    return true;
}
bool D3D12Renderer::Bind(IDXGISwapChain *chain, ID3D12CommandQueue *queue) {
    if (!chain || !queue || owner_ || chain_ || failed_)
        return false;
    const auto desc = queue->GetDesc();
    Ptr<IDXGISwapChain3> selected;
    Ptr<ID3D12Device> fromChain, fromQueue;
    if (desc.Type != D3D12_COMMAND_LIST_TYPE_DIRECT || desc.NodeMask > 1 ||
        FAILED(chain->QueryInterface(IID_PPV_ARGS(&selected))) || FAILED(chain->GetDevice(IID_PPV_ARGS(&fromChain))) ||
        FAILED(queue->GetDevice(IID_PPV_ARGS(&fromQueue))) || !SameDevice(fromChain.Get(), fromQueue.Get()) ||
        fromChain->GetNodeCount() != 1)
        return false;
    owner_ = GetCurrentThreadId();
    chain_ = std::move(selected);
    device_ = std::move(fromChain);
    queue_ = queue;
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    IUnknown *queues[]{queue_.Get()};
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0};
    if (!event_ || FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_))) ||
        FAILED(D3D11On12CreateDevice(device_.Get(), D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 1, queues, 1, 0,
                                     &interopDevice_, &interopContext_, nullptr)) ||
        FAILED(interopDevice_.As(&interop_)) || !Buffers()) {
        failed_ = true;
        return false;
    }
    runtime_.EnablePresent(true);
    return true;
}
bool D3D12Renderer::Signal(Frame &frame) noexcept {
    if (sequence_ == UINT64_MAX || FAILED(queue_->Signal(fence_.Get(), sequence_ + 1))) {
        signalLost_ = failed_ = true;
        return false;
    }
    frame.submitted = ++sequence_;
    return true;
}
bool D3D12Renderer::Render(std::uint32_t now, void *callbackChain, UINT flags) {
    if (!Owner())
        return false;
    frameIssued_ = false;
    if (!Ready() || !callbackChain || (flags & DXGI_PRESENT_TEST))
        return false;
    const auto work = runtime_.Work(now);
    if (work == Runtime::FrameWork::Blocked)
        return false;
    if (work == Runtime::FrameWork::Idle)
        return true; // retain prior in-flight ownership; no waits, submit or fence
    if (work == Runtime::FrameWork::CallbacksOnly)
        return runtime_.DispatchIsolated(interopDevice_.Get(), interopContext_.Get(), callbackChain, flags);
        // Preserve context isolation without barriers, wait, acquire/release, flush or fence.
    if (DeviceLost()) return false;
    const auto index = chain_->GetCurrentBackBufferIndex();
    if (index >= count_) {
        failed_ = true;
        return false;
    }
    auto &frame = frames_[index];
    if (!Wait(frame.submitted, 100))
        return false;
    if (runtime_.ResourcesRequested() && !runtime_.Pump(interopDevice_.Get()))
        return false;
    if (DeviceLost() || FAILED(frame.allocator->Reset()) || FAILED(commands_->Reset(frame.allocator.Get(), nullptr))) {
        failed_ = true;
        return false;
    }
    // Present owns a buffer in PRESENT state. Establish the precise wrapped
    // input state ourselves; ReleaseWrappedResources restores PRESENT.
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {frame.buffer.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT,
                          D3D12_RESOURCE_STATE_RENDER_TARGET};
    commands_->ResourceBarrier(1, &barrier);
    if (FAILED(commands_->Close())) {
        failed_ = true;
        return false;
    }
    ID3D12CommandList *lists[]{commands_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    frameIssued_ = true;
    submitted_ = true;
    ID3D11Resource *wrapped[]{frame.wrapped.Get()};
    interop_->AcquireWrappedResources(wrapped, 1);
    bool rendered{};
    try {
        rendered = runtime_.Render(interopContext_.Get(), frame.target.Get(), now, callbackChain, flags);
    } catch (...) {
        interop_->ReleaseWrappedResources(wrapped, 1);
        interopContext_->Flush();
        Signal(frame);
        failed_ = true;
        throw;
    }
    interop_->ReleaseWrappedResources(wrapped, 1);
    interopContext_->Flush();
    if (!Signal(frame))
        return false;
    return rendered;
}
void D3D12Renderer::ReleaseBuffers() noexcept {
    commands_.Reset();
    for (auto &frame : frames_)
        frame = {};
    count_ = 0;
    ready_ = false;
}
bool D3D12Renderer::BeforeResize(DWORD timeout) {
    if (!owner_)
        return false;
    ready_ = false;
    if (interopContext_) {
        interopContext_->ClearState();
        interopContext_->Flush();
    }
    if (submitted_ && !DeviceLost()) {
        // Signal even after a prior Signal failure. Until this succeeds and
        // completes, allocator/backbuffer references remain owned and intact.
        if (sequence_ == UINT64_MAX || FAILED(queue_->Signal(fence_.Get(), sequence_ + 1)))
            return false;
        ++sequence_;
        if (!Wait(sequence_, timeout))
            return false;
    }
    submitted_ = signalLost_ = false;
    ReleaseBuffers();
    // 11On12 defers resource destruction. Flush after releasing the wrappers
    // so ResizeBuffers sees no retained backbuffer references.
    if (interopContext_)
        interopContext_->Flush();
    return true;
}
bool D3D12Renderer::AfterResize() {
    if (!Owner() || failed_ || DeviceLost())
        return false;
    return Buffers();
}
bool D3D12Renderer::Shutdown(DWORD timeout) {
    return Unbind(timeout, true);
}
bool D3D12Renderer::RetireDevice(DWORD timeout) {
    return Unbind(timeout, false);
}
bool D3D12Renderer::Unbind(DWORD timeout, bool stop) {
    if (!owner_)
        return true;
    if (!Owner())
        return false;
    if (stop)
        runtime_.RequestStop();
    runtime_.EnablePresent(false);
    if (!BeforeResize(timeout) || !(stop ? runtime_.Shutdown(timeout) : runtime_.ReleaseDeviceResources()))
        return false;
    interop_.Reset();
    interopContext_.Reset();
    interopDevice_.Reset();
    fence_.Reset();
    queue_.Reset();
    device_.Reset();
    chain_.Reset();
    if (event_) {
        CloseHandle(event_);
        event_ = nullptr;
    }
    owner_ = 0;
    sequence_ = 0;
    failed_ = stop;
    return true;
}
} // namespace scripthookv_ce::graphics
