#pragma once
#include "GraphicsRuntime.h"
#include <d3d12.h>
#include <d3d11on12.h>
#include <dxgi1_4.h>

namespace scripthookv_ce::graphics {
// The caller owns both COM references. Bind is never called on an unretained
// pointer recovered from game globals. Rendering/device creation have one owner.
// The provider serializes all methods. BeforeResize may run on a resize thread
// under that exclusion; the immediate context is never used concurrently.
class D3D12Renderer final {
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Frame {
        Ptr<ID3D12Resource> buffer;
        Ptr<ID3D12CommandAllocator> allocator;
        Ptr<ID3D11Resource> wrapped;
        Ptr<ID3D11RenderTargetView> target;
        UINT64 submitted{};
    };
    Runtime &runtime_;
    Ptr<IDXGISwapChain3> chain_;
    Ptr<ID3D12Device> device_;
    Ptr<ID3D12CommandQueue> queue_;
    Ptr<ID3D12Fence> fence_;
    Ptr<ID3D12GraphicsCommandList> commands_;
    Ptr<ID3D11Device> interopDevice_;
    Ptr<ID3D11DeviceContext> interopContext_;
    Ptr<ID3D11On12Device> interop_;
    std::array<Frame, 16> frames_{};
    unsigned count_{};
    DWORD owner_{};
    UINT64 sequence_{};
    HANDLE event_{};
    bool ready_{}, failed_{}, submitted_{}, signalLost_{}, frameIssued_{};
    bool Owner() const noexcept;
    bool Buffers();
    bool Wait(UINT64, DWORD) noexcept;
    bool DeviceLost() const noexcept;
    bool Signal(Frame &) noexcept;
    void ReleaseBuffers() noexcept;
    bool Unbind(DWORD, bool);

  public:
    explicit D3D12Renderer(Runtime &runtime) noexcept : runtime_(runtime) {}
    ~D3D12Renderer();
    D3D12Renderer(const D3D12Renderer &) = delete;
    bool Bind(IDXGISwapChain *, ID3D12CommandQueue *);
    static Ptr<ID3D12CommandQueue> SinglePresentQueue(UINT, IUnknown *const *) noexcept;
    bool Render(std::uint32_t now, void *callbackChain, UINT presentFlags);
    // Must complete before forwarding ResizeBuffers/ResizeBuffers1. A failed
    // bounded drain retains every in-flight reference and rejects the resize.
    bool BeforeResize(DWORD timeoutMs = 1000);
    bool AfterResize();
    bool Shutdown(DWORD timeoutMs = 1000);
    bool RetireDevice(DWORD timeoutMs = 1000);
    bool Ready() const noexcept {
        return ready_ && !failed_;
    }
    bool PendingGpuWork() const noexcept {
        return submitted_;
    }
    bool FrameIssued() const noexcept {
        return frameIssued_;
    }
};
} // namespace scripthookv_ce::graphics
