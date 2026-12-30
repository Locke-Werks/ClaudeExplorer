#include "render/card.h"

#include <algorithm>
#include <cstring>

namespace cx::wet {
namespace {

bool isDeviceError(HRESULT hr)
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

} // namespace

// Anything that fails here fails again in the next frame, so the owner has to start
// over, whether the card is gone or out of memory.
bool Card::ok(HRESULT hr)
{
    if (FAILED(hr))
        lost_ = true;
    return SUCCEEDED(hr);
}

bool Card::makeTarget(Target& t, int w, int h, DXGI_FORMAT format, bool mips)
{
    t                        = {};
    t.w                      = std::max(w, 1);
    t.h                      = std::max(h, 1);
    CD3D11_TEXTURE2D_DESC desc(format, static_cast<UINT>(t.w), static_cast<UINT>(t.h), 1, mips ? 0 : 1,
                               D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    if (mips)
        desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (!ok(device_->CreateTexture2D(&desc, nullptr, &t.texture)) ||
        !ok(device_->CreateShaderResourceView(t.texture.Get(), nullptr, &t.view)))
        return false;
    const CD3D11_RENDER_TARGET_VIEW_DESC first(D3D11_RTV_DIMENSION_TEXTURE2D, format, 0);
    return ok(device_->CreateRenderTargetView(t.texture.Get(), mips ? &first : nullptr, &t.rtv));
}

bool Card::makeRoom(Stream& s, std::size_t count, UINT stride, UINT bind)
{
    if (s.buffer && s.room >= count)
        return true;
    s      = {};
    s.room = std::max<std::size_t>(count + count / 2, 256);

    const bool structured = bind == D3D11_BIND_SHADER_RESOURCE;
    const CD3D11_BUFFER_DESC desc(static_cast<UINT>(s.room * stride), bind, D3D11_USAGE_DYNAMIC,
                                  D3D11_CPU_ACCESS_WRITE,
                                  structured ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : 0,
                                  structured ? stride : 0);
    if (!ok(device_->CreateBuffer(&desc, nullptr, &s.buffer)))
        return false;
    return !structured || ok(device_->CreateShaderResourceView(s.buffer.Get(), nullptr, &s.view));
}

// Discard should never wait, but a driver that is out of memory to hand out does.
bool Card::map(ID3D11Buffer* buffer, D3D11_MAPPED_SUBRESOURCE& to)
{
    LARGE_INTEGER from, until, rate;
    QueryPerformanceFrequency(&rate);
    QueryPerformanceCounter(&from);
    const HRESULT hr = context_->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &to);
    QueryPerformanceCounter(&until);
    mapMs_ += 1000. * static_cast<double>(until.QuadPart - from.QuadPart) /
              static_cast<double>(rate.QuadPart);
    return ok(hr);
}

bool Card::write(ID3D11Buffer* buffer, const void* data, std::size_t bytes)
{
    D3D11_MAPPED_SUBRESOURCE to{};
    if (!map(buffer, to))
        return false;
    std::memcpy(to.pData, data, bytes);
    context_->Unmap(buffer, 0);
    return true;
}

// Compiled shaders carry a hash of themselves after the four letters of their mark.
ID3D11PixelShader* Card::pixelShader(std::span<const std::uint8_t> code)
{
    if (code.size() < 32)
        return nullptr;
    for (const Shader& known : shaders_)
        if (std::equal(known.code.begin() + 4, known.code.begin() + 20, code.begin() + 4))
            return known.shader.Get();

    Shader        s{code, nullptr};
    const HRESULT hr = device_->CreatePixelShader(code.data(), code.size(), nullptr, &s.shader);
    if (isDeviceError(hr))
        lost_ = true;
    shaders_.push_back(s);
    return s.shader.Get();
}

void Card::setTarget(ID3D11RenderTargetView* to, int w, int h)
{
    const D3D11_VIEWPORT port{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    context_->OMSetRenderTargets(1, &to, nullptr);
    context_->RSSetViewports(1, &port);
}

void Card::full(ID3D11RenderTargetView* to, int w, int h, ID3D11PixelShader* ps,
                ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
                ID3D11ShaderResourceView* c)
{
    // What was read last is often what is written now.
    ID3D11ShaderResourceView* const none[3] = {};
    ID3D11ShaderResourceView* const views[] = {a, b, c};
    context_->PSSetShaderResources(2, 3, none);
    setTarget(to, w, h);
    context_->PSSetShaderResources(2, 3, views);
    context_->IASetInputLayout(nullptr);
    context_->VSSetShader(vsFull_.Get(), nullptr, 0);
    context_->PSSetShader(ps, nullptr, 0);
    context_->Draw(3, 0);
}

void Card::full(const Target& to, ID3D11PixelShader* ps, ID3D11ShaderResourceView* a,
                ID3D11ShaderResourceView* b)
{
    full(to.rtv.Get(), to.w, to.h, ps, a, b);
}

} // namespace cx::wet
