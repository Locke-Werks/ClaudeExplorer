#pragma once

#include <windows.h>

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <span>
#include <vector>

// What the passes of the renderer share: the device, and how to make and fill things
// on it.
namespace cx::wet {

// Targets, buffers and meshes that no picture has used for so many frames are given
// back.
inline constexpr std::uint64_t kKeepFrames = 600;

struct Target {
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   rtv;
    int                                              w = 0, h = 0;
};

// A buffer that is written once per frame and grows.
struct Stream {
    Microsoft::WRL::ComPtr<ID3D11Buffer>             buffer;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    std::size_t                                      room = 0;
};

class Card {
public:
    // False when it failed, which also makes the renderer lost.
    bool ok(HRESULT hr);

    bool makeTarget(Target& t, int w, int h, DXGI_FORMAT format, bool mips = false);
    // `stride` above 0 makes a structured buffer with a view.
    bool makeRoom(Stream& s, std::size_t count, UINT stride, UINT bind);
    bool map(ID3D11Buffer* buffer, D3D11_MAPPED_SUBRESOURCE& to);
    bool write(ID3D11Buffer* buffer, const void* data, std::size_t bytes);

    // Of a look, kept from its first use. Null when the device refused it.
    ID3D11PixelShader* pixelShader(std::span<const std::uint8_t> code);

    void setTarget(ID3D11RenderTargetView* to, int w, int h);
    // Fills it with `ps`, which reads a, b and c in the slots 2 to 4.
    void full(const Target& to, ID3D11PixelShader* ps, ID3D11ShaderResourceView* a = nullptr,
              ID3D11ShaderResourceView* b = nullptr);
    void full(ID3D11RenderTargetView* to, int w, int h, ID3D11PixelShader* ps,
              ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
              ID3D11ShaderResourceView* c = nullptr);

    Microsoft::WRL::ComPtr<ID3D11Device>        device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>  vsFull_;

    std::uint64_t frame_ = 0;
    double        mapMs_ = 0;
    bool          lost_  = false;

private:
    struct Shader {
        std::span<const std::uint8_t>             code;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> shader;
    };
    std::vector<Shader> shaders_;
};

} // namespace cx::wet
