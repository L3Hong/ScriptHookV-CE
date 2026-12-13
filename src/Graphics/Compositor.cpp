#include "Compositor.h"
#include <d3dcompiler.h>
#include <cstring>
#include <cmath>
namespace scripthookv_ce::graphics {
using Microsoft::WRL::ComPtr;
StateScope::StateScope(ID3D11Device *device, ID3D11DeviceContext *context) {
    if (!device || !context || context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)
        return;
    ComPtr<ID3D11Device> actual;
    context->GetDevice(&actual);
    if (actual.Get() != device)
        return;
    ComPtr<ID3D11Device1> extended;
    ComPtr<ID3DDeviceContextState> scratch;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&extended))) ||
        FAILED(context->QueryInterface(IID_PPV_ARGS(&m_context))))
        return;
    const auto level = device->GetFeatureLevel();
    const UINT flags = (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
                           ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED
                           : 0;
    if (FAILED(extended->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr,
                                                  &scratch)))
        return;
    m_context->SwapDeviceContextState(scratch.Get(), &m_previous);
    if (m_previous)
        m_context->ClearState();
}
StateScope::~StateScope() {
    if (m_previous) {
        m_context->ClearState();
        m_context->SwapDeviceContextState(m_previous.Get(), nullptr);
    }
}
StateScope::StateScope(ID3D11DeviceContext1 *context, ID3DDeviceContextState *scratch) : m_context(context) {
    if (!context || !scratch) return;
    context->SwapDeviceContextState(scratch, &m_previous);
    if (m_previous) context->ClearState();
}
namespace {
// Independently written from recovered shader instructions, not copied bytecode.
constexpr char shader[] = R"(
cbuffer Parameters:register(b0){float4 sizeCenter;float4 positionRotationAspect;float4 tint;};
struct Vertex{float4 position:SV_POSITION;float2 uv:TEXCOORD0;};
Vertex VS(uint id:SV_VertexID){
 const float2 uv[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
 Vertex output;output.uv=uv[id];
 float2 local=(uv[id]-sizeCenter.zw)*float2(2,-2)*sizeCenter.xy;
 float sine,cosine;sincos(positionRotationAspect.z*6.28318530718,sine,cosine);
 float2 rotated=float2(local.x*cosine+local.y*sine,-local.x*sine+local.y*cosine);
 output.position=float4(rotated.x+2*positionRotationAspect.x-1,
  rotated.y*positionRotationAspect.w-2*positionRotationAspect.y+1,0,1);return output;
}
Texture2D image:register(t0);SamplerState imageSampler:register(s0);
float4 PS(Vertex input):SV_TARGET{return image.Sample(imageSampler,input.uv)*tint;}
)";
} // namespace
bool Compositor::Initialize(ID3D11Device *device) {
    if (m_device)
        return m_device.Get() == device;
    if (m_initializationFailed) return false;
    m_initializationFailed = true; // retry requires the explicit device-recreation lifecycle
    if (!device || device->GetFeatureLevel() < D3D_FEATURE_LEVEL_10_0)
        return false;
    ComPtr<ID3DBlob> vs, ps, errors;
    if (FAILED(D3DCompile(shader, sizeof(shader) - 1, nullptr, nullptr, nullptr, "VS", "vs_4_0",
                          D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errors)) ||
        FAILED(D3DCompile(shader, sizeof(shader) - 1, nullptr, nullptr, nullptr, "PS", "ps_4_0",
                          D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errors)))
        return false;
    if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_vs)) ||
        FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_ps)))
        return false;
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = 48;
    buffer.Usage = D3D11_USAGE_DYNAMIC;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&buffer, nullptr, &m_constants)))
        return false;
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sampler, &m_sampler)))
        return false;
    D3D11_BLEND_DESC blend{};
    auto &target = blend.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    // Original 0x13e40 descriptor: both alpha factors ZERO, not conventional ONE.
    target.SrcBlendAlpha = target.DestBlendAlpha = D3D11_BLEND_ZERO;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&blend, &m_blend)))
        return false;
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&depth, &m_depth)))
        return false;
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&raster, &m_raster)))
        return false;
    m_device = device;
    m_initializationFailed = false;
    return true;
}
bool Compositor::PrepareIsolation(ID3D11Device *device, ID3D11DeviceContext *context) {
    if (m_contextIdentity == context && m_isolationDevice.Get() == device && m_isolation) return true;
    if (m_isolationFailed) return false;
    m_isolationFailed = true;
    if (!device || !context || context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
    ComPtr<ID3D11Device> actual;
    context->GetDevice(&actual);
    if (actual.Get() != device) return false;
    ComPtr<ID3D11Device1> extended;
    ComPtr<ID3D11DeviceContext1> next;
    ComPtr<ID3DDeviceContextState> scratch;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&extended))) ||
        FAILED(context->QueryInterface(IID_PPV_ARGS(&next)))) return false;
    const auto level = device->GetFeatureLevel();
    const UINT flags = (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
        ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0;
    if (FAILED(extended->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION,
        __uuidof(ID3D11Device), nullptr, &scratch))) return false;
    m_context = std::move(next);
    m_isolation = std::move(scratch);
    m_contextIdentity = context;
    m_isolationDevice = device;
    m_isolationFailed = false;
    return true;
}
bool Compositor::DispatchOnly(ID3D11Device *device, ID3D11DeviceContext *context,
                              bool (*callback)(void *) noexcept, void *argument) {
    if (!PrepareIsolation(device, context)) return false;
    StateScope state(m_context.Get(), m_isolation.Get());
    return state && (!callback || callback(argument));
}
bool Compositor::Render(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11RenderTargetView *target,
                        std::span<const RenderQuad> quads, bool (*callback)(void *) noexcept, void *argument) {
    if (!device || !context || !target || FAILED(device->GetDeviceRemovedReason()))
        return false;
    ComPtr<ID3D11Device> owner;
    target->GetDevice(&owner);
    if (owner.Get() != device)
        return false;
    if (!Initialize(device))
        return false;
    if (!PrepareIsolation(device, context)) return false;
    StateScope state(m_context.Get(), m_isolation.Get());
    if (!state)
        return false;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    target->GetResource(&resource);
    if (FAILED(resource.As(&texture)))
        return false;
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    target->GetDesc(&view);
    if ((view.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D &&
         view.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2DMS) ||
        (view.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D && view.Texture2D.MipSlice != 0) || !desc.Width ||
        !desc.Height)
        return false;
    D3D11_VIEWPORT viewport{0, 0, static_cast<float>(desc.Width), static_cast<float>(desc.Height), 0, 1};
    context->RSSetViewports(1, &viewport);
    context->RSSetState(m_raster.Get());
    context->OMSetRenderTargets(1, &target, nullptr);
    context->OMSetBlendState(m_blend.Get(), nullptr, 0xffffffff);
    context->OMSetDepthStencilState(m_depth.Get(), 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(m_vs.Get(), nullptr, 0);
    context->PSSetShader(m_ps.Get(), nullptr, 0);
    auto *constants = m_constants.Get();
    context->VSSetConstantBuffers(0, 1, &constants);
    context->PSSetConstantBuffers(0, 1, &constants);
    auto *sampler = m_sampler.Get();
    context->PSSetSamplers(0, 1, &sampler);
    for (const auto &quad : quads) {
        if (!quad.view)
            return false;
        ComPtr<ID3D11Device> textureOwner;
        quad.view->GetDevice(&textureOwner);
        if (textureOwner.Get() != device)
            return false;
        for (float value : quad.parameters.values)
            if (!std::isfinite(value))
                return false;
        const auto &p = quad.parameters.values;
        const float data[]{p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11]};
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
            return false;
        std::memcpy(mapped.pData, data, sizeof data);
        context->Unmap(constants, 0);
        auto *image = quad.view.Get();
        context->PSSetShaderResources(0, 1, &image);
        context->Draw(6, 0);
    }
    return (!callback || callback(argument)) && SUCCEEDED(device->GetDeviceRemovedReason());
}
} // namespace scripthookv_ce::graphics
