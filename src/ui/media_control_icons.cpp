#include "media_control_icons.h"

#include <algorithm>
#include <cmath>
#include <dwrite.h>
#include <vector>

namespace media_control {
namespace {

bool createRoundedTriangle(ID2D1Factory* factory, int direction,
                           ID2D1PathGeometry** out) {
    if (!factory || !out)
        return false;
    *out = nullptr;
    if (FAILED(factory->CreatePathGeometry(out)) || !*out)
        return false;

    ID2D1GeometrySink* sink = nullptr;
    if (FAILED((*out)->Open(&sink)) || !sink) {
        (*out)->Release();
        *out = nullptr;
        return false;
    }

    const float tipX = direction * 0.55f;
    const float baseX = -direction * 0.35f;
    constexpr float radius = 0.18f;
    const float ux = direction * 0.8739f;
    constexpr float uy = 0.4856f;
    const D2D1_POINT_2F tip = {tipX, 0.0f};
    const D2D1_POINT_2F baseTop = {baseX, -0.5f};
    const D2D1_POINT_2F baseBottom = {baseX, 0.5f};

    sink->BeginFigure(D2D1::Point2F(baseTop.x + radius * ux, baseTop.y + radius * uy),
                      D2D1_FIGURE_BEGIN_FILLED);
    sink->AddQuadraticBezier(
        D2D1::QuadraticBezierSegment(baseTop, {baseTop.x, baseTop.y + radius}));
    sink->AddLine({baseBottom.x, baseBottom.y - radius});
    sink->AddQuadraticBezier(
        D2D1::QuadraticBezierSegment(baseBottom,
                                     {baseBottom.x + radius * ux,
                                      baseBottom.y - radius * uy}));
    sink->AddLine({tip.x - radius * ux, tip.y + radius * uy});
    sink->AddQuadraticBezier(
        D2D1::QuadraticBezierSegment(tip, {tip.x - radius * ux, tip.y - radius * uy}));
    sink->AddLine({baseTop.x + radius * ux, baseTop.y + radius * uy});
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    const HRESULT closeHr = sink->Close();
    sink->Release();
    if (FAILED(closeHr)) {
        (*out)->Release();
        *out = nullptr;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// 播放模式图标：直接取 Windows 自带图标字体里的真实字形，不再手绘路径。
//
// 码位来自微软官方 Segoe MDL2 Assets 图标表（Segoe Fluent Icons 与之兼容）：
//   RepeatAll  U+E8EE  —— 顺序播放 / 列表循环共用这一个字形
//   RepeatOne  U+E8ED  —— 单曲循环
//   Shuffle    U+E8B1  —— 随机播放
// ---------------------------------------------------------------------------
constexpr UINT32 kRepeatCodepoints[3] = {0xE8EE, 0xE8ED, 0xE8B1}; // All / One / Shuffle
constexpr UINT32 kHeartCodepoints[2] = {0xEB51, 0xEB52};          // Heart / HeartFill
constexpr UINT32 kMusicNoteCodepoint = 0xE8D6;                  // Audio 双音符（Fluent / MDL2）

// 按优先级在系统字体里找图标字体（Win11 是 Segoe Fluent Icons，Win10 是 MDL2 Assets）。
IDWriteFontFace* findIconFontFace(IDWriteFactory* dwrite) {
    static const wchar_t* kFamilies[] = {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"};
    IDWriteFontCollection* collection = nullptr;
    if (FAILED(dwrite->GetSystemFontCollection(&collection, FALSE)) || !collection)
        return nullptr;

    IDWriteFontFace* face = nullptr;
    for (const wchar_t* name : kFamilies) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (FAILED(collection->FindFamilyName(name, &index, &exists)) || !exists)
            continue;
        IDWriteFontFamily* family = nullptr;
        if (FAILED(collection->GetFontFamily(index, &family)) || !family)
            continue;
        IDWriteFont* font = nullptr;
        if (SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL,
                                                   DWRITE_FONT_STRETCH_NORMAL,
                                                   DWRITE_FONT_STYLE_NORMAL, &font)) &&
            font) {
            font->CreateFontFace(&face);
            font->Release();
        }
        family->Release();
        if (face)
            break;
    }
    collection->Release();
    return face;
}

struct CollectedCommand {
    bool isBezier = false;
    D2D1_POINT_2F linePoint{};
    D2D1_BEZIER_SEGMENT bezier{};
};

struct CollectedFigure {
    D2D1_POINT_2F startPoint{};
    D2D1_FIGURE_BEGIN figureBegin = D2D1_FIGURE_BEGIN_FILLED;
    D2D1_FIGURE_END figureEnd = D2D1_FIGURE_END_CLOSED;
    std::vector<CollectedCommand> commands;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
    float signedArea2 = 0.0f;
};

// 栈上轮廓收集器：供单次 GetGlyphRunOutline 回调记录各 figure，
// 以便把含镂空内孔的字形（如 Win11 单曲循环徽章）拆分为主填充与外围描边两份几何。
class GlyphOutlineCollector final : public ID2D1SimplifiedGeometrySink {
public:
    std::vector<CollectedFigure> figures;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject)
            return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(ID2D1SimplifiedGeometrySink)) {
            *ppvObject = static_cast<ID2D1SimplifiedGeometrySink*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}

    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F startPoint,
                                       D2D1_FIGURE_BEGIN figureBegin) override {
        current_ = CollectedFigure{};
        current_.startPoint = startPoint;
        current_.figureBegin = figureBegin;
        current_.minX = current_.maxX = startPoint.x;
        current_.minY = current_.maxY = startPoint.y;
        currentPoint_ = startPoint;
        inFigure_ = true;
    }

    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* points, UINT32 pointsCount) override {
        if (!inFigure_ || !points)
            return;
        for (UINT32 i = 0; i < pointsCount; ++i) {
            const D2D1_POINT_2F pt = points[i];
            CollectedCommand cmd{};
            cmd.isBezier = false;
            cmd.linePoint = pt;
            current_.commands.push_back(cmd);
            extendBoundsAndArea(pt);
        }
    }

    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* beziers,
                                      UINT32 beziersCount) override {
        if (!inFigure_ || !beziers)
            return;
        for (UINT32 i = 0; i < beziersCount; ++i) {
            const D2D1_BEZIER_SEGMENT seg = beziers[i];
            CollectedCommand cmd{};
            cmd.isBezier = true;
            cmd.bezier = seg;
            current_.commands.push_back(cmd);

            const D2D1_POINT_2F p0 = currentPoint_;
            constexpr int kSamples = 8;
            for (int k = 1; k <= kSamples; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(kSamples);
                const float u = 1.0f - t;
                const float c0 = u * u * u;
                const float c1 = 3.0f * u * u * t;
                const float c2 = 3.0f * u * t * t;
                const float c3 = t * t * t;
                const D2D1_POINT_2F pt{
                    c0 * p0.x + c1 * seg.point1.x + c2 * seg.point2.x + c3 * seg.point3.x,
                    c0 * p0.y + c1 * seg.point1.y + c2 * seg.point2.y + c3 * seg.point3.y,
                };
                extendBoundsAndArea(pt);
            }
        }
    }

    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END figureEnd) override {
        if (!inFigure_)
            return;
        current_.figureEnd = figureEnd;
        if (figureEnd == D2D1_FIGURE_END_CLOSED) {
            current_.signedArea2 += currentPoint_.x * current_.startPoint.y -
                                    current_.startPoint.x * currentPoint_.y;
        }
        figures.push_back(std::move(current_));
        inFigure_ = false;
    }

    HRESULT STDMETHODCALLTYPE Close() override { return S_OK; }

private:
    void extendBoundsAndArea(const D2D1_POINT_2F& pt) {
        current_.minX = std::min(current_.minX, pt.x);
        current_.maxX = std::max(current_.maxX, pt.x);
        current_.minY = std::min(current_.minY, pt.y);
        current_.maxY = std::max(current_.maxY, pt.y);
        current_.signedArea2 += currentPoint_.x * pt.y - pt.x * currentPoint_.y;
        currentPoint_ = pt;
    }

    CollectedFigure current_{};
    D2D1_POINT_2F currentPoint_{};
    bool inFigure_ = false;
};

bool buildPathFromFigures(ID2D1Factory* factory, const std::vector<CollectedFigure>& figures,
                          const std::vector<bool>* includeMask, ID2D1PathGeometry** out) {
    if (!factory || !out)
        return false;
    *out = nullptr;

    bool hasAny = false;
    for (size_t i = 0; i < figures.size(); ++i) {
        if (!includeMask || (i < includeMask->size() && (*includeMask)[i])) {
            hasAny = true;
            break;
        }
    }
    if (!hasAny)
        return true;

    ID2D1PathGeometry* path = nullptr;
    if (FAILED(factory->CreatePathGeometry(&path)) || !path)
        return false;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(path->Open(&sink)) || !sink) {
        path->Release();
        return false;
    }
    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    for (size_t i = 0; i < figures.size(); ++i) {
        if (includeMask && (i >= includeMask->size() || !(*includeMask)[i]))
            continue;
        const CollectedFigure& fig = figures[i];
        sink->BeginFigure(fig.startPoint, fig.figureBegin);
        for (const CollectedCommand& cmd : fig.commands) {
            if (cmd.isBezier)
                sink->AddBezier(cmd.bezier);
            else
                sink->AddLine(cmd.linePoint);
        }
        sink->EndFigure(fig.figureEnd);
    }
    const HRESULT closeHr = sink->Close();
    sink->Release();
    if (FAILED(closeHr)) {
        path->Release();
        return false;
    }
    *out = path;
    return true;
}

// 把单个字形转成单位 em 坐标下的路径几何（笔形轮廓由 GetGlyphRunOutline 展平）。
// 传入 outStroke 时，若字形包含绕向相反的镂空内孔，则额外生成排除内孔及其所属外轮廓的描边几何。
bool buildGlyphGeometry(ID2D1Factory* factory, IDWriteFontFace* face, UINT32 codepoint,
                        ID2D1PathGeometry** out, D2D1_RECT_F* bounds,
                        ID2D1PathGeometry** outStroke = nullptr, bool* outHasCutout = nullptr) {
    if (!factory || !face || !out || !bounds)
        return false;
    if (outStroke)
        *outStroke = nullptr;
    if (outHasCutout)
        *outHasCutout = false;

    UINT16 glyphIndex = 0;
    if (FAILED(face->GetGlyphIndices(&codepoint, 1, &glyphIndex)) || glyphIndex == 0)
        return false; // 该字体里没有这个码位

    if (!outStroke) {
        ID2D1PathGeometry* path = nullptr;
        if (FAILED(factory->CreatePathGeometry(&path)) || !path)
            return false;
        ID2D1GeometrySink* sink = nullptr;
        if (FAILED(path->Open(&sink)) || !sink) {
            path->Release();
            return false;
        }
        // 字形轮廓按 nonzero winding 填充，PathGeometry 默认的 alternate 会让
        // 箭头这类多轮廓字形出现空洞。
        sink->SetFillMode(D2D1_FILL_MODE_WINDING);
        const HRESULT outlineHr =
            face->GetGlyphRunOutline(1.0f, &glyphIndex, nullptr, nullptr, 1, FALSE, FALSE, sink);
        const HRESULT closeHr = sink->Close();
        sink->Release();
        if (FAILED(outlineHr) || FAILED(closeHr)) {
            path->Release();
            return false;
        }
        D2D1_RECT_F rect{};
        if (FAILED(path->GetBounds(nullptr, &rect))) {
            path->Release();
            return false;
        }
        *out = path;
        *bounds = rect;
        return true;
    }

    GlyphOutlineCollector collector;
    const HRESULT outlineHr =
        face->GetGlyphRunOutline(1.0f, &glyphIndex, nullptr, nullptr, 1, FALSE, FALSE, &collector);
    if (FAILED(outlineHr))
        return false;

    ID2D1PathGeometry* path = nullptr;
    if (!buildPathFromFigures(factory, collector.figures, nullptr, &path) || !path)
        return false;
    D2D1_RECT_F rect{};
    if (FAILED(path->GetBounds(nullptr, &rect))) {
        path->Release();
        return false;
    }

    constexpr float kEps = 1e-4f;
    const size_t count = collector.figures.size();
    std::vector<bool> strokeInclude(count, true);
    bool hasCutout = false;
    for (size_t i = 0; i < count; ++i) {
        const CollectedFigure& inner = collector.figures[i];
        if (inner.figureEnd != D2D1_FIGURE_END_CLOSED)
            continue;
        const float innerAbsArea = std::fabs(inner.signedArea2);
        if (innerAbsArea <= 1e-6f)
            continue;

        size_t bestParent = count;
        float bestParentAbsArea = 0.0f;
        for (size_t j = 0; j < count; ++j) {
            if (i == j)
                continue;
            const CollectedFigure& outer = collector.figures[j];
            if (outer.figureEnd != D2D1_FIGURE_END_CLOSED)
                continue;
            if (inner.signedArea2 * outer.signedArea2 >= 0.0f)
                continue;
            const float outerAbsArea = std::fabs(outer.signedArea2);
            if (outerAbsArea <= innerAbsArea)
                continue;
            if (outer.minX - kEps <= inner.minX && outer.maxX + kEps >= inner.maxX &&
                outer.minY - kEps <= inner.minY && outer.maxY + kEps >= inner.maxY) {
                if (bestParent == count || outerAbsArea < bestParentAbsArea) {
                    bestParent = j;
                    bestParentAbsArea = outerAbsArea;
                }
            }
        }
        if (bestParent != count) {
            hasCutout = true;
            strokeInclude[i] = false;
            strokeInclude[bestParent] = false;
        }
    }

    ID2D1PathGeometry* strokePath = nullptr;
    if (hasCutout) {
        if (!buildPathFromFigures(factory, collector.figures, &strokeInclude, &strokePath)) {
            strokePath = nullptr;
        }
    }

    *out = path;
    *bounds = rect;
    *outStroke = strokePath;
    if (outHasCutout)
        *outHasCutout = hasCutout;
    return true;
}

void createRepeatGlyphs(ID2D1Factory* factory, Geometry& geometry) {
    if (!factory)
        return;
    IDWriteFactory* dwrite = nullptr;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&dwrite))) ||
        !dwrite) {
        return;
    }
    IDWriteFontFace* face = findIconFontFace(dwrite);
    if (face) {
        for (int i = 0; i < 3; ++i) {
            buildGlyphGeometry(factory, face, kRepeatCodepoints[i], &geometry.repeat[i],
                               &geometry.repeatBounds[i], &geometry.repeatStroke[i],
                               &geometry.repeatHasCutout[i]);
        }
        for (int i = 0; i < 2; ++i) {
            buildGlyphGeometry(factory, face, kHeartCodepoints[i], &geometry.heart[i],
                               &geometry.heartBounds[i]);
        }
        buildGlyphGeometry(factory, face, kMusicNoteCodepoint, &geometry.musicNote,
                           &geometry.musicNoteBounds);
        face->Release();
    }
    dwrite->Release();
}

} // namespace

void release(Geometry& geometry) {
    auto releaseGeometry = [](ID2D1PathGeometry*& value) {
        if (value) {
            value->Release();
            value = nullptr;
        }
    };
    releaseGeometry(geometry.play);
    releaseGeometry(geometry.previous);
    releaseGeometry(geometry.next);
    for (int i = 0; i < 3; ++i) {
        releaseGeometry(geometry.repeat[i]);
        releaseGeometry(geometry.repeatStroke[i]);
        geometry.repeatHasCutout[i] = false;
        geometry.repeatBounds[i] = {};
    }
    for (int i = 0; i < 2; ++i) {
        releaseGeometry(geometry.heart[i]);
        geometry.heartBounds[i] = {};
    }
    releaseGeometry(geometry.musicNote);
    geometry.musicNoteBounds = {};
}


bool create(ID2D1Factory* factory, Geometry& geometry) {
    release(geometry);
    if (!factory || !createRoundedTriangle(factory, 1, &geometry.play) ||
        !createRoundedTriangle(factory, -1, &geometry.previous) ||
        !createRoundedTriangle(factory, 1, &geometry.next)) {
        release(geometry);
        return false;
    }
    createRepeatGlyphs(factory, geometry);
    return true;
}

void draw(ID2D1RenderTarget* target, const Geometry& geometry, int index, bool playing,
          const D2D1_POINT_2F& center, float radius, ID2D1Brush* brush) {
    if (!target || !brush || radius <= 0.0f || index < 0 || index > 2)
        return;

    if (index == 1) {
        if (playing) {
            const float width = radius * 0.22f;
            const float gap = radius * 0.16f;
            const float height = radius * 0.55f;
            const float barRadius = width * 0.5f;
            target->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(center.x - gap - width, center.y - height,
                                               center.x - gap, center.y + height),
                                  barRadius, barRadius),
                brush);
            target->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(center.x + gap, center.y - height,
                                               center.x + gap + width, center.y + height),
                                  barRadius, barRadius),
                brush);
        } else if (geometry.play) {
            D2D1_MATRIX_3X2_F previous{};
            target->GetTransform(&previous);
            target->SetTransform(
                D2D1::Matrix3x2F::Scale(radius * 1.3f, radius * 1.3f) *
                D2D1::Matrix3x2F::Translation(center.x + radius * 0.05f, center.y) *
                previous);
            target->FillGeometry(geometry.play, brush);
            target->SetTransform(previous);
        }
        return;
    }

    ID2D1PathGeometry* triangle = index == 0 ? geometry.previous : geometry.next;
    const float scale = radius * 1.16f;
    // 竖条+三角的组合字形边界为 ∓0.72 ~ ±0.55（单位），整体平移 0.085 使视觉中心对齐
    const float centerShift = (index == 0 ? 0.085f : -0.085f) * scale;
    const float barWidth = 0.16f * scale;
    const float barHeight = 1.0f * scale;
    const float barRadius = barWidth * 0.5f;
    const float barX = (index == 0 ? center.x - 0.72f * scale : center.x + 0.56f * scale) +
                       centerShift;
    target->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(barX, center.y - barHeight * 0.5f, barX + barWidth,
                                       center.y + barHeight * 0.5f),
                          barRadius, barRadius),
        brush);
    if (triangle) {
        D2D1_MATRIX_3X2_F previous{};
        target->GetTransform(&previous);
        target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                             D2D1::Matrix3x2F::Translation(center.x + centerShift, center.y) *
                             previous);
        target->FillGeometry(triangle, brush);
        target->SetTransform(previous);
    }
}

} // namespace media_control

namespace media_control {
namespace {

// 以 center 为原点、scale 缩放的单位坐标系下填充喇叭多边形。
void fillSpeaker(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float scale,
                 ID2D1Brush* brush) {
    ID2D1Factory* factory = nullptr;
    target->GetFactory(&factory);
    if (!factory)
        return;
    ID2D1PathGeometry* geometry = nullptr;
    const HRESULT created = factory->CreatePathGeometry(&geometry);
    factory->Release();
    if (FAILED(created) || !geometry)
        return;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geometry->Open(&sink)) || !sink) {
        geometry->Release();
        return;
    }
    // 箱体、扩口与连接处均使用圆润转角，缩小时也避免尖锐的折线。
    sink->BeginFigure(D2D1::Point2F(-0.54f, -0.22f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(-0.32f, -0.22f));
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({-0.28f, -0.22f}, {-0.24f, -0.26f}));
    sink->AddLine(D2D1::Point2F(-0.02f, -0.46f));
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({0.06f, -0.54f}, {0.06f, -0.42f}));
    sink->AddLine(D2D1::Point2F(0.06f, 0.42f));
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({0.06f, 0.54f}, {-0.02f, 0.46f}));
    sink->AddLine(D2D1::Point2F(-0.24f, 0.26f));
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({-0.28f, 0.22f}, {-0.32f, 0.22f}));
    sink->AddLine(D2D1::Point2F(-0.54f, 0.22f));
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({-0.62f, 0.22f}, {-0.62f, 0.14f}));
    sink->AddLine(D2D1::Point2F(-0.62f, -0.14f));
    sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment({-0.62f, -0.22f}, {-0.54f, -0.22f}));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (SUCCEEDED(hr)) {
        D2D1_MATRIX_3X2_F previous{};
        target->GetTransform(&previous);
        target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                             D2D1::Matrix3x2F::Translation(center.x, center.y) * previous);
        target->FillGeometry(geometry, brush);
        target->SetTransform(previous);
    }
    geometry->Release();
}

// 喇叭右侧的声波圆弧：radius 为弧半径（单位坐标），stroke 为线宽（DIP）。
void strokeWaveArc(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float scale,
                   float radius, float stroke, ID2D1Brush* brush) {
    ID2D1Factory* factory = nullptr;
    target->GetFactory(&factory);
    if (!factory)
        return;
    ID2D1PathGeometry* geometry = nullptr;
    const HRESULT created = factory->CreatePathGeometry(&geometry);
    factory->Release();
    if (FAILED(created) || !geometry)
        return;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geometry->Open(&sink)) || !sink) {
        geometry->Release();
        return;
    }
    // 以喇叭口 (0.06, 0) 为圆心，向右张开 ±42°（D2D 坐标系 y 向下）
    constexpr float kAngle = 42.0f * 3.14159265f / 180.0f;
    const float cx = 0.06f;
    const float cosA = std::cos(kAngle);
    const float sinA = std::sin(kAngle);
    sink->BeginFigure(D2D1::Point2F(cx + radius * cosA, -radius * sinA),
                      D2D1_FIGURE_BEGIN_HOLLOW);
    D2D1_ARC_SEGMENT arc{};
    arc.point = D2D1::Point2F(cx + radius * cosA, radius * sinA);
    arc.size = D2D1::SizeF(radius, radius);
    arc.rotationAngle = 0.0f;
    arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arc.arcSize = D2D1_ARC_SIZE_SMALL;
    sink->AddArc(arc);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (SUCCEEDED(hr)) {
        D2D1_MATRIX_3X2_F previous{};
        target->GetTransform(&previous);
        target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                             D2D1::Matrix3x2F::Translation(center.x, center.y) * previous);
        target->DrawGeometry(geometry, brush, stroke / scale);
        const float capRadius = stroke / (2.0f * scale);
        target->FillEllipse(D2D1::Ellipse(
            D2D1::Point2F(cx + radius * cosA, -radius * sinA), capRadius, capRadius), brush);
        target->FillEllipse(D2D1::Ellipse(
            D2D1::Point2F(cx + radius * cosA, radius * sinA), capRadius, capRadius), brush);
        target->SetTransform(previous);
    }
    geometry->Release();
}

// 图标字体不可用时的兜底画法，保证按钮不会变成一格空白。
void drawRepeatLegacy(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float radius,
                      ID2D1Brush* brush, int mode) {
    const float ring = radius * 0.76f;
    const float stroke = radius * 0.17f;
    if (mode == 3) {
        const float dx = radius * 0.80f;
        const float dy = radius * 0.52f;
        const D2D1_POINT_2F a0{center.x - dx, center.y + dy};
        const D2D1_POINT_2F a1{center.x + dx, center.y - dy};
        const D2D1_POINT_2F b0{center.x - dx, center.y - dy};
        const D2D1_POINT_2F b1{center.x + dx, center.y + dy};
        target->DrawLine(a0, a1, brush, stroke);
        target->DrawLine(b0, b1, brush, stroke);
        const float head = radius * 0.26f;
        target->DrawLine(a1, D2D1::Point2F(a1.x - head, a1.y - head * 0.55f), brush, stroke);
        target->DrawLine(a1, D2D1::Point2F(a1.x - head * 0.35f, a1.y + head * 0.75f), brush,
                         stroke);
        target->DrawLine(b1, D2D1::Point2F(b1.x - head, b1.y + head * 0.55f), brush, stroke);
        target->DrawLine(b1, D2D1::Point2F(b1.x - head * 0.35f, b1.y - head * 0.75f), brush,
                         stroke);
        return;
    }
    target->DrawEllipse(D2D1::Ellipse(center, ring, ring), brush, stroke);
    const D2D1_POINT_2F tip{center.x + ring * 0.06f, center.y - ring};
    target->DrawLine(tip, D2D1::Point2F(tip.x - ring * 0.34f, tip.y + ring * 0.02f), brush, stroke);
    target->DrawLine(tip, D2D1::Point2F(tip.x + ring * 0.02f, tip.y + ring * 0.34f), brush, stroke);
    if (mode == 1)
        target->FillEllipse(D2D1::Ellipse(center, radius * 0.13f, radius * 0.13f), brush);
}

} // namespace

void drawVolume(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float radius,
                ID2D1Brush* brush, int level) {
    if (!target || !brush || radius <= 0.0f)
        return;
    const float scale = radius * 1.3f;
    // 各档字形边界不同（喇叭 [-0.62,0.06]，一道波到 0.58，两道波/叉到 0.94），
    // 按档位平移使视觉中心对齐 center
    static constexpr float kCenterShift[4] = {-0.16f, 0.28f, 0.02f, -0.16f};
    const int lvl = level < 0 ? 0 : level > 3 ? 3 : level;
    const D2D1_POINT_2F c{center.x + kCenterShift[lvl] * scale, center.y};
    fillSpeaker(target, c, scale, brush);
    if (lvl <= 0) {
        // 静音：右侧画叉
        const float x0 = c.x + scale * 0.42f;
        const float y0 = c.y - scale * 0.30f;
        const float x1 = c.x + scale * 0.94f;
        const float y1 = c.y + scale * 0.30f;
        const float stroke = radius * 0.18f;
        target->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), brush, stroke);
        target->DrawLine(D2D1::Point2F(x0, y1), D2D1::Point2F(x1, y0), brush, stroke);
        const D2D1_POINT_2F endpoints[] = {
            D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1),
            D2D1::Point2F(x0, y1), D2D1::Point2F(x1, y0)};
        for (const auto point : endpoints)
            target->FillEllipse(D2D1::Ellipse(point, stroke * 0.5f, stroke * 0.5f), brush);
        return;
    }
    if (lvl >= 2)
        strokeWaveArc(target, c, scale, 0.52f, radius * 0.17f, brush);
    if (lvl >= 3)
        strokeWaveArc(target, c, scale, 0.88f, radius * 0.17f, brush);
}

void drawRepeat(ID2D1RenderTarget* target, const Geometry& geometry,
                const D2D1_POINT_2F& center, float radius, ID2D1Brush* brush, int mode) {
    if (!target || !brush || radius <= 0.0f)
        return;

    const int slot = (mode == 3) ? 2 : (mode == 2 ? 1 : 0); // All / One / Shuffle
    ID2D1PathGeometry* glyph = geometry.repeat[slot];
    const D2D1_RECT_F bounds = geometry.repeatBounds[slot];
    if (!glyph) {
        drawRepeatLegacy(target, center, radius, brush, mode);
        return;
    }

    const float glyphWidth = bounds.right - bounds.left;
    const float glyphHeight = bounds.bottom - bounds.top;
    if (glyphWidth <= 0.0f || glyphHeight <= 0.0f)
        return;

    // 三个图标在字体中原本按相同的 1em 宽度做光学平衡（Repeat 因上下箭头尖使
    // glyphHeight=1.0，而 Shuffle 的 glyphHeight=0.75）。按 glyphWidth 统一归一化，
    // 保证列表循环、单曲循环与随机播放在所有模式下视觉大小一致。
    const float scale = (radius * 1.75f) / glyphWidth;
    const float glyphCenterX = (bounds.left + bounds.right) * 0.5f;
    const float glyphCenterY = (bounds.top + bounds.bottom) * 0.5f;

    D2D1_MATRIX_3X2_F saved{};
    target->GetTransform(&saved);
    // 必须乘上已有变换：卡片/任务栏绘制带 DPI 与转场变换，直接覆盖会让图标逐帧漂移。
    target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                         D2D1::Matrix3x2F::Translation(center.x - glyphCenterX * scale,
                                                       center.y - glyphCenterY * scale) *
                         saved);
    target->FillGeometry(glyph, brush);
    // 图标字体是线性笔画，而上一首/播放/下一首是实心图块，等尺寸下会显得"细一档"。
    // 再描一圈同色轮廓把笔画加厚（strokeWidth 是 em 单位，会随 scale 一起放大），
    // 让这组按钮的视觉分量对得上；含镂空内孔的字形（如 Win11 单曲循环徽章）
    // 仅对外部箭头描边，避免侵蚀徽章内的数字 1。
    ID2D1PathGeometry* strokeGlyph =
        geometry.repeatHasCutout[slot] ? geometry.repeatStroke[slot] : glyph;
    if (strokeGlyph)
        target->DrawGeometry(strokeGlyph, brush, 0.045f);
    target->SetTransform(saved);
}

namespace {

void drawMusicNoteGlyph(ID2D1RenderTarget* target, ID2D1PathGeometry* glyph,
                        const D2D1_RECT_F& bounds, const D2D1_POINT_2F& center, float size,
                        ID2D1Brush* brush) {
    if (!target || !glyph || !brush || size <= 0.0f)
        return;
    const float glyphWidth = bounds.right - bounds.left;
    const float glyphHeight = bounds.bottom - bounds.top;
    const float extent = glyphWidth > glyphHeight ? glyphWidth : glyphHeight;
    if (extent <= 0.0f)
        return;

    const float scale = size / extent;
    const float glyphCenterX = (bounds.left + bounds.right) * 0.5f;
    const float glyphCenterY = (bounds.top + bounds.bottom) * 0.5f;

    // U+E8D6（双音符）左上方留空、双竖干与连杠集中在右侧，仅按几何包围盒居中会显得偏右偏下。
    // 按实测像素视觉质心做光学偏移校正（区分 Win11 Segoe Fluent Icons 窄高型与 Win10 MDL2 方形）。
    const bool narrowFluentGlyph = glyphWidth < glyphHeight * 0.92f;
    const float opticalOffsetX = (narrowFluentGlyph ? -0.060f : -0.025f) * size;
    const float opticalOffsetY = (narrowFluentGlyph ? -0.022f : -0.042f) * size;

    D2D1_MATRIX_3X2_F saved{};
    target->GetTransform(&saved);
    target->SetTransform(
        D2D1::Matrix3x2F::Scale(scale, scale) *
        D2D1::Matrix3x2F::Translation(center.x + opticalOffsetX - glyphCenterX * scale,
                                      center.y + opticalOffsetY - glyphCenterY * scale) *
        saved);
    target->FillGeometry(glyph, brush);
    target->SetTransform(saved);
}

// 极少数缺少图标字体的环境兜底：用细圆头线条画一个简约柔和的圆润单音符。
void drawMusicNoteFallback(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float size,
                           ID2D1Brush* brush) {
    const float stroke = size * 0.085f > 1.2f ? size * 0.085f : 1.2f;
    const float rx = size * 0.17f;
    const float ry = size * 0.13f;
    const D2D1_POINT_2F head{center.x - size * 0.10f, center.y + size * 0.24f};
    const float stemX = head.x + rx - stroke * 0.5f;
    const D2D1_POINT_2F top{stemX, center.y - size * 0.34f};
    target->DrawEllipse(D2D1::Ellipse(head, rx, ry), brush, stroke);
    target->DrawLine(D2D1::Point2F(stemX, head.y), top, brush, stroke);
    target->DrawLine(top, D2D1::Point2F(top.x + size * 0.28f, top.y + size * 0.14f), brush, stroke);
}

} // namespace

void drawMusicNote(ID2D1RenderTarget* target, const Geometry& geometry,
                   const D2D1_POINT_2F& center, float size, ID2D1Brush* brush) {
    if (!target || !brush || size <= 0.0f)
        return;
    if (geometry.musicNote) {
        drawMusicNoteGlyph(target, geometry.musicNote, geometry.musicNoteBounds, center, size,
                           brush);
        return;
    }
    drawMusicNote(target, center, size, brush);
}

void drawMusicNote(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float size,
                   ID2D1Brush* brush) {
    if (!target || !brush || size <= 0.0f)
        return;

    ID2D1Factory* factory = nullptr;
    target->GetFactory(&factory);
    ID2D1PathGeometry* glyph = nullptr;
    D2D1_RECT_F bounds{};
    if (factory) {
        IDWriteFactory* dwrite = nullptr;
        if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                          reinterpret_cast<IUnknown**>(&dwrite))) &&
            dwrite) {
            if (IDWriteFontFace* face = findIconFontFace(dwrite)) {
                buildGlyphGeometry(factory, face, kMusicNoteCodepoint, &glyph, &bounds);
                face->Release();
            }
            dwrite->Release();
        }
        factory->Release();
    }

    if (glyph) {
        drawMusicNoteGlyph(target, glyph, bounds, center, size, brush);
        glyph->Release();
        return;
    }
    drawMusicNoteFallback(target, center, size, brush);
}

void drawProgress(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float radius,
                  ID2D1Brush* brush) {
    if (!target || !brush || radius <= 0.0f)
        return;

    const float stroke = std::clamp(radius * 0.20f, 1.35f, 2.0f);
    const float ringR = std::max(2.0f, radius * 0.88f - stroke * 0.5f);
    target->DrawEllipse(D2D1::Ellipse(center, ringR, ringR), brush, stroke);

    const D2D1_POINT_2F minuteTip{center.x, center.y - ringR * 0.54f};
    const D2D1_POINT_2F hourTip{center.x + ringR * 0.42f, center.y + ringR * 0.24f};

    ID2D1Factory* factory = nullptr;
    target->GetFactory(&factory);
    ID2D1StrokeStyle* roundStyle = nullptr;
    if (factory) {
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        factory->CreateStrokeStyle(props, nullptr, 0, &roundStyle);
        factory->Release();
    }

    target->DrawLine(minuteTip, center, brush, stroke, roundStyle);
    target->DrawLine(center, hourTip, brush, stroke, roundStyle);
    if (roundStyle) {
        roundStyle->Release();
    } else {
        const float capR = stroke * 0.5f;
        target->FillEllipse(D2D1::Ellipse(minuteTip, capR, capR), brush);
        target->FillEllipse(D2D1::Ellipse(center, capR, capR), brush);
        target->FillEllipse(D2D1::Ellipse(hourTip, capR, capR), brush);
    }
}

void drawQueue(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float radius,
               ID2D1Brush* brush, bool active) {
    if (!target || !brush || radius <= 0.0f)
        return;
    const float halfW = radius * 0.90f;
    const float dy = radius * 0.56f;
    const float stroke = active ? std::max(1.85f, radius * 0.23f) : std::max(1.50f, radius * 0.19f);
    for (int i = -1; i <= 1; ++i) {
        const float y = center.y + static_cast<float>(i) * dy;
        const float left = center.x - halfW;
        const float right = center.x + (i == 1 && active ? halfW * 0.68f : halfW);
        target->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(left, y - stroke * 0.5f, right, y + stroke * 0.5f),
                              stroke * 0.5f, stroke * 0.5f),
            brush);
    }
}

void drawHeart(ID2D1RenderTarget* target, const Geometry& geometry,
               const D2D1_POINT_2F& center, float radius, ID2D1Brush* brush, bool filled) {
    if (!target || !brush || radius <= 0.0f)
        return;
    const int slot = filled ? 1 : 0;
    ID2D1PathGeometry* glyph = geometry.heart[slot];
    const D2D1_RECT_F bounds = geometry.heartBounds[slot];
    if (!glyph) {
        drawHeart(target, center, radius, brush, filled);
        return;
    }
    const float glyphWidth = bounds.right - bounds.left;
    const float glyphHeight = bounds.bottom - bounds.top;
    if (glyphWidth <= 0.0f || glyphHeight <= 0.0f) {
        drawHeart(target, center, radius, brush, filled);
        return;
    }
    const float extent = glyphWidth > glyphHeight ? glyphWidth : glyphHeight;
    const float scale = (radius * 1.85f) / extent;
    const float glyphCenterX = (bounds.left + bounds.right) * 0.5f;
    const float glyphCenterY = (bounds.top + bounds.bottom) * 0.5f;

    D2D1_MATRIX_3X2_F saved{};
    target->GetTransform(&saved);
    target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                         D2D1::Matrix3x2F::Translation(center.x - glyphCenterX * scale,
                                                       center.y - glyphCenterY * scale) *
                         saved);
    target->FillGeometry(glyph, brush);
    if (!filled)
        target->DrawGeometry(glyph, brush, 0.045f);
    target->SetTransform(saved);
}

void drawHeart(ID2D1RenderTarget* target, const D2D1_POINT_2F& center, float radius,
               ID2D1Brush* brush, bool filled) {
    if (!target || !brush || radius <= 0.0f)
        return;
    ID2D1Factory* factory = nullptr;
    target->GetFactory(&factory);
    if (!factory)
        return;
    ID2D1PathGeometry* path = nullptr;
    const HRESULT created = factory->CreatePathGeometry(&path);
    if (FAILED(created) || !path) {
        factory->Release();
        return;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(path->Open(&sink)) && sink) {
        const float cx = center.x;
        const float cy = center.y + radius * 0.04f;
        const float r = radius;
        const D2D1_POINT_2F bottom = D2D1::Point2F(cx, cy + r * 0.78f);
        const D2D1_POINT_2F topDip = D2D1::Point2F(cx, cy - r * 0.42f);
        sink->BeginFigure(bottom, filled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(cx - r * 0.95f, cy + r * 0.22f),
            D2D1::Point2F(cx - r * 0.95f, cy - r * 0.88f),
            topDip));
        sink->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(cx + r * 0.95f, cy - r * 0.88f),
            D2D1::Point2F(cx + r * 0.95f, cy + r * 0.22f),
            bottom));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) {
            if (filled) {
                target->FillGeometry(path, brush);
            } else {
                ID2D1StrokeStyle* style = nullptr;
                factory->CreateStrokeStyle(
                    D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                    nullptr, 0, &style);
                target->DrawGeometry(path, brush, std::max(1.35f, r * 0.16f), style);
                if (style)
                    style->Release();
            }
        }
        sink->Release();
    }
    path->Release();
    factory->Release();
}

} // namespace media_control
