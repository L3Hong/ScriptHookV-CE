#include "Graphics/D3D12Renderer.h"
#include <dxgi1_4.h>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace scripthookv_ce::graphics;
using Microsoft::WRL::ComPtr;
namespace {
void Check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
void Hr(HRESULT value, const char *message) {
    if (FAILED(value)) {
        std::cerr << message << " HRESULT=0x" << std::hex << static_cast<unsigned>(value) << '\n';
        throw std::runtime_error(message);
    }
}
unsigned callbacks{};
void *expectedChain{};
Runtime *runtime{};
void Callback(void *chain) {
    Check(chain == expectedChain, "Callback received the wrong chain");
    ++callbacks;
    Check(runtime->RequestUnregister(Callback), "Callback could not retire itself");
}
bool AdmitScript(void *) noexcept {
    return true;
}
void FaultCallback(void *) {
    throw std::runtime_error("contained callback failure");
}
unsigned blockedCallbacks{};
void BlockedCallback(void *) {
    ++blockedCallbacks;
}
ID3D11DeviceContext *isolationContext{};
void StateChangingCallback(void *) {
    isolationContext->OMSetBlendState(nullptr, nullptr, 0xffffffff);
}
void TestCallbackIsolation() {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    Hr(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                        &device, nullptr, &context), "Create isolation WARP device");
    D3D11_BLEND_DESC desc{};
    auto &target = desc.RenderTarget[0];
    target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_ZERO;
    target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D11BlendState> original, restored;
    Hr(device->CreateBlendState(&desc, &original), "Create caller blend state");
    context->OMSetBlendState(original.Get(), nullptr, 0xffffffff);
    isolationContext = context.Get();
    Runtime isolated({AdmitScript, nullptr});
    isolated.EnablePresent(true);
    Check(isolated.Register(StateChangingCallback), "Register state-changing callback");
    int token{};
    Check(isolated.DispatchIsolated(device.Get(), context.Get(), &token, 0), "Dispatch isolated callback");
    context->OMGetBlendState(&restored, nullptr, nullptr);
    Check(restored.Get() == original.Get(), "Callback-only dispatch leaked another ASI's context state");
    Check(isolated.Shutdown(), "Shutdown callback-isolation fixture");
    isolationContext = nullptr;
}
struct Window {
    HWND value{};
    Window() {
        WNDCLASSW cls{};
        cls.lpfnWndProc = DefWindowProcW;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"ScriptHookVCEGraphicsTest";
        Check(RegisterClassW(&cls) != 0, "RegisterClass failed");
        value = CreateWindowW(cls.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr,
                              cls.hInstance, nullptr);
        Check(value != nullptr, "Create hidden test window failed");
    }
    ~Window() {
        DestroyWindow(value);
        UnregisterClassW(L"ScriptHookVCEGraphicsTest", GetModuleHandleW(nullptr));
    }
};
void ReadRed(ID3D12Device *device, ID3D12CommandQueue *queue, IDXGISwapChain3 *chain) {
    ComPtr<ID3D12Resource> buffer, readback;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    Hr(chain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer)), "GetBuffer");
    auto desc = buffer->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 size{};
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &size);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC target{};
    target.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    target.Width = size;
    target.Height = 1;
    target.DepthOrArraySize = 1;
    target.MipLevels = 1;
    target.SampleDesc.Count = 1;
    target.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Hr(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &target, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                       IID_PPV_ARGS(&readback)),
       "Create readback");
    Hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "Readback allocator");
    Hr(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&commands)),
       "Readback commands");
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {buffer.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT,
                          D3D12_RESOURCE_STATE_COPY_SOURCE};
    commands->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = buffer.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource = readback.Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint = footprint;
    commands->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    commands->ResourceBarrier(1, &barrier);
    Hr(commands->Close(), "Close readback commands");
    ID3D12CommandList *lists[]{commands.Get()};
    queue->ExecuteCommandLists(1, lists);
    ComPtr<ID3D12Fence> fence;
    Hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Readback fence");
    auto event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Check(event != nullptr, "Readback event");
    Hr(queue->Signal(fence.Get(), 1), "Readback signal");
    Hr(fence->SetEventOnCompletion(1, event), "Readback completion");
    const auto waited = WaitForSingleObject(event, 10000);
    CloseHandle(event);
    Check(waited == WAIT_OBJECT_0, "Readback GPU timeout");
    void *mapped{};
    D3D12_RANGE range{0, static_cast<SIZE_T>(size)};
    Hr(readback->Map(0, &range, &mapped), "Map readback");
    const auto *pixel = static_cast<unsigned char *>(mapped) + footprint.Offset +
                        (desc.Height / 2) * footprint.Footprint.RowPitch + (desc.Width / 2) * 4;
    const bool red = pixel[0] > 200 && pixel[1] < 20 && pixel[2] < 20;
    if (!red)
        std::cerr << "Readback pixel=" << unsigned(pixel[0]) << ',' << unsigned(pixel[1]) << ',' << unsigned(pixel[2])
                  << '\n';
    D3D12_RANGE written{};
    readback->Unmap(0, &written);
    Check(red, "D3D12 texture did not render red");
}
} // namespace
int main() {
    try {
        TestCallbackIsolation();
        Window window;
        ComPtr<IDXGIFactory4> factory;
        ComPtr<IDXGIAdapter> warp;
        ComPtr<ID3D12Device> device;
        Hr(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
        Hr(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)), "WARP adapter");
        Hr(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "WARP D3D12 device");
        D3D12_COMMAND_QUEUE_DESC queueDesc{};
        queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        ComPtr<ID3D12CommandQueue> queue;
        Hr(device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue)), "Create queue");
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = 64;
        desc.Height = 64;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGISwapChain1> chain1;
        ComPtr<IDXGISwapChain3> chain;
        Hr(factory->CreateSwapChainForHwnd(queue.Get(), window.value, &desc, nullptr, nullptr, &chain1),
           "Create swapchain");
        Hr(chain1.As(&chain), "Query swapchain3");
        Runtime backend({AdmitScript, nullptr});
        bool presentAllowed = true;
        Check(backend.ConfigurePresentAdmission(
                  {[](void *raw) noexcept { return *static_cast<bool *>(raw); }, &presentAllowed}),
              "Configure fresh presentation admission");
        runtime = &backend;
        D3D12Renderer renderer(backend);
        Check(!renderer.Bind(nullptr, queue.Get()), "Null chain accepted");
        D3D12_COMMAND_QUEUE_DESC computeDesc{};
        computeDesc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
        ComPtr<ID3D12CommandQueue> compute;
        Hr(device->CreateCommandQueue(&computeDesc, IID_PPV_ARGS(&compute)), "Compute queue");
        Check(!renderer.Bind(chain.Get(), compute.Get()), "Compute queue accepted for presentation");
        Check(renderer.Bind(chain.Get(), queue.Get()), "D3D12 renderer bind failed");
        bool foreign = true;
        std::thread thread([&] { foreign = renderer.Render(GetTickCount(), chain.Get(), 0); });
        thread.join();
        Check(!foreign, "Foreign thread rendered");
        auto filename = std::filesystem::temp_directory_path() /
                        ("scripthookv-ce-texture-" + std::to_string(GetCurrentProcessId()) + ".bmp");
        struct File {
            std::filesystem::path path;
            ~File() {
                std::error_code ec;
                std::filesystem::remove(path, ec);
            }
        } cleanup{filename};
        BITMAPFILEHEADER header{};
        header.bfType = 0x4d42;
        header.bfSize = 70;
        header.bfOffBits = 54;
        BITMAPINFOHEADER bitmap{};
        bitmap.biSize = 40;
        bitmap.biWidth = 2;
        bitmap.biHeight = 2;
        bitmap.biPlanes = 1;
        bitmap.biBitCount = 24;
        bitmap.biSizeImage = 16;
        const unsigned char pixels[]{0, 0, 255, 0, 0, 255, 0, 0, 0, 0, 255, 0, 0, 255, 0, 0};
        {
            std::ofstream file(filename, std::ios::binary);
            file.write(reinterpret_cast<const char *>(&header), sizeof header);
            file.write(reinterpret_cast<const char *>(&bitmap), sizeof bitmap);
            file.write(reinterpret_cast<const char *>(pixels), sizeof pixels);
        }
        Check(renderer.Render(GetTickCount(), chain.Get(), 0) && !renderer.FrameIssued() && !renderer.PendingGpuWork(),
              "Idle renderer submitted GPU work");
        expectedChain = chain.Get();
        Check(backend.Register(BlockedCallback), "Register callback-only work");
        Check(renderer.Render(GetTickCount(), chain.Get(), 0) && !renderer.FrameIssued() &&
              !renderer.PendingGpuWork() && blockedCallbacks == 1,
              "RC5 callback-only dispatch submitted GPU commands or skipped callback");
        Check(backend.RequestUnregister(BlockedCallback), "Retire callback-only work");
        blockedCallbacks = 0;
        Check(backend.BindScriptOwner(), "Script texture admission");
        const auto texture = backend.Create(filename.string());
        Check(texture >= 0, "Create texture failed");
        expectedChain = chain.Get();
        Check(backend.Register(Callback), "Register callback failed");
        Check(!renderer.Render(GetTickCount(), chain.Get(), DXGI_PRESENT_TEST), "TEST present rendered");
        Check(!renderer.FrameIssued(), "TEST present submitted GPU commands");
        Check(renderer.Render(GetTickCount(), chain.Get(), 0), "First D3D12 frame failed");
        Check(callbacks == 1 && backend.State(texture) == ResourceState::Ready, "Callback or texture upload failed");
        const DrawParameters full{{1, 1, 0.5f, 0.5f, 0.5f, 0.5f, 0, 1, 1, 1, 1, 1}};
        const auto drawStart = GetTickCount();
        Check(backend.Draw(texture, 0, 0, 10000, full, drawStart), "Queue texture draw failed");
        Check(renderer.Render(drawStart, chain.Get(), 0), "Texture frame failed");
        ReadRed(device.Get(), queue.Get(), chain.Get());
        Check(callbacks == 1, "Retired callback executed again");
        // Verify texture lifetime expiration returns renderer to true idle (zero GPU submission).
        Check(renderer.Render(drawStart + 10500, chain.Get(), 0) && !renderer.FrameIssued(),
              "Expired texture draw still submitted GPU work on idle frame");
        // Re-queue active texture for resize and readback checks below.
        Check(backend.Draw(texture, 0, 0, 10000, full, drawStart + 10500), "Re-queue texture draw failed");
        Check(renderer.Render(drawStart + 10500, chain.Get(), 0), "Re-queued texture frame failed");
        ReadRed(device.Get(), queue.Get(), chain.Get());
        Check(renderer.BeforeResize(), "Before resize failed");
        Hr(chain->ResizeBuffers(3, 80, 80, DXGI_FORMAT_R8G8B8A8_UNORM, 0), "ResizeBuffers retained a backbuffer");
        Check(renderer.AfterResize() && renderer.Render(GetTickCount(), chain.Get(), 0), "Resize rebind failed");
        ReadRed(device.Get(), queue.Get(), chain.Get());
        bool resized{};
        std::thread resizeThread([&] {
            resized =
                renderer.BeforeResize() && SUCCEEDED(chain->ResizeBuffers(2, 64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, 0));
        });
        resizeThread.join();
        Check(resized && renderer.AfterResize() && renderer.Render(GetTickCount(), chain.Get(), 0),
              "Resize-thread drain/owner rebuild failed");
        ReadRed(device.Get(), queue.Get(), chain.Get());
        ComPtr<ID3D12CommandQueue> replacementQueue;
        Hr(device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&replacementQueue)),
           "Create replacement presentation queue");
        IUnknown *differentQueues[]{queue.Get(), replacementQueue.Get()};
        Check(!D3D12Renderer::SinglePresentQueue(2, differentQueues),
              "Mixed presentation queues were treated as one queue");
        IUnknown *replacementQueues[]{replacementQueue.Get(), replacementQueue.Get()};
        auto retainedQueue = D3D12Renderer::SinglePresentQueue(2, replacementQueues);
        Check(retainedQueue.Get() == replacementQueue.Get(), "Documented replacement queue was not retained");
        Check(renderer.RetireDevice(), "Retire before ResizeBuffers1 failed");
        const UINT nodeMasks[]{1, 1};
        Hr(chain->ResizeBuffers1(2, 64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, 0, nodeMasks, replacementQueues),
           "ResizeBuffers1 queue replacement");
        queue = std::move(replacementQueue);
        Check(renderer.Bind(chain.Get(), queue.Get()) && renderer.Render(GetTickCount(), chain.Get(), 0),
              "Replacement presentation queue bind failed");
        ReadRed(device.Get(), queue.Get(), chain.Get());
        Check(backend.Register(BlockedCallback), "Register gated callback");
        presentAllowed = false;
        Check(!renderer.Render(GetTickCount(), chain.Get(), 0) && blockedCallbacks == 0,
              "Closed presentation admission invoked plugin");
        presentAllowed = true;
        Check(backend.RequestUnregister(BlockedCallback), "Retire gated callback");
        Check(backend.Register(FaultCallback), "Register fault callback");
        Check(!renderer.Render(GetTickCount(), chain.Get(), 0), "Callback fault escaped graphics fault policy");
        Check(renderer.FrameIssued(), "Callback fault lost the submitted-frame marker");
        Check(renderer.BeforeResize() && renderer.AfterResize(),
              "Callback fault retained an acquired wrapped resource");
        ComPtr<ID3D12Fence> hold;
        Hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&hold)), "Create delayed GPU fence");
        struct Unblock {
            ID3D12Fence *fence;
            ~Unblock() {
                fence->Signal(1);
            }
        } unblock{hold.Get()};
        Hr(queue->Wait(hold.Get(), 1), "Queue delayed GPU work");
        Check(renderer.Render(GetTickCount(), chain.Get(), 0), "Delayed frame submission failed");
        Check(!renderer.BeforeResize(1) && renderer.PendingGpuWork(), "Resize discarded in-flight GPU resources");
        Hr(hold->Signal(1), "Release delayed GPU work");
        Check(renderer.BeforeResize(10000) && renderer.AfterResize(), "Delayed GPU rundown did not recover");
        Check(renderer.RetireDevice(), "Device retirement failed");
        Check(renderer.Bind(chain.Get(), queue.Get()) && renderer.Render(GetTickCount(), chain.Get(), 0),
              "Device recreation failed");
        Check(backend.State(texture) == ResourceState::Ready, "Device recreation lost texture ID");
        Check(renderer.Shutdown(), "Owner GPU/callback shutdown failed");
        Check(!renderer.Render(GetTickCount(), chain.Get(), 0), "Stopped renderer rendered");
        std::cout
            << "D3D12 WARP: texture readback, callback retirement, resize, device recreation and shutdown passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
