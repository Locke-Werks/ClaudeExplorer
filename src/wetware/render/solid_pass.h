#pragma once

#include "draw/solids.h"
#include "render/card.h"
#include "render/renderer.h"

#include <array>
#include <memory>
#include <unordered_map>
#include <vector>

// Draws Canvas::solids: shadow map, occlusion, the opaque ones with four samples, glass.
// Nothing of it exists before a look with solids is shown, and it is all given back a
// while after.
namespace cx::wet {

class SolidPass {
public:
    explicit SolidPass(Card& card) : card_(card) {}

    // Drops what no picture has used for long. Once per frame, for every look.
    void tidy();

    // Everything below is only for a picture with Solids::used(), in this order.

    // Sends all numbers to the card, binds them for the look's shaders, and draws the
    // textures the look bakes.
    bool prepare(const Picture& p, Detail detail);

    // Only with Solids::any(). After shadows() comes occlusion(), then opaque(), which
    // starts from `scene` and leaves the target with four samples bound for the quads.
    // `after` is what the quads need in vertex slot 0.
    bool shadows(const Picture& p, ID3D11Buffer* after);
    void occlusion();
    void opaque(const Picture& p, const Target& scene, ID3D11PixelShader* copy);
    void glass(const Picture& p);
    void resolve(const Target& scene);

    // Unbinds what prepare() has bound.
    void end();

private:
    struct Range {
        UINT first = 0, count = 0;
        INT  base  = 0;
    };
    // One draw: a mesh and the solids that are instances of it.
    struct Call {
        ID3D11Buffer* vertices = nullptr;
        ID3D11Buffer* indices  = nullptr;
        Range         mesh;
        UINT          first = 0, count = 0;
        bool          shadow = true;
    };
    struct Kept {
        Microsoft::WRL::ComPtr<ID3D11Buffer> vertices, indices;
        UINT                                 count = 0;
        std::uint64_t                        used  = 0;
    };
    struct Shadow {
        int                                              size = 0;
        std::uint64_t                                    used = 0;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   dsv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    };
    // Four samples, and half the size for occlusion. Monitors of one size share them.
    struct Sized {
        int                                              w = 0, h = 0;
        std::uint64_t                                    used = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          many;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   manyRtv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> manyView;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   manyDsv, halfDsv;
        Target                                           normals, aoRaw, ao;
        Target                                           behind;   // made for glass only
    };
    struct Baked {
        int                             view = 0, slot = 0;
        Solids::Bake                    what;
        std::span<const std::uint8_t>   by;
        std::uint64_t                   used = 0;
        Target                          target;
    };
    struct Bender {
        std::span<const std::uint8_t>              code;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> shader;
    };
    // What does not depend on the look or on the size.
    struct Common {
        std::array<Range, Solids::kShapes>              shapes{};
        Microsoft::WRL::ComPtr<ID3D11Buffer>            vertices, indices, constants, draw;
        Microsoft::WRL::ComPtr<ID3D11VertexShader>      vsSolid, vsShadow;
        Microsoft::WRL::ComPtr<ID3D11PixelShader>       psPrepass, psAo, psAoBlur, psSolid, psGlass, psResolve;
        Microsoft::WRL::ComPtr<ID3D11InputLayout>       layout;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> write, read, nearer;
        Microsoft::WRL::ComPtr<ID3D11SamplerState>      clamp, compare;
        Microsoft::WRL::ComPtr<ID3D11RasterizerState>   raster, rasterShadow, rasterQuads;
        Microsoft::WRL::ComPtr<ID3D11BlendState>        over;
    };

    bool                make();
    Sized*              sizedFor(int w, int h);
    Shadow*             shadowFor(int size);
    const Kept*         meshFor(const Mesh& m);
    ID3D11VertexShader* vertexShader(std::span<const std::uint8_t> code, ID3D11VertexShader* otherwise);
    bool                upload(const Solids& s, Detail detail);
    bool                sendMeshes(const Solids& s);
    bool                constants(const Solids& s, Detail detail);
    bool                bake(const Picture& p);
    void                draw(const std::vector<Call>& calls, bool shadows = false);
    void                bindMany();
    void                bindLight();

    Card&                                   card_;
    std::unique_ptr<Common>                 made_;
    std::uint64_t                           used_ = 0;   // the last frame that needed any of this
    std::vector<std::unique_ptr<Sized>>     sized_;
    std::vector<std::unique_ptr<Shadow>>    shadows_;
    std::unordered_map<std::uint64_t, Kept> meshes_;
    std::vector<Bender>                     benders_;
    std::vector<std::unique_ptr<Baked>>     baked_;
    Stream                                  insts_, data_, formVertices_, formIndices_;

    // Of this picture.
    std::vector<Call> opaque_, glass_;
    Sized*            now_    = nullptr;
    Shadow*           shadow_ = nullptr;
    bool              occlude_ = false;
    ID3D11Buffer*     after_   = nullptr;
    // The look's own vsSolid, when it bends meshes.
    ID3D11VertexShader* bender_ = nullptr;
};

} // namespace cx::wet
