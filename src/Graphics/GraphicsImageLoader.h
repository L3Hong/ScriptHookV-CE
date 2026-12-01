#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include "Compositor.h"
namespace scripthookv_ce::graphics::image {
// Same legacy D3DX11 loader family recovered in Blade. Load only preinstalled
// System32 libraries, retain their reference, and never download/install one.
struct D3dx {
    struct Info {
        UINT width, height, depth, arraySize, mips, misc;
        DXGI_FORMAT format;
        D3D11_RESOURCE_DIMENSION dimension;
        UINT fileFormat;
    };
    static_assert(sizeof(Info) == 36);
    using Inspect = HRESULT(WINAPI *)(const void *, SIZE_T, void *, Info *, HRESULT *);
    using Create = HRESULT(WINAPI *)(ID3D11Device *, const void *, SIZE_T, void *, void *, ID3D11ShaderResourceView **,
                                     HRESULT *);
    HMODULE module{};
    Inspect inspect{};
    Create create{};
    D3dx() {
        for (int version = 46; version >= 41; --version) {
            wchar_t name[32]{};
            swprintf_s(name, L"d3dx11_%d.dll", version);
            const auto candidate = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!candidate)
                continue;
            auto i = reinterpret_cast<Inspect>(GetProcAddress(candidate, "D3DX11GetImageInfoFromMemory"));
            auto c = reinterpret_cast<Create>(GetProcAddress(candidate, "D3DX11CreateShaderResourceViewFromMemory"));
            if (i && c) {
                module = candidate;
                inspect = i;
                create = c;
                break;
            }
            FreeLibrary(candidate);
        }
    }
};
inline const D3dx &Native() {
    static const D3dx loader;
    return loader;
}
inline bool Snapshot(const std::string &path, std::vector<unsigned char> &data) {
    const int length = MultiByteToWideChar(CP_ACP, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
    if (length <= 0)
        return false;
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_ACP, 0, path.data(), static_cast<int>(path.size()), wide.data(), length) != length)
        return false;
    const HANDLE file = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    struct Close {
        HANDLE file;
        ~Close() {
            CloseHandle(file);
        }
    } close{file};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 128ll * 1024 * 1024)
        return false;
    data.resize(static_cast<std::size_t>(size.QuadPart));
    DWORD read{};
    if (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) || read != data.size()) {
        data.clear();
        return false;
    }
    return true;
}
inline bool Upload(ID3D11Device *device, const std::vector<unsigned char> &data,
                   Microsoft::WRL::ComPtr<ID3D11Texture2D> &texture,
                   Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> &view, const D3dx &loader = Native()) {
    if (!loader.module || data.empty())
        return false;
    D3dx::Info info{};
    if (FAILED(loader.inspect(data.data(), data.size(), nullptr, &info, nullptr)) ||
        info.dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D || info.arraySize != 1 || info.depth > 1 || !info.width ||
        !info.height || info.width > 8192 || info.height > 8192 ||
        static_cast<UINT64>(info.width) * info.height * 4 > 64u * 1024 * 1024)
        return false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> candidate;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    StateScope isolation(device, context.Get());
    if (!isolation)
        return false;
    // Audited Blade helper 0x15010 retries once on failed HRESULT OR null view,
    // with null load-info/pump/result arguments. Keep those observable retries.
    HRESULT result = E_FAIL;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        candidate.Reset();
        result = loader.create(device, data.data(), data.size(), nullptr, nullptr, &candidate, nullptr);
        if (SUCCEEDED(result) && candidate)
            break;
    }
    if (FAILED(result) || !candidate)
        return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    candidate->GetDesc(&desc);
    if (desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
        return false;
    Microsoft::WRL::ComPtr<ID3D11Resource> resource;
    candidate->GetResource(&resource);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> actual;
    if (FAILED(resource.As(&actual)))
        return false;
    texture = actual;
    view = candidate;
    return true;
}
} // namespace scripthookv_ce::graphics::image
