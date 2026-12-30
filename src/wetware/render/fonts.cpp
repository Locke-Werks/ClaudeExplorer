#include "render/fonts.h"

#include <wrl/implements.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>

using Microsoft::WRL::ComPtr;

namespace cx::wet {

// Made by embed.cmake.
extern const unsigned char kChakraSemiBold[];
extern const std::size_t   kChakraSemiBoldSize;
extern const unsigned char kChakraRegular[];
extern const std::size_t   kChakraRegularSize;

namespace {

constexpr std::size_t kAlways = 3;   // Mono, Head and Body, loaded at the start

// The fonts of the looks with solids, in the order of enum Font.
struct Family {
    int            weight;
    const wchar_t* names[3];
};
constexpr Family kFamilies[] = {
    {300, {L"Bahnschrift", L"Segoe UI Light", L"Segoe UI"}},
    {400, {L"Bahnschrift", L"Segoe UI"}},
    {600, {L"Bahnschrift", L"Segoe UI"}},
    {400, {L"Gill Sans MT", L"Trebuchet MS", L"Segoe UI"}},
    {600, {L"Gill Sans MT", L"Trebuchet MS", L"Segoe UI"}},
    {700, {L"Gill Sans MT", L"Trebuchet MS", L"Segoe UI"}},
    {400, {L"Palatino Linotype", L"Georgia"}},
    {700, {L"Palatino Linotype", L"Georgia"}},
    {400, {L"Rockwell", L"Georgia"}},
    {700, {L"Rockwell", L"Georgia"}},
    {600, {L"Segoe UI"}},
};
static_assert(std::size(kFamilies) == kFonts - kAlways);

int weightOf(Font f)
{
    const auto i = static_cast<std::size_t>(f);
    return i >= kAlways ? kFamilies[i - kAlways].weight : f == Font::Head ? 600 : 400;
}

// The one character that the font fallback is asked about.
class OneCharacter final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IDWriteTextAnalysisSource> {
public:
    explicit OneCharacter(std::wstring text) : text_(std::move(text))
    {
        if (GetUserDefaultLocaleName(locale_, LOCALE_NAME_MAX_LENGTH) == 0)
            wcscpy_s(locale_, L"en-us");
    }

    UINT32 size() const { return static_cast<UINT32>(text_.size()); }

    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 at, const WCHAR** text,
                                                UINT32* length) override
    {
        const bool inside = at < size();
        *text             = inside ? text_.c_str() + at : nullptr;
        *length           = inside ? size() - at : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 at, const WCHAR** text,
                                                    UINT32* length) override
    {
        const bool inside = at > 0 && at <= size();
        *text             = inside ? text_.c_str() : nullptr;
        *length           = inside ? at : 0;
        return S_OK;
    }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override
    {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 at, UINT32* length, const WCHAR** name) override
    {
        *length = at < size() ? size() - at : 0;
        *name   = locale_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 at, UINT32* length,
                                                    IDWriteNumberSubstitution** out) override
    {
        *length = at < size() ? size() - at : 0;
        *out    = nullptr;
        return S_OK;
    }

private:
    std::wstring text_;
    wchar_t      locale_[LOCALE_NAME_MAX_LENGTH] = {};
};

// Characters that steer others and are never seen by themselves.
bool isInvisible(char32_t c)
{
    return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0xAD || (c >= 0x200B && c <= 0x200F) ||
           (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) ||
           (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || (c >= 0x1F3FB && c <= 0x1F3FF) ||
           (c >= 0xE0000 && c <= 0xE0FFF);
}

// Marks that are drawn over the character before them.
bool isMark(char32_t c)
{
    return (c >= 0x300 && c <= 0x36F) || (c >= 0x1AB0 && c <= 0x1AFF) ||
           (c >= 0x1DC0 && c <= 0x1DFF) || (c >= 0x20D0 && c <= 0x20FF) ||
           (c >= 0xFE20 && c <= 0xFE2F);
}

bool lookUp(IDWriteFontFace* face, char32_t c, GlyphSource& out)
{
    const UINT32 code  = c;
    UINT16       glyph = 0;
    if (!face || FAILED(face->GetGlyphIndicesW(&code, 1, &glyph)) || glyph == 0)
        return false;

    DWRITE_FONT_METRICS  font{};
    DWRITE_GLYPH_METRICS metrics{};
    face->GetMetrics(&font);
    if (font.designUnitsPerEm == 0 || FAILED(face->GetDesignGlyphMetrics(&glyph, 1, &metrics)))
        return false;

    out.face    = face;
    out.glyph   = glyph;
    out.advance = static_cast<float>(metrics.advanceWidth) / font.designUnitsPerEm;
    return true;
}

} // namespace

std::shared_ptr<Fonts> Fonts::load()
{
    auto set = std::make_shared<FontSet>();
    return set->init() ? set : nullptr;
}

FontSet::~FontSet()
{
    if (loader_)
        factory_->UnregisterFontFileLoader(loader_.Get());
}

bool FontSet::init()
{
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                   reinterpret_cast<IUnknown**>(factory_.GetAddressOf()))))
        return false;

    ComPtr<IDWriteInMemoryFontFileLoader> loader;
    if (FAILED(factory_->CreateInMemoryFontFileLoader(&loader)) ||
        FAILED(factory_->RegisterFontFileLoader(loader.Get())))
        return false;
    loader_ = loader;

    // Without fallback a missing character stays blank, which is no reason to stop.
    if (FAILED(factory_->GetSystemFontFallback(&fallback_)))
        fallback_.Reset();

    for (const wchar_t* family : {L"Cascadia Mono", L"Consolas", L"Courier New"})
        if (!faces_[0])
            faces_[0] = systemFace(family);
    faces_[1] = bundledFace(kChakraSemiBold, kChakraSemiBoldSize);
    faces_[2] = bundledFace(kChakraRegular, kChakraRegularSize);
    for (std::size_t f = 0; f < kAlways; ++f)
        if (!faces_[f])
            return false;

    if (GlyphSource m; lookUp(faces_[0].Get(), U'M', m) && m.advance > 0)
        cell_ = m.advance;

    for (std::size_t f = 0; f < kAlways; ++f)
        for (char32_t c = 0; c < kQuick; ++c)
            quick_[f][c] = find(static_cast<Font>(f), c);
    return true;
}

// The first family that is installed. Not every Windows has the ones of Office.
void FontSet::load(std::size_t font) const
{
    const std::unique_lock lock(mutex_);   // others_ may grow
    const Family&          of = kFamilies[font - kAlways];
    for (const wchar_t* name : of.names)
        if (name && !faces_[font])
            faces_[font] = systemFace(name, of.weight);
    if (!faces_[font])
        faces_[font] = faces_[static_cast<std::size_t>(of.weight >= 600 ? Font::Head : Font::Body)];
    for (char32_t c = 0; c < kQuick; ++c)
        quick_[font][c] = find(static_cast<Font>(font), c);
}

FontSet::Face FontSet::systemFace(const wchar_t* family, int weight) const
{
    ComPtr<IDWriteFontCollection> all;
    UINT32                        index  = 0;
    BOOL                          exists = FALSE;
    if (FAILED(factory_->GetSystemFontCollection(&all, FALSE)) ||
        FAILED(all->FindFamilyName(family, &index, &exists)) || !exists)
        return nullptr;

    ComPtr<IDWriteFontFamily> found;
    ComPtr<IDWriteFont>       font;
    Face                      face;
    if (FAILED(all->GetFontFamily(index, &found)) ||
        FAILED(found->GetFirstMatchingFont(static_cast<DWRITE_FONT_WEIGHT>(weight), DWRITE_FONT_STRETCH_NORMAL,
                                           DWRITE_FONT_STYLE_NORMAL, &font)) ||
        FAILED(font->CreateFontFace(&face)))
        return nullptr;
    return face;
}

FontSet::Face FontSet::bundledFace(const unsigned char* data, std::size_t size) const
{
    // Without an owner the loader copies the bytes.
    ComPtr<IDWriteFontFile> file;
    if (FAILED(loader_->CreateInMemoryFontFileReference(
            factory_.Get(), data, static_cast<UINT32>(size), nullptr, &file)))
        return nullptr;

    BOOL                  supported = FALSE;
    UINT32                count     = 0;
    DWRITE_FONT_FILE_TYPE fileType  = DWRITE_FONT_FILE_TYPE_UNKNOWN;
    DWRITE_FONT_FACE_TYPE faceType  = DWRITE_FONT_FACE_TYPE_UNKNOWN;
    if (FAILED(file->Analyze(&supported, &fileType, &faceType, &count)) || !supported)
        return nullptr;

    Face             face;
    IDWriteFontFile* files[] = {file.Get()};
    if (FAILED(factory_->CreateFontFace(faceType, 1, files, 0, DWRITE_FONT_SIMULATIONS_NONE, &face)))
        return nullptr;
    return face;
}

const GlyphSource& FontSet::source(Font f, char32_t c) const
{
    const auto font = std::min<std::size_t>(static_cast<std::size_t>(f), kFonts - 1);
    if (font >= kAlways)
        std::call_once(loaded_[font], [&] { load(font); });
    if (c < kQuick)
        return quick_[font][c];

    const std::uint32_t key = static_cast<std::uint32_t>(font) << 24 | (c & 0xFFFFFF);
    {
        std::shared_lock lock(mutex_);
        if (const auto it = found_.find(key); it != found_.end())
            return it->second;
    }
    std::unique_lock lock(mutex_);
    if (const auto it = found_.find(key); it != found_.end())
        return it->second;
    return found_.emplace(key, find(static_cast<Font>(font), c)).first->second;
}

// Called by init, and with the lock held.
GlyphSource FontSet::find(Font f, char32_t c) const
{
    if (isInvisible(c))
        return {};
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        c = 0xFFFD;

    const bool  mono = f == Font::Mono;
    GlyphSource s;
    bool        own = lookUp(faces_[static_cast<std::size_t>(f)].Get(), c, s);
    if (!own && !fallback(f, c, s) && !(c != 0xFFFD && fallback(f, 0xFFFD, s))) {
        s         = {};
        s.advance = mono ? cell_ : 0.5f;
        return s;
    }

    if (isMark(c)) {
        s.shift   = -s.advance;
        s.advance = 0;
    } else if (mono && !own) {
        // One cell or two, with the ink in the middle.
        const float cells = s.advance > cell_ * 1.3f ? 2.f : 1.f;
        if (s.advance > cells * cell_ * 1.3f) {
            const float fit = cells * cell_ / s.advance;
            s.scale *= fit;
            s.advance *= fit;
        }
        s.shift   = (cells * cell_ - s.advance) / 2;
        s.advance = cells * cell_;
    }
    return s;
}

bool FontSet::fallback(Font f, char32_t c, GlyphSource& out) const
{
    if (!fallback_)
        return false;

    std::wstring text;
    if (c >= 0x10000) {
        text += static_cast<wchar_t>(0xD800 + ((c - 0x10000) >> 10));
        text += static_cast<wchar_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
    } else {
        text += static_cast<wchar_t>(c);
    }
    const auto source = Microsoft::WRL::Make<OneCharacter>(std::move(text));
    if (!source)
        return false;

    UINT32              length = 0;
    FLOAT               scale  = 1;
    ComPtr<IDWriteFont> font;
    Face                face;
    if (FAILED(fallback_->MapCharacters(
            source.Get(), 0, source->size(), nullptr, f == Font::Mono ? L"Consolas" : L"Segoe UI",
            weightOf(f) >= 600 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, &length, &font, &scale)) ||
        !font || FAILED(font->CreateFontFace(&face)))
        return false;

    IDWriteFontFace* kept = keep(face);
    if (!lookUp(kept, c, out))
        return false;
    out.scale = scale;
    out.advance *= scale;
    return true;
}

// The same font comes back as a new object for each character.
IDWriteFontFace* FontSet::keep(const Face& face) const
{
    ComPtr<IDWriteFontFace5> mine;
    if (SUCCEEDED(face.As(&mine)))
        for (const Face& f : others_)
            if (mine->Equals(f.Get()))
                return f.Get();
    others_.push_back(face);
    return face.Get();
}

bool FontSet::rasterize(const GlyphSource& s, float px, GlyphInk& out) const
{
    if (!s.face)
        return false;

    const FLOAT               advance = 0;
    const DWRITE_GLYPH_OFFSET offset{};
    DWRITE_GLYPH_RUN          run{};
    run.fontFace      = s.face;
    run.fontEmSize    = px * s.scale;
    run.glyphCount    = 1;
    run.glyphIndices  = &s.glyph;
    run.glyphAdvances = &advance;
    run.glyphOffsets  = &offset;

    // No fitting to the pixel grid: letters are tilted, and they drift.
    ComPtr<IDWriteGlyphRunAnalysis> analysis;
    if (FAILED(factory_->CreateGlyphRunAnalysis(
            &run, nullptr, DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL,
            DWRITE_GRID_FIT_MODE_DISABLED, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, 0, 0, &analysis)))
        return false;

    // With grayscale antialiasing the 1x1 texture holds coverage, one byte each.
    RECT box{};
    if (FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &box)) ||
        box.right <= box.left || box.bottom <= box.top)
        return false;

    out.left   = box.left;
    out.top    = box.top;
    out.width  = box.right - box.left;
    out.height = box.bottom - box.top;
    out.pixels.resize(static_cast<std::size_t>(out.width) * out.height);
    return SUCCEEDED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &box,
                                                  out.pixels.data(),
                                                  static_cast<UINT32>(out.pixels.size())));
}

} // namespace cx::wet
