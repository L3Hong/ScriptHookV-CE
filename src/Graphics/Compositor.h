#pragma once
#include "GraphicsRuntime.h"
#include <d3d11_1.h>
#include <span>
namespace scripthookv_ce::graphics {
struct RenderQuad {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    DrawParameters parameters;
};
// Full D3D11 context-state isolation. Requires immediate D3D11.1 context; no
// partial manual fallback. Does not undo resource writes or asynchronous queries.
class StateScope final {
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> m_context;
    Microsoft::WRL::ComPtr<ID3DDeviceContextState> m_previous;

  public:
    StateScope(ID3D11Device *, ID3D11DeviceContext *);
    StateScope(ID3D11DeviceContext1 *, ID3DDeviceContextState *);
    ~StateScope();
    StateScope(const StateScope &) = delete;
    explicit operator bool() const noexcept {
        return m_previous != nullptr;
    }
};
class Compositor final {
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_ps;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_constants;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_sampler;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_blend;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depth;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_raster;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> m_context;
    Microsoft::WRL::ComPtr<ID3DDeviceContextState> m_isolation;
    ID3D11DeviceContext *m_contextIdentity{}; // retained by m_context
    Microsoft::WRL::ComPtr<ID3D11Device> m_isolationDevice;
    bool m_isolationFailed{};
    bool m_initializationFailed{};
    bool Initialize(ID3D11Device *);
    bool PrepareIsolation(ID3D11Device *, ID3D11DeviceContext *);

  public:
    bool DispatchOnly(ID3D11Device *, ID3D11DeviceContext *, bool (*)(void *) noexcept, void *);
    // Callback executes under the same state boundary even after an empty draw.
    bool Render(ID3D11Device *, ID3D11DeviceContext *, ID3D11RenderTargetView *, std::span<const RenderQuad>,
                bool (*callback)(void *) noexcept = nullptr, void *argument = nullptr);
};
} // namespace scripthookv_ce::graphics
