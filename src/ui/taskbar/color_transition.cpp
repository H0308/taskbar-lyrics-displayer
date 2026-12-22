#include "ui/taskbar/color_transition.h"
#include <algorithm>
#include <cmath>

namespace taskbar_detail {
namespace {

struct Oklab {
    float l = 0.0f;
    float a = 0.0f;
    float b = 0.0f;
};

float srgbToLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float linearToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

Oklab srgbToOklab(const D2D1_COLOR_F& color) {
    const float r = srgbToLinear(color.r);
    const float g = srgbToLinear(color.g);
    const float b = srgbToLinear(color.b);
    const float l = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b;
    const float m = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b;
    const float s = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b;
    const float lCbrt = std::cbrt(l);
    const float mCbrt = std::cbrt(m);
    const float sCbrt = std::cbrt(s);
    return {
        0.2104542553f * lCbrt + 0.7936177850f * mCbrt - 0.0040720468f * sCbrt,
        1.9779984951f * lCbrt - 2.4285922050f * mCbrt + 0.4505937099f * sCbrt,
        0.0259040371f * lCbrt + 0.7827717662f * mCbrt - 0.8086757660f * sCbrt,
    };
}

D2D1_COLOR_F oklabToSrgb(const Oklab& lab, float alpha) {
    const float lCbrt = lab.l + 0.3963377774f * lab.a + 0.2158037573f * lab.b;
    const float mCbrt = lab.l - 0.1055613458f * lab.a - 0.0638541728f * lab.b;
    const float sCbrt = lab.l - 0.0894841775f * lab.a - 1.2914855480f * lab.b;
    const float l = lCbrt * lCbrt * lCbrt;
    const float m = mCbrt * mCbrt * mCbrt;
    const float s = sCbrt * sCbrt * sCbrt;
    const float r = +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    const float g = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    const float b = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
    return D2D1::ColorF(linearToSrgb(r), linearToSrgb(g), linearToSrgb(b),
                        std::clamp(alpha, 0.0f, 1.0f));
}

bool nearlySameColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) {
    constexpr float kEpsilon = 1e-4f;
    return std::fabs(a.r - b.r) < kEpsilon && std::fabs(a.g - b.g) < kEpsilon &&
           std::fabs(a.b - b.b) < kEpsilon && std::fabs(a.a - b.a) < kEpsilon;
}

} // namespace

D2D1_COLOR_F ColorTransition::fromColorRef(COLORREF color, float alpha) {
    return D2D1::ColorF(GetRValue(color) / 255.0f, GetGValue(color) / 255.0f,
                        GetBValue(color) / 255.0f, alpha);
}

COLORREF ColorTransition::toColorRef(const D2D1_COLOR_F& color) {
    const auto channel = [](float value) -> BYTE {
        return static_cast<BYTE>(std::clamp(std::lround(value * 255.0f), 0L, 255L));
    };
    return RGB(channel(color.r), channel(color.g), channel(color.b));
}

D2D1_COLOR_F ColorTransition::interpolateOklab(const D2D1_COLOR_F& from, const D2D1_COLOR_F& to,
                                               float t) {
    if (t <= 0.0f)
        return from;
    if (t >= 1.0f)
        return to;
    const Oklab start = srgbToOklab(from);
    const Oklab end = srgbToOklab(to);
    const Oklab mixed{
        start.l + (end.l - start.l) * t,
        start.a + (end.a - start.a) * t,
        start.b + (end.b - start.b) * t,
    };
    return oklabToSrgb(mixed, from.a + (to.a - from.a) * t);
}

void ColorTransition::snap(COLORREF target) {
    initialized_ = true;
    active_ = false;
    targetRef_ = target;
    const D2D1_COLOR_F color = fromColorRef(target);
    from_ = color;
    target_ = color;
    current_ = color;
    startMs_ = 0;
}

bool ColorTransition::setTarget(COLORREF target, bool animate, ULONGLONG nowMs, float durationMs) {
    if (!initialized_) {
        snap(target);
        return true;
    }
    if (target == targetRef_) {
        if (!animate && active_) {
            snap(target);
            return true;
        }
        return false;
    }
    if (active_)
        advance(nowMs);
    if (!animate || durationMs <= 0.0f) {
        snap(target);
        return true;
    }
    from_ = current_;
    targetRef_ = target;
    target_ = fromColorRef(target);
    startMs_ = nowMs;
    durationMs_ = durationMs;
    active_ = !nearlySameColor(from_, target_);
    if (!active_) {
        current_ = target_;
        from_ = target_;
    }
    return true;
}

bool ColorTransition::snapToTarget() {
    if (!active_)
        return false;
    current_ = target_;
    from_ = target_;
    active_ = false;
    return true;
}

ColorTransition::StepResult ColorTransition::advance(ULONGLONG nowMs) {
    if (!active_)
        return {};
    const float t = nowMs <= startMs_
                        ? 0.0f
                        : std::clamp(static_cast<float>(nowMs - startMs_) / durationMs_, 0.0f, 1.0f);
    if (t >= 1.0f) {
        const bool changed = !nearlySameColor(current_, target_);
        current_ = target_;
        from_ = target_;
        active_ = false;
        return {changed, true};
    }
    const float inv = 1.0f - t;
    const float eased = 1.0f - inv * inv * inv;
    const D2D1_COLOR_F next = interpolateOklab(from_, target_, eased);
    if (nearlySameColor(current_, next))
        return {};
    current_ = next;
    return {true, false};
}

} // namespace taskbar_detail
