#pragma once

#include "grid_preferences.hpp"
#include "imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace StashTexture {
namespace SelectionStyle {

inline constexpr float Tau = 2.f * std::numbers::pi_v<float>;

inline float Fract(float x) { return x - std::floor(x); }

inline float Noise(int index, float salt) {
    return Fract(std::sin(static_cast<float>(index + 1) * 91.719f + salt) * 17917.271f);
}

inline ImU32 Color(int r, int g, int b, float alpha) {
    return IM_COL32(r, g, b, static_cast<int>(std::clamp(alpha, 0.f, 1.f) * 255.f + .5f));
}

inline void Star(ImDrawList& draw, ImVec2 pos, float size, float light, bool ice, bool glint) {
    const auto glow = ice ? Color(42, 221, 255, light * .18f) : Color(255, 169, 42, light * .17f);
    const auto middle = ice ? Color(107, 234, 255, light * .35f) : Color(255, 201, 97, light * .4f);
    const auto core = ice ? Color(212, 251, 255, light) : Color(255, 232, 176, light);
    draw.AddCircleFilled(pos, size * 2.8f, glow, 8);
    draw.AddCircleFilled(pos, size * 1.65f, middle, 8);
    draw.AddCircleFilled(pos, size, core, 8);
    if (glint) {
        draw.AddLine({pos.x - size * 3.2f, pos.y}, {pos.x + size * 3.2f, pos.y}, middle, 1.f);
        draw.AddLine({pos.x, pos.y - size * 3.2f}, {pos.x, pos.y + size * 3.2f}, middle, 1.f);
    }
}

struct OrbitTrack {
    static constexpr int samplesPerSection = 12;
    static constexpr int pointCount = 8 * samplesPerSection + 1;
    std::array<ImVec2, pointCount> points{};
    std::array<float, pointCount> distances{};
    size_t count{};

    void Add(ImVec2 point) {
        if (count) {
            const auto before = points[count - 1];
            distances[count] = distances[count - 1] + std::hypot(point.x - before.x, point.y - before.y);
        }
        points[count++] = point;
    }

    [[nodiscard]] ImVec2 At(float fraction) const {
        const float distance = Fract(fraction) * distances.back();
        const auto end = std::upper_bound(distances.begin() + 1, distances.end(), distance);
        const auto right = std::min(static_cast<size_t>(end - distances.begin()), points.size() - 1);
        const auto left = right - 1;
        const float step = distances[right] - distances[left];
        const float t = step > 0.f ? (distance - distances[left]) / step : 0.f;
        return {std::lerp(points[left].x, points[right].x, t), std::lerp(points[left].y, points[right].y, t)};
    }
};

inline OrbitTrack MakeOrbitTrack(ImVec4 box, float unit) {
    const float inset = unit * 2.5f;
    const float left = box.x + inset, top = box.y + inset;
    const float right = box.z - inset, bottom = box.w - inset;
    const float span = std::min(right - left, bottom - top);
    // The upper-left and lower-right turns sweep farther along the edge.
    const float large = span * .24f, small = span * .105f;
    const float bow = std::min(span * .023f, unit * 1.6f);
    constexpr float turn = .552285f; // cubic control distance for a quarter circle
    OrbitTrack track;
    track.Add({left + large, top});
    const auto curve = [&](ImVec2 b, ImVec2 c, ImVec2 d) {
        const auto a = track.points[track.count - 1];
        for (int i = 1; i <= OrbitTrack::samplesPerSection; ++i) {
            const float t = static_cast<float>(i) / OrbitTrack::samplesPerSection;
            const float u = 1.f - t;
            track.Add({u*u*u*a.x + 3*u*u*t*b.x + 3*u*t*t*c.x + t*t*t*d.x,
                       u*u*u*a.y + 3*u*u*t*b.y + 3*u*t*t*c.y + t*t*t*d.y});
        }
    };
    curve({left + (right-left)*.43f, top - bow}, {right - (right-left)*.24f, top - bow}, {right-small, top});
    curve({right-small*(1.f-turn), top}, {right, top+small*(1.f-turn)}, {right, top+small});
    curve({right + bow, top+(bottom-top)*.34f}, {right + bow, bottom-(bottom-top)*.39f}, {right, bottom-large});
    curve({right, bottom-large*(1.f-turn)}, {right-large*(1.f-turn), bottom}, {right-large, bottom});
    curve({left + (right-left)*.53f, bottom + bow}, {left + (right-left)*.24f, bottom + bow}, {left+small, bottom});
    curve({left+small*(1.f-turn), bottom}, {left, bottom-small*(1.f-turn)}, {left, bottom-small});
    curve({left - bow, bottom-(bottom-top)*.27f}, {left - bow, top+(bottom-top)*.39f}, {left, top+large});
    curve({left, top+large*(1.f-turn)}, {left+large*(1.f-turn), top}, {left+large, top});
    return track;
}

inline void GoldOrbit(ImDrawList& draw, ImVec4 box, float phase, float unit) {
    const ImVec2 center{(box.x + box.z) * .5f, (box.y + box.w) * .5f};
    const float rx = (box.z - box.x) * .5f;
    const float ry = (box.w - box.y) * .5f;
    const auto track = MakeOrbitTrack(box, unit);
    const auto point = [&](float progress, float offset = 0.f) {
        const auto p = track.At(progress);
        const float drift = offset + unit * .45f * std::sin((progress * 3.f - phase) * Tau);
        return ImVec2{p.x + drift * (p.x - center.x) / rx, p.y + drift * (p.y - center.y) / ry};
    };
    // A warm center and two tapered ribbons orbit on a bowed path.
    for (int layer = 5; layer >= 1; --layer) {
        const float radius = .38f + .115f * layer;
        const ImVec2 low{center.x - rx * radius, center.y - ry * radius};
        const ImVec2 high{center.x + rx * radius, center.y + ry * radius};
        draw.AddRectFilled(low, high, Color(241, 137, 32, .024f), std::min(rx, ry) * radius * .85f);
    }
    constexpr int Segments = 96;
    std::array<ImVec2, Segments + 1> path{};
    for (int i = 0; i <= Segments; ++i) path[i] = point(static_cast<float>(i) / Segments);
    constexpr float thickness[]{8.f, 4.2f, 2.35f, 1.15f};
    constexpr float intensity[]{.10f, .21f, .67f, .90f};
    for (int layer = 0; layer < 4; ++layer) {
        for (int i = 0; i < Segments; ++i) {
            const float tail = Fract(2.f * ((i + .5f) / Segments - phase) + 2.f);
            const float ribbon = std::pow(tail, 3.4f) * std::clamp((1.f - tail) * 11.f, 0.f, 1.f);
            const float alpha = intensity[layer] * (.12f + .88f * ribbon);
            const auto color = layer == 3 ? Color(255, 242, 193, alpha) : Color(255, 174, 64, alpha);
            draw.AddLine(path[i], path[i + 1], color, unit * thickness[layer] * (.65f + .55f * ribbon));
        }
    }
    for (int i = 0; i < 18; ++i) {
        const float life = Fract(phase + Noise(i, 4.f));
        const float head = phase + (i % 2) * .5f;
        const auto pos = point(head - .035f - life * (.05f + Noise(i, 9.f) * .19f),
                               unit * ((Noise(i, 15.f) - .5f) * 5.f + life * 4.f));
        Star(draw, pos, unit * (.45f + .55f * Noise(i, 23.f)), .8f * std::sin(life * std::numbers::pi_v<float>), false, false);
    }
}

inline void IceStarlight(ImDrawList& draw, ImVec4 box, float phase, float unit) {
    const float breath = .5f + .5f * std::sin(phase * Tau);
    const float radius = unit * (3.f + breath * 2.f);
    const auto roundedLayer = [&](float inset, float alpha, int r, int g, int b, float thickness) {
        const ImVec2 low{box.x + inset, box.y + inset}, high{box.z - inset, box.w - inset};
        if (high.x > low.x && high.y > low.y)
            draw.AddRect(low, high, Color(r, g, b, alpha), radius, 0, thickness);
    };
    // Overlapping translucent widths bloom across both sides of the edge.
    for (int layer = 9; layer >= 1; --layer) {
        const float spread = unit * layer * (.95f + .19f * breath);
        const float strength = (.023f + .011f * (9 - layer)) * (.72f + .45f * breath);
        roundedLayer(-.30f * spread, strength, 15, 167, 245, spread);
        roundedLayer(.55f * spread, strength * .84f, 56, 219, 251, spread);
    }
    roundedLayer(1.2f * unit, .44f + .30f * breath, 111, 238, 255, unit * 1.55f);
    roundedLayer(2.2f * unit, .24f + .19f * breath, 207, 251, 255, unit * .95f);
    for (int i = 0; i < 23; ++i) {
        const float life = Fract(phase + Noise(i, 38.f));
        const float x = Noise(i, 47.f), y = Noise(i, 56.f);
        const float drift = std::sin(life * Tau + x * Tau) * 3.f * unit;
        ImVec2 pos{std::lerp(box.x, box.z, .08f + .84f * x) + drift,
                   std::lerp(box.y, box.w, .09f + .82f * y) + unit * (5.f - life * 10.f)};
        // A few stars emerge just outside the frame. None track its perimeter.
        if (i % 5 == 0) pos.x = (i % 2 == 0 ? box.x - 2.f * unit : box.z + 2.f * unit) + drift;
        const float fade = std::sin(life * std::numbers::pi_v<float>);
        const float twinkle = .42f + .58f * std::pow(.5f + .5f * std::sin(life * Tau * 2.f), 3.f);
        Star(draw, pos, unit * (.55f + .85f * Noise(i, 70.f)), fade * twinkle, true, i % 4 == 0);
    }
}
} // namespace SelectionStyle

inline void PaintSelectionStyle(ImDrawList& draw, ImVec4 item, StashSearch::SearchSelectionSkin skin,
                                uint64_t elapsed, int cycleMs) {
    if (cycleMs <= 0) return;
    const float shortSide = std::min(item.z - item.x, item.w - item.y);
    if (shortSide < 12.f) return;
    const float unit = std::clamp(shortSide / 62.f, .75f, 1.75f);
    const float phase = static_cast<float>(elapsed % static_cast<uint64_t>(cycleMs)) / cycleMs;
    if (skin == StashSearch::SearchSelectionSkin::GoldOrbit)
        SelectionStyle::GoldOrbit(draw, item, phase, unit);
    else if (skin == StashSearch::SearchSelectionSkin::IceStarlight)
        SelectionStyle::IceStarlight(draw, item, phase, unit);
}
} // namespace StashTexture
