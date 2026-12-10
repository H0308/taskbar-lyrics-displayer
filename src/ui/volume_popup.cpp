#include "volume_popup.h"
#include "ui/font_sizes.h"

#include "ui/app_volume_list.h"
#include "fluent_theme.h"
#include "graphics/composition_renderer.h"
#include "media_control_icons.h"
#include "logging/runtime_logger.h"
#include "util/com_release.h"

#include <d2d1.h>
#include <dwrite.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr wchar_t kWndClassName[] = L"QQMusicLyricVolumePopup";
constexpr UINT_PTR kHideTimer = 1;
constexpr UINT kHideDelayMs = 160;

// 主体为 248 × 52 DIP；支持原生 Acrylic 时由 DWM 绘制材质与圆角，否则自绘圆角卡片。
constexpr float kWidthDip = 248.0f;
constexpr float kHeightDip = 52.0f;
constexpr float kFallbackCornerDip = fluent::metrics::cardRadius;
constexpr float kIconCenterDip = 26.0f;
constexpr float kTrackLeftDip = 52.0f;
constexpr float kTrackRightDip = 184.0f;
constexpr float kTextLeftDip = 200.0f;
constexpr float kTextRightDip = 236.0f;
constexpr float kKnobRadiusDip = 7.5f;
constexpr float kTrackHitPaddingDip = kKnobRadiusDip;
constexpr float kTrackHalfHitDip = 14.0f;

// 其他应用列表：分隔线下方为“其他应用”标题，每行上方是应用名，下方是与当前播放器对齐的滑块。
constexpr float kListCaptionTopDip = kHeightDip;
constexpr float kListCaptionHeightDip = 24.0f;
constexpr float kListTopDip = kListCaptionTopDip + kListCaptionHeightDip;
constexpr float kRowHeightDip = 44.0f;
constexpr float kRowNameTopDip = 4.0f;
constexpr float kRowNameBottomDip = 22.0f;
constexpr float kRowTrackCenterDip = 31.0f;
constexpr float kRowTrackHalfHitDip = 10.0f;
constexpr float kRowIconSizeDip = 20.0f;
constexpr float kRowIconHalfHitDip = 14.0f;
constexpr float kListBottomPaddingDip = 6.0f;
constexpr size_t kMaxVisibleRows = 5;
constexpr float kScrollBarRightDip = 4.0f;
constexpr float kScrollBarWidthDip = 3.0f;

} // namespace

struct VolumePopup::Impl {
    HINSTANCE inst = nullptr;
    HWND hwnd = nullptr;
    UINT dpi = 96;

    bool visible = false;
    bool nativeAcrylic = false;
    bool anchorHover = false;
    bool popupHover = false;
    bool dragging = false;     // 正在拖动当前播放器滑块
    bool hoverSlider = false;  // 悬停在当前播放器滑块上
    int otherDragRow = -1;     // 正在拖动的其他应用行
    int hoverOtherRow = -1;    // 悬停滑块所在的其他应用行

    int percent = 0;
    bool muted = false;
    bool available = false;
    uint64_t requestRevision = 0;
    std::function<void(AppVolumeRequest)> onChange;

    AppVolumeList others;
    std::function<void(OtherAppVolumeRequest)> onOtherChange;
    float listScroll = 0.0f;
    RECT anchorRect{};
    bool anchorVertical = false;
    bool anchorOnRight = false;
    bool hasAnchor = false;

    CompositionRenderer renderer;
    uint64_t resourceGeneration = 0;
    ID2D1SolidColorBrush* brushBg = nullptr;
    ID2D1SolidColorBrush* brushStroke = nullptr;
    ID2D1SolidColorBrush* brushText = nullptr;
    ID2D1SolidColorBrush* brushSecondary = nullptr;
    ID2D1SolidColorBrush* brushTrack = nullptr;
    ID2D1SolidColorBrush* brushAccent = nullptr;
    ID2D1SolidColorBrush* brushKnob = nullptr;
    IDWriteTextFormat* fmtValue = nullptr;
    IDWriteTextFormat* fmtName = nullptr;
    // 应用图标位图按像素缓冲复用，随设备代次与绘制资源一起释放。
    std::vector<std::pair<std::shared_ptr<const std::vector<uint8_t>>,
                          Microsoft::WRL::ComPtr<ID2D1Bitmap>>> iconCache;
    uint64_t fontRevision = 0;
    bool cachedDark = false;
    COLORREF cachedAccent = 0;

    float scale() const { return static_cast<float>(dpi) / 96.0f; }
    float dip(int px) const { return static_cast<float>(px) / scale(); }

    void releaseDrawingResources() {
        releaseCom(brushBg);
        releaseCom(brushStroke);
        releaseCom(brushText);
        releaseCom(brushSecondary);
        releaseCom(brushTrack);
        releaseCom(brushAccent);
        releaseCom(brushKnob);
        releaseCom(fmtValue);
        releaseCom(fmtName);
        iconCache.clear();
        resourceGeneration = 0;
    }

    void releaseResources() {
        releaseDrawingResources();
        renderer.discard();
    }

    bool syncBackdrop() {
        if (!hwnd)
            return false;
        const bool acrylic = fluent::applyAcrylicBackdrop(hwnd);
        const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        const LONG_PTR desiredStyle = acrylic ? (style | WS_THICKFRAME) : (style & ~WS_THICKFRAME);
        if (desiredStyle != style) {
            SetWindowLongPtrW(hwnd, GWL_STYLE, desiredStyle);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                             SWP_FRAMECHANGED);
        }
        nativeAcrylic = acrylic;
        return acrylic;
    }

    void updateBrushColors(bool dark, COLORREF accent) {
        const auto& p = fluent::palette(fluent::ThemeTarget::Window);
        if (brushBg)
            brushBg->SetColor(p.windowBg);
        if (brushStroke)
            brushStroke->SetColor(p.controlStroke);
        if (brushText)
            brushText->SetColor(p.text);
        if (brushSecondary)
            brushSecondary->SetColor(p.textSecondary);
        if (brushTrack)
            brushTrack->SetColor(p.text);
        if (brushAccent)
            brushAccent->SetColor(p.accent);
        cachedDark = dark;
        cachedAccent = accent;
    }

    bool ensureResources() {
        const auto revision = fluent::uiFontRevision();
        const bool dark = fluent::isDarkMode(fluent::ThemeTarget::Window);
        const COLORREF accent = fluent::accentColor();
        if (resourceGeneration == renderer.deviceGeneration() && fmtValue &&
            fmtName && fontRevision == revision) {
            if (dark != cachedDark || accent != cachedAccent)
                updateBrushColors(dark, accent);
            return true;
        }
        releaseDrawingResources();
        auto* rt = renderer.renderTarget();
        if (!rt || !renderer.dwrite())
            return false;
        const auto& p = fluent::palette(fluent::ThemeTarget::Window);
        if (FAILED(rt->CreateSolidColorBrush(p.windowBg, &brushBg)) ||
            FAILED(rt->CreateSolidColorBrush(p.controlStroke, &brushStroke)) ||
            FAILED(rt->CreateSolidColorBrush(p.text, &brushText)) ||
            FAILED(rt->CreateSolidColorBrush(p.textSecondary, &brushSecondary)) ||
            FAILED(rt->CreateSolidColorBrush(p.text, &brushTrack)) ||
            FAILED(rt->CreateSolidColorBrush(p.accent, &brushAccent)) ||
            FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brushKnob))) {
            releaseDrawingResources();
            return false;
        }
        if (FAILED(fluent::createUiTextFormat(renderer.dwrite(), fluent::font_sizes::body,
                                              DWRITE_FONT_WEIGHT_NORMAL, &fmtValue))) {
            releaseDrawingResources();
            return false;
        }
        fmtValue->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        fmtValue->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fluent::applyUiFontFallback(fmtValue);
        if (FAILED(fluent::createUiTextFormat(renderer.dwrite(), fluent::font_sizes::caption,
                                              DWRITE_FONT_WEIGHT_NORMAL, &fmtName))) {
            releaseDrawingResources();
            return false;
        }
        fmtName->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmtName->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        {
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            IDWriteInlineObject* ellipsis = nullptr;
            if (SUCCEEDED(renderer.dwrite()->CreateEllipsisTrimmingSign(fmtName, &ellipsis)))
                fmtName->SetTrimming(&trimming, ellipsis);
            releaseCom(ellipsis);
        }
        fluent::applyUiFontFallback(fmtName);
        resourceGeneration = renderer.deviceGeneration();
        fontRevision = revision;
        cachedDark = dark;
        cachedAccent = accent;
        return true;
    }

    int percentAt(float xDip) const {
        const float fraction = std::clamp(
            (xDip - kTrackLeftDip) / (kTrackRightDip - kTrackLeftDip), 0.0f, 1.0f);
        return static_cast<int>(std::lround(fraction * 100.0f));
    }

    bool hitSlider(float xDip, float yDip) const {
        const float cy = kHeightDip * 0.5f;
        return xDip >= kTrackLeftDip - kTrackHitPaddingDip &&
               xDip <= kTrackRightDip + kTrackHitPaddingDip &&
               std::fabs(yDip - cy) <= kTrackHalfHitDip;
    }

    bool applyPercent(int next) {
        next = std::clamp(next, 0, 100);
        if (next == percent && !muted)
            return false;
        percent = next;
        muted = false; // 调整音量即解除静音（控制器侧同样处理）
        const auto request = AppVolumeRequest::create(percent);
        requestRevision = request.revision;
        render();
        if (onChange)
            onChange(request);
        return true;
    }

    // ---- 其他应用列表几何（DIP，窗口客户区坐标）----
    bool listShown() const { return others.enabled() && !others.empty(); }
    size_t visibleRowCount() const { return std::min(others.rows().size(), kMaxVisibleRows); }
    float listBottom() const {
        return kListTopDip + kRowHeightDip * static_cast<float>(visibleRowCount());
    }
    float popupHeightDip() const {
        return listShown() ? listBottom() + kListBottomPaddingDip : kHeightDip;
    }
    float maxListScroll() const {
        return kRowHeightDip *
               static_cast<float>(others.rows().size() - visibleRowCount());
    }
    float rowTop(size_t index) const {
        return kListTopDip + kRowHeightDip * static_cast<float>(index) - listScroll;
    }
    bool inList(float yDip) const {
        return listShown() && yDip >= kListTopDip && yDip < listBottom();
    }
    int rowAt(float yDip) const {
        if (!inList(yDip))
            return -1;
        const auto index =
            static_cast<size_t>(std::floor((yDip - kListTopDip + listScroll) / kRowHeightDip));
        return index < others.rows().size() ? static_cast<int>(index) : -1;
    }
    int hitOtherSlider(float xDip, float yDip) const {
        const int row = rowAt(yDip);
        if (row < 0 || !others.rows()[static_cast<size_t>(row)].present)
            return -1;
        const float cy = rowTop(static_cast<size_t>(row)) + kRowTrackCenterDip;
        return xDip >= kTrackLeftDip - kTrackHitPaddingDip &&
                       xDip <= kTrackRightDip + kTrackHitPaddingDip &&
                       std::fabs(yDip - cy) <= kRowTrackHalfHitDip
                   ? row
                   : -1;
    }
    int hitOtherIcon(float xDip, float yDip) const {
        const int row = rowAt(yDip);
        if (row < 0 || !others.rows()[static_cast<size_t>(row)].present)
            return -1;
        const float cy = rowTop(static_cast<size_t>(row)) + kRowHeightDip * 0.5f;
        return std::fabs(xDip - kIconCenterDip) <= kRowIconHalfHitDip &&
                       std::fabs(yDip - cy) <= kRowIconHalfHitDip
                   ? row
                   : -1;
    }
    bool anyDragging() const { return dragging || otherDragRow >= 0; }

    void clampListScroll() {
        listScroll = std::clamp(listScroll, 0.0f, std::max(0.0f, maxListScroll()));
    }

    void applyOtherPercent(int row, int next) {
        if (row < 0)
            return;
        const auto request = others.setPercent(static_cast<size_t>(row), next);
        if (!request)
            return;
        render();
        if (onOtherChange)
            onOtherChange(*request);
    }

    void toggleOtherMuted(int row) {
        if (row < 0)
            return;
        const auto request = others.toggleMuted(static_cast<size_t>(row));
        if (!request)
            return;
        render();
        if (onOtherChange)
            onOtherChange(*request);
    }

    void cancelOtherDragIfGone() {
        if (otherDragRow < 0)
            return;
        const auto& rows = others.rows();
        if (static_cast<size_t>(otherDragRow) < rows.size() &&
            rows[static_cast<size_t>(otherDragRow)].present)
            return;
        otherDragRow = -1;
        if (hwnd && GetCapture() == hwnd)
            ReleaseCapture();
    }

    // 指针停留在浮窗上或拖动期间冻结列表顺序与行数；解冻后可能改变行数，需要重新定位。
    void syncListFrozen() {
        if (!others.setFrozen(popupHover || anyDragging()))
            return;
        hoverOtherRow = -1;
        clampListScroll();
        if (visible) {
            placeWindow();
            render();
        }
    }

    void setMixer(const AudioMixerState& state) {
        if (!others.apply(state))
            return;
        cancelOtherDragIfGone();
        clampListScroll();
        if (hoverOtherRow >= static_cast<int>(others.rows().size()))
            hoverOtherRow = -1;
        if (visible) {
            placeWindow();
            render();
        }
    }

    ID2D1Bitmap* iconBitmap(const OtherAppVolume& app,
                            std::vector<std::pair<std::shared_ptr<const std::vector<uint8_t>>,
                                                  Microsoft::WRL::ComPtr<ID2D1Bitmap>>>& used) {
        if (!app.iconPixels || app.iconPixels->empty() || app.iconWidth == 0 ||
            app.iconHeight == 0 ||
            app.iconPixels->size() < static_cast<size_t>(app.iconWidth) * app.iconHeight * 4)
            return nullptr;
        for (auto& entry : used) {
            if (entry.first == app.iconPixels)
                return entry.second.Get();
        }
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        for (auto& entry : iconCache) {
            if (entry.first == app.iconPixels) {
                bitmap = entry.second;
                break;
            }
        }
        if (!bitmap) {
            auto* rt = renderer.renderTarget();
            const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(
                DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            if (!rt || FAILED(rt->CreateBitmap(D2D1::SizeU(app.iconWidth, app.iconHeight),
                                               app.iconPixels->data(), app.iconWidth * 4,
                                               &props, &bitmap)))
                return nullptr;
        }
        used.emplace_back(app.iconPixels, bitmap);
        return bitmap.Get();
    }

    void drawSliderTrack(ID2D1RenderTarget* rt, float cy, int value, bool enabled, bool mutedValue,
                         bool hovered, bool active, bool dark) {
        const float trackTop = cy - 2.0f;
        const float trackBottom = cy + 2.0f;
        brushTrack->SetOpacity(!enabled ? 0.18f :
            dark ? (hovered || active ? 0.65f : 0.55f) :
                   (hovered || active ? 0.38f : 0.30f));
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(kTrackLeftDip, trackTop, kTrackRightDip,
                                          trackBottom),
                              2.0f, 2.0f),
            brushTrack);
        const float fillRight = kTrackLeftDip + (kTrackRightDip - kTrackLeftDip) *
                                                    (std::clamp(value, 0, 100) / 100.0f);
        if (enabled && !mutedValue && fillRight > kTrackLeftDip) {
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(kTrackLeftDip, trackTop, fillRight,
                                              trackBottom),
                                  2.0f, 2.0f),
                brushAccent);
        }
        if (enabled) {
            const auto center = D2D1::Point2F(fillRight, cy);
            rt->FillEllipse(D2D1::Ellipse(center, kKnobRadiusDip, kKnobRadiusDip), brushKnob);
            if (!nativeAcrylic && !dark) {
                rt->DrawEllipse(D2D1::Ellipse(center, kKnobRadiusDip, kKnobRadiusDip),
                                brushStroke, 1.0f / scale());
            }
            const float innerRadius = active ? 3.0f : hovered ? 4.5f : 3.8f;
            rt->FillEllipse(D2D1::Ellipse(center, innerRadius, innerRadius), brushAccent);
        }
    }

    void drawOtherList(ID2D1RenderTarget* rt, float w, bool dark) {
        const float strokeWidth = 1.0f / scale();
        brushSecondary->SetOpacity(0.35f);
        rt->DrawLine(D2D1::Point2F(12.0f, kListCaptionTopDip),
                     D2D1::Point2F(w - 12.0f, kListCaptionTopDip), brushSecondary, strokeWidth);
        brushSecondary->SetOpacity(1.0f);
        static constexpr wchar_t kCaption[] = L"其他应用";
        rt->DrawTextW(kCaption, static_cast<UINT32>(wcslen(kCaption)), fmtName,
                      D2D1::RectF(16.0f, kListCaptionTopDip + 4.0f, w - 16.0f, kListTopDip),
                      brushSecondary, D2D1_DRAW_TEXT_OPTIONS_CLIP);

        rt->PushAxisAlignedClip(D2D1::RectF(0.0f, kListTopDip, w, listBottom()),
                                D2D1_ANTIALIAS_MODE_ALIASED);
        decltype(iconCache) usedIcons;
        const auto& rows = others.rows();
        for (size_t i = 0; i < rows.size(); ++i) {
            const float top = rowTop(i);
            if (top + kRowHeightDip <= kListTopDip || top >= listBottom())
                continue;
            const auto& row = rows[i];
            const bool enabled = row.present;
            const float cy = top + kRowHeightDip * 0.5f;
            const float iconOpacity = !enabled || row.app.muted ? 0.45f : 1.0f;
            if (auto* bitmap = iconBitmap(row.app, usedIcons)) {
                const float half = kRowIconSizeDip * 0.5f;
                rt->DrawBitmap(bitmap,
                               D2D1::RectF(kIconCenterDip - half, cy - half,
                                           kIconCenterDip + half, cy + half),
                               iconOpacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else {
                brushSecondary->SetOpacity(iconOpacity);
                media_control::drawVolume(rt, D2D1::Point2F(kIconCenterDip, cy), 6.0f,
                                          brushSecondary, row.app.muted ? 0 : 3);
                brushSecondary->SetOpacity(1.0f);
            }
            rt->DrawTextW(row.app.name.c_str(), static_cast<UINT32>(row.app.name.size()),
                          fmtName,
                          D2D1::RectF(kTrackLeftDip - 2.0f, top + kRowNameTopDip,
                                      kTextRightDip, top + kRowNameBottomDip),
                          enabled && row.app.active ? brushText : brushSecondary,
                          D2D1_DRAW_TEXT_OPTIONS_CLIP);
            const float trackCy = top + kRowTrackCenterDip;
            drawSliderTrack(rt, trackCy, row.app.percent, enabled, row.app.muted,
                            hoverOtherRow == static_cast<int>(i),
                            otherDragRow == static_cast<int>(i), dark);
            const std::wstring text = !enabled         ? L"--"
                                      : row.app.muted ? L"静音"
                                                      : std::to_wstring(row.app.percent);
            rt->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmtValue,
                          D2D1::RectF(kTextLeftDip - 8.0f, trackCy - 11.0f, kTextRightDip,
                                      trackCy + 11.0f),
                          enabled && !row.app.muted ? brushText : brushSecondary,
                          D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        iconCache = std::move(usedIcons);
        rt->PopAxisAlignedClip();

        const float maxScroll = maxListScroll();
        if (maxScroll > 0.0f) {
            const float viewport = listBottom() - kListTopDip;
            const float content = viewport + maxScroll;
            const float thumbHeight = std::max(16.0f, viewport * viewport / content);
            const float thumbTop =
                kListTopDip + (viewport - thumbHeight) * (listScroll / maxScroll);
            const float right = w - kScrollBarRightDip;
            brushSecondary->SetOpacity(0.45f);
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(right - kScrollBarWidthDip, thumbTop, right,
                                              thumbTop + thumbHeight),
                                  1.5f, 1.5f),
                brushSecondary);
            brushSecondary->SetOpacity(1.0f);
        }
    }

    bool render() {
        if (!hwnd)
            return false;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int pxW = rc.right - rc.left;
        const int pxH = rc.bottom - rc.top;
        if (pxW <= 0 || pxH <= 0)
            return false;
        renderer.setDpi(dpi);
        if (!renderer.bind(hwnd, pxW, pxH))
            return false;
        if (!ensureResources()) {
            releaseResources();
            return false;
        }

        auto* rt = renderer.renderTarget();
        const float w = dip(pxW);
        const float h = dip(pxH);
        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

        // 启用原生 Acrylic 时保留透明底面；Windows 10 等不支持的环境自绘圆角卡片与描边。
        const bool dark = fluent::isDarkMode(fluent::ThemeTarget::Window);
        if (!nativeAcrylic) {
            const float strokeWidth = 1.0f / scale();
            const float inset = strokeWidth * 0.5f;
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(0.0f, 0.0f, w, h),
                                  kFallbackCornerDip, kFallbackCornerDip),
                brushBg);
            rt->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(inset, inset, w - inset, h - inset),
                                  kFallbackCornerDip, kFallbackCornerDip),
                brushStroke, strokeWidth);
        }

        // 首行为当前播放器：音量图标、滑块与数值固定在顶部 kHeightDip 高度内。
        const float headerCy = kHeightDip * 0.5f;
        const int level = !available || muted ? 0
                                              : percent == 0 ? 1
                                                             : percent < 50 ? 2 : 3;
        media_control::drawVolume(rt, D2D1::Point2F(kIconCenterDip, headerCy), 7.0f,
                                  available ? brushText : brushSecondary, level);

        // 细轨道与圆形滑块共用同一音量位置，交互热区覆盖两端的圆钮。
        drawSliderTrack(rt, headerCy, percent, available, muted, hoverSlider, dragging, dark);
        // 固定宽度数值区，只显示音量值，不附加百分号。
        std::wstring text = available ? std::to_wstring(percent) : L"--";
        rt->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmtValue,
                      D2D1::RectF(kTextLeftDip, 0.0f, kTextRightDip, kHeightDip),
                      available ? brushText : brushSecondary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (listShown())
            drawOtherList(rt, w, dark);
        else
            iconCache.clear();

        HRESULT hr = rt->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) {
            releaseResources();
            return false;
        }
        if (FAILED(hr)) {
            releaseResources();
            return false;
        }
        if (!renderer.present()) {
            releaseResources();
            return false;
        }
        return true;
    }

    void scheduleHide() {
        if (!hwnd || !visible || anchorHover || popupHover || anyDragging())
            return;
        SetTimer(hwnd, kHideTimer, kHideDelayMs, nullptr);
    }

    void showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight) {
        if (!hwnd)
            return;
        if (!visible)
            syncBackdrop();
        KillTimer(hwnd, kHideTimer);
        this->anchorRect = anchorRect;
        anchorVertical = verticalTaskbar;
        anchorOnRight = popupOnRight;
        hasAnchor = true;
        placeWindow();
        if (!visible) {
            if (!render())
                return;
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            visible = true;
            runtime_log::writef(
                L"[action][volume-popup] shown percent=%d available=%d others=%zu", percent,
                available ? 1 : 0, listShown() ? others.rows().size() : static_cast<size_t>(0));
        }
    }

    // 按最近一次锚点与当前行数定位；列表行数变化时也走这里调整高度。
    void placeWindow() {
        if (!hwnd || !hasAnchor)
            return;
        bool popupOnRight = anchorOnRight;
        const float s = scale();
        const int popupW = static_cast<int>(std::lround(kWidthDip * s));
        const int popupH = static_cast<int>(std::lround(popupHeightDip() * s));
        const int gap = static_cast<int>(std::lround(6.0f * s));

        HMONITOR monitor = MonitorFromRect(&anchorRect, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        GetMonitorInfoW(monitor, &info);
        const RECT work = info.rcWork;

        int x = 0;
        int y = 0;
        if (anchorVertical) {
            x = popupOnRight ? anchorRect.right + gap : anchorRect.left - gap - popupW;
            if (popupOnRight && x + popupW > work.right) {
                popupOnRight = false;
                x = anchorRect.left - gap - popupW;
            } else if (!popupOnRight && x < work.left) {
                popupOnRight = true;
                x = anchorRect.right + gap;
            }
            x = std::clamp(x, static_cast<int>(work.left),
                           std::max(static_cast<int>(work.left),
                                    static_cast<int>(work.right) - popupW));
            const int anchorCenterY = (anchorRect.top + anchorRect.bottom) / 2;
            y = anchorCenterY - popupH / 2;
            y = std::clamp(y, static_cast<int>(work.top),
                           std::max(static_cast<int>(work.top),
                                    static_cast<int>(work.bottom) - popupH));
        } else {
            const int anchorCenterX = (anchorRect.left + anchorRect.right) / 2;
            x = anchorCenterX - popupW / 2;
            x = std::clamp(x, static_cast<int>(work.left),
                           std::max(static_cast<int>(work.left),
                                    static_cast<int>(work.right) - popupW));
            y = anchorRect.top - gap - popupH;
            if (y < work.top)
                y = anchorRect.bottom + gap;
        }
        SetWindowPos(hwnd, HWND_TOPMOST, x, y, popupW, popupH,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    void hide() {
        if (!hwnd)
            return;
        KillTimer(hwnd, kHideTimer);
        dragging = false;
        hoverSlider = false;
        otherDragRow = -1;
        hoverOtherRow = -1;
        popupHover = false;
        others.reset();
        listScroll = 0.0f;
        if (visible) {
            visible = false;
            ShowWindow(hwnd, SW_HIDE);
            runtime_log::writef(L"[action][volume-popup] hidden");
        }
        if (GetCapture() == hwnd)
            ReleaseCapture();
    }

    void trackMouseLeave() {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
    }

    LRESULT handle(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CREATE:
            return 0;
        case WM_NCCALCSIZE:
            if (wp)
                return 0; // 保留系统边框样式供 DWM 绘制圆角和阴影，客户区占满窗口。
            break;
        case WM_NCHITTEST:
            return HTCLIENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_MOUSEMOVE: {
            const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            RECT client{};
            GetClientRect(hwnd, &client);
            popupHover = PtInRect(&client, point) != FALSE;
            if (popupHover || anyDragging())
                KillTimer(hwnd, kHideTimer);
            if (popupHover)
                trackMouseLeave();
            syncListFrozen();
            const float x = dip(GET_X_LPARAM(lp));
            const float y = dip(GET_Y_LPARAM(lp));
            if (dragging) {
                applyPercent(percentAt(x));
            } else if (otherDragRow >= 0) {
                applyOtherPercent(otherDragRow, percentAt(x));
            } else {
                const bool hover = available && hitSlider(x, y);
                const int otherHover = hitOtherSlider(x, y);
                if (hover != hoverSlider || otherHover != hoverOtherRow) {
                    hoverSlider = hover;
                    hoverOtherRow = otherHover;
                    render();
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            popupHover = false;
            hoverSlider = false;
            hoverOtherRow = -1;
            syncListFrozen();
            if (visible)
                render();
            scheduleHide();
            return 0;
        case WM_LBUTTONDOWN: {
            const float x = dip(GET_X_LPARAM(lp));
            const float y = dip(GET_Y_LPARAM(lp));
            if (available && hitSlider(x, y)) {
                KillTimer(hwnd, kHideTimer);
                dragging = true;
                SetCapture(hwnd);
                if (!applyPercent(percentAt(x)))
                    render();
                return 0;
            }
            if (const int row = hitOtherSlider(x, y); row >= 0) {
                KillTimer(hwnd, kHideTimer);
                otherDragRow = row;
                syncListFrozen();
                SetCapture(hwnd);
                const auto before = others.rows()[static_cast<size_t>(row)].app.percent;
                applyOtherPercent(row, percentAt(x));
                if (others.rows()[static_cast<size_t>(row)].app.percent == before)
                    render();
                return 0;
            }
            toggleOtherMuted(hitOtherIcon(x, y));
            return 0;
        }
        case WM_LBUTTONUP:
            if (dragging) {
                dragging = false;
                if (GetCapture() == hwnd)
                    ReleaseCapture();
                if (!applyPercent(percentAt(dip(GET_X_LPARAM(lp)))))
                    render();
                syncListFrozen();
                scheduleHide();
            } else if (otherDragRow >= 0) {
                const int row = otherDragRow;
                applyOtherPercent(row, percentAt(dip(GET_X_LPARAM(lp))));
                otherDragRow = -1;
                if (GetCapture() == hwnd)
                    ReleaseCapture();
                render();
                syncListFrozen();
                scheduleHide();
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (anyDragging()) {
                dragging = false;
                otherDragRow = -1;
                if (visible)
                    render();
                syncListFrozen();
                scheduleHide();
            }
            return 0;
        case WM_MOUSEWHEEL: {
            const int steps = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
            if (steps == 0)
                return 0;
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &point);
            const float x = dip(point.x);
            const float y = dip(point.y);
            if (inList(y)) {
                // 列表内：滑块与数值列调整该行音量；图标与名称列在可滚动时滚动列表。
                const int row = rowAt(y);
                const bool sliderColumn = x >= kTrackLeftDip - kTrackHitPaddingDip;
                if (maxListScroll() > 0.0f && !sliderColumn) {
                    listScroll -= static_cast<float>(steps) * kRowHeightDip;
                    clampListScroll();
                    hoverOtherRow = hitOtherSlider(x, y);
                    render();
                } else if (row >= 0) {
                    applyOtherPercent(
                        row, others.rows()[static_cast<size_t>(row)].app.percent + steps * 2);
                }
                return 0;
            }
            if (available && y < kHeightDip)
                applyPercent(percent + steps * 2);
            return 0;
        }
        case WM_TIMER:
            if (wp == kHideTimer) {
                KillTimer(hwnd, kHideTimer);
                if (!anchorHover && !popupHover && !anyDragging())
                    hide();
            }
            return 0;
        case WM_DPICHANGED: {
            dpi = GetDpiForWindow(hwnd);
            releaseResources();
            const auto* suggested = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                static_cast<int>(std::lround(kWidthDip * scale())),
                static_cast<int>(std::lround(popupHeightDip() * scale())),
                SWP_NOACTIVATE | SWP_NOZORDER);
            if (visible)
                render();
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_DWMCOMPOSITIONCHANGED: {
            const bool prevAcrylic = nativeAcrylic;
            syncBackdrop();
            if (prevAcrylic != nativeAcrylic) {
                runtime_log::writef(L"[volume-popup] backdrop mode changed acrylic=%d",
                                    nativeAcrylic ? 1 : 0);
            }
            if (visible)
                render();
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            render();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            hide();
            return 0;
        case WM_DESTROY:
            KillTimer(h, kHideTimer);
            releaseResources();
            renderer.releaseAll();
            hwnd = nullptr;
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            hwnd = nullptr;
            break;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    static LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        Impl* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<Impl*>(cs->lpCreateParams);
            self->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        }
        if (self)
            return self->handle(h, msg, wp, lp);
        return DefWindowProcW(h, msg, wp, lp);
    }
};

VolumePopup::VolumePopup() : impl_(std::make_unique<Impl>()) {}

VolumePopup::~VolumePopup() {
    destroy();
}

bool VolumePopup::create(HINSTANCE inst) {
    if (impl_->hwnd)
        return true;
    impl_->inst = inst;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = Impl::wndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kWndClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    const DWORD exStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW |
                          WS_EX_NOACTIVATE | WS_EX_TOPMOST;
    impl_->hwnd = CreateWindowExW(exStyle, kWndClassName, L"QQMusicLyricVolumePopup",
                                  WS_POPUP | WS_THICKFRAME, 0, 0, 1, 1, nullptr, nullptr, inst,
                                  impl_.get());
    if (!impl_->hwnd)
        return false;
    impl_->dpi = GetDpiForWindow(impl_->hwnd);
    if (impl_->dpi == 0)
        impl_->dpi = GetDpiForSystem();
    if (!impl_->syncBackdrop())
        runtime_log::writef(L"[volume-popup] native Acrylic unavailable, using fallback surface");
    if (!impl_->renderer.initialize()) {
        runtime_log::writef(L"[volume-popup] renderer initialization failed");
        destroy();
        return false;
    }
    return true;
}

void VolumePopup::destroy() {
    if (!impl_)
        return;
    impl_->hide();
    if (impl_->hwnd)
        DestroyWindow(impl_->hwnd);
    impl_->renderer.releaseAll();
}

void VolumePopup::setVolume(const AppVolumeState& state) {
    if (state.available && state.requestRevision < impl_->requestRevision)
        return;
    const bool changed = state.percent != impl_->percent || state.muted != impl_->muted ||
                         state.available != impl_->available;
    impl_->percent = std::clamp(state.percent, 0, 100);
    impl_->muted = state.muted;
    impl_->available = state.available;
    impl_->requestRevision = state.requestRevision;
    if (!state.available && impl_->dragging) {
        impl_->dragging = false;
        if (impl_->hwnd && GetCapture() == impl_->hwnd)
            ReleaseCapture();
    }
    if (changed && impl_->visible)
        impl_->render();
}

void VolumePopup::setCallback(std::function<void(AppVolumeRequest)> cb) {
    impl_->onChange = std::move(cb);
}

void VolumePopup::setMixer(const AudioMixerState& state) {
    impl_->setMixer(state);
}

void VolumePopup::setOtherCallback(std::function<void(OtherAppVolumeRequest)> cb) {
    impl_->onOtherChange = std::move(cb);
}

void VolumePopup::showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight) {
    impl_->showNear(anchorRect, verticalTaskbar, popupOnRight);
}

void VolumePopup::hide() {
    impl_->hide();
}

bool VolumePopup::isVisible() const {
    return impl_->visible;
}

bool VolumePopup::holdsPointer(POINT screenPoint) const {
    if (!impl_->visible || !impl_->hwnd)
        return false;
    RECT bounds{};
    return GetCapture() == impl_->hwnd ||
           (GetWindowRect(impl_->hwnd, &bounds) && PtInRect(&bounds, screenPoint));
}

void VolumePopup::onAnchorEnter() {
    impl_->anchorHover = true;
    if (impl_->hwnd)
        KillTimer(impl_->hwnd, kHideTimer);
}

void VolumePopup::onAnchorLeave() {
    impl_->anchorHover = false;
    impl_->scheduleHide();
}
