#include "ui/taskbar/ai_marker_inline.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <utility>

namespace {

struct MarkerStar {
    UINT16 glyph = 0;
    float emSize = 0.0f;
    float x = 0.0f;
    float baseline = 0.0f;
};

class AiMarkerInline final : public IDWriteInlineObject {
public:
    AiMarkerInline(Microsoft::WRL::ComPtr<IDWriteFontFace> face,
                   const std::array<MarkerStar, 3>& stars, float width, float height,
                   float baseline)
        : face_(std::move(face)), stars_(stars), width_(width), height_(height),
          baseline_(baseline) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out)
            return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteInlineObject)) {
            *out = static_cast<IDWriteInlineObject*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return refs_.fetch_add(1) + 1; }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = refs_.fetch_sub(1) - 1;
        if (remaining == 0)
            delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE Draw(void* context, IDWriteTextRenderer* renderer, FLOAT originX,
                                   FLOAT originY, BOOL, BOOL, IUnknown* effect) override {
        if (!renderer)
            return E_INVALIDARG;
        static constexpr wchar_t kText[] = {ai_marker::kPlaceholder, 0};
        const UINT16 cluster = 0;
        const FLOAT advance = 0.0f;
        const DWRITE_GLYPH_OFFSET offset{};
        for (const MarkerStar& star : stars_) {
            DWRITE_GLYPH_RUN run{};
            run.fontFace = face_.Get();
            run.fontEmSize = star.emSize;
            run.glyphCount = 1;
            run.glyphIndices = &star.glyph;
            run.glyphAdvances = &advance;
            run.glyphOffsets = &offset;
            DWRITE_GLYPH_RUN_DESCRIPTION description{L"", kText, 1, &cluster, 0};
            const HRESULT hr =
                renderer->DrawGlyphRun(context, originX + star.x, originY + star.baseline,
                                       DWRITE_MEASURING_MODE_NATURAL, &run, &description, effect);
            if (FAILED(hr))
                return hr;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* metrics) override {
        if (!metrics)
            return E_POINTER;
        *metrics = {width_, height_, baseline_, FALSE};
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* overhangs) override {
        if (!overhangs)
            return E_POINTER;
        *overhangs = {};
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetBreakConditions(DWRITE_BREAK_CONDITION* before,
                                                 DWRITE_BREAK_CONDITION* after) override {
        if (!before || !after)
            return E_POINTER;
        *before = DWRITE_BREAK_CONDITION_NEUTRAL;
        *after = DWRITE_BREAK_CONDITION_MAY_NOT_BREAK;
        return S_OK;
    }

private:
    ~AiMarkerInline() = default;

    std::atomic<ULONG> refs_{1};
    Microsoft::WRL::ComPtr<IDWriteFontFace> face_;
    std::array<MarkerStar, 3> stars_;
    float width_ = 0.0f;
    float height_ = 0.0f;
    float baseline_ = 0.0f;
};

} // namespace

namespace ai_marker {

Microsoft::WRL::ComPtr<IDWriteInlineObject> create(IDWriteFactory* factory, float fontSize) {
    if (!factory || fontSize <= 0.0f)
        return {};
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(factory->GetSystemFontCollection(fonts.GetAddressOf(), FALSE)) || !fonts)
        return {};
    UINT32 familyIndex = 0;
    BOOL exists = FALSE;
    if (FAILED(fonts->FindFamilyName(L"Segoe UI Symbol", &familyIndex, &exists)) || !exists)
        return {};
    Microsoft::WRL::ComPtr<IDWriteFontFamily> family;
    Microsoft::WRL::ComPtr<IDWriteFont> font;
    Microsoft::WRL::ComPtr<IDWriteFontFace> face;
    if (FAILED(fonts->GetFontFamily(familyIndex, family.GetAddressOf())) ||
        FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                            DWRITE_FONT_STYLE_NORMAL, font.GetAddressOf())) ||
        FAILED(font->CreateFontFace(face.GetAddressOf())))
        return {};

    // U+2727 空心四角星、U+2726 实心四角星，组合成大小三颗星的标识。
    const UINT32 codepoints[2] = {0x2727, 0x2726};
    UINT16 glyphs[2] = {};
    DWRITE_GLYPH_METRICS glyphMetrics[2] = {};
    if (FAILED(face->GetGlyphIndices(codepoints, 2, glyphs)) || glyphs[0] == 0 || glyphs[1] == 0 ||
        FAILED(face->GetDesignGlyphMetrics(glyphs, 2, glyphMetrics, FALSE)))
        return {};
    DWRITE_FONT_METRICS fontMetrics{};
    face->GetMetrics(&fontMetrics);
    const float designUnits = static_cast<float>(fontMetrics.designUnitsPerEm);
    if (designUnits <= 0.0f)
        return {};

    // 图标方框与汉字字面等高（基线上方约 0.92 em、下方约 0.1 em），
    // 不超出常见字体的行高，因此不会撑高辅助歌词行。
    const float iconSize = fontSize * 1.02f;
    const float iconTop = 0.0f;
    const float baseline = fontSize * 0.92f;
    const float height = iconSize;
    const float width = iconSize + fontSize * 0.22f;
    struct Placement {
        int glyph;
        float centerX;
        float centerY;
        float size;
    };
    // 相对图标方框的位置：左下大星、右侧中星、上方小星。辅助歌词字号较小，
    // 空心星的描边过细不易辨认，三颗星统一使用实心字形。
    constexpr Placement placements[3] = {
        {1, 0.36f, 0.62f, 0.64f}, {1, 0.82f, 0.36f, 0.34f}, {1, 0.5f, 0.14f, 0.28f}};
    std::array<MarkerStar, 3> stars{};
    for (size_t i = 0; i < stars.size(); ++i) {
        const Placement& placement = placements[i];
        const DWRITE_GLYPH_METRICS& metrics = glyphMetrics[placement.glyph];
        const float left = static_cast<float>(metrics.leftSideBearing);
        const float right = static_cast<float>(metrics.advanceWidth) -
                            static_cast<float>(metrics.rightSideBearing);
        const float top = static_cast<float>(metrics.verticalOriginY) -
                          static_cast<float>(metrics.topSideBearing);
        const float bottom = static_cast<float>(metrics.verticalOriginY) -
                             static_cast<float>(metrics.advanceHeight) +
                             static_cast<float>(metrics.bottomSideBearing);
        const float inkWidth = right - left;
        const float inkHeight = top - bottom;
        if (inkWidth <= 0.0f || inkHeight <= 0.0f)
            return {};
        const float emSize = placement.size * iconSize * designUnits / std::max(inkWidth, inkHeight);
        const float scale = emSize / designUnits;
        stars[i] = {glyphs[placement.glyph], emSize,
                    placement.centerX * iconSize - (left + inkWidth * 0.5f) * scale,
                    iconTop + placement.centerY * iconSize + (top + bottom) * 0.5f * scale};
    }
    Microsoft::WRL::ComPtr<IDWriteInlineObject> marker;
    marker.Attach(new AiMarkerInline(std::move(face), stars, width, height, baseline));
    return marker;
}

void bind(IDWriteTextLayout* layout, const std::wstring& text, IDWriteInlineObject* marker) {
    if (!layout || !marker || text.empty() || text.front() != kPlaceholder)
        return;
    layout->SetInlineObject(marker, DWRITE_TEXT_RANGE{0, 1});
}

} // namespace ai_marker
