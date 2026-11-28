#pragma once

#include "stash_search.h"

namespace StashSearch {

// Keep the glow and embers clipped to the stash grid, even on edge cells.
template <typename Draw>
void PaintSearchSelection(IntRect item, IntRect grid, uint64_t elapsedMs, int cycleMs, Draw draw) {
    if (!item.IsValid() || !grid.IsValid()) return;

    const auto paint = [&](IntRect rect, Color4f color) {
        const int x = std::max(rect.x, grid.x);
        const int y = std::max(rect.y, grid.y);
        const int right = std::min(rect.x + rect.width, grid.x + grid.width);
        const int bottom = std::min(rect.y + rect.height, grid.y + grid.height);
        if (right > x && bottom > y && color.a > 0.f) draw(IntRect{x, y, right - x, bottom - y}, color);
    };
    const auto border = [&](IntRect rect, Color4f color) {
        paint({rect.x, rect.y, rect.width, 1}, color);
        paint({rect.x, rect.y + rect.height - 1, rect.width, 1}, color);
        paint({rect.x, rect.y + 1, 1, rect.height - 2}, color);
        paint({rect.x + rect.width - 1, rect.y + 1, 1, rect.height - 2}, color);
    };

    const auto period = static_cast<uint64_t>(std::max(cycleMs, 1));
    const float phase = static_cast<float>(elapsedMs % period) / static_cast<float>(period);
    const int size = std::min(item.width, item.height);
    const int halo = std::clamp(size / 6, 6, 16);
    const IntRect frame{item.x - 1, item.y - 1, item.width + 2, item.height + 2};

    paint(item, {1.f, .52f, .08f, .07f});
    for (int i = halo; i >= 1; --i) {
        const float strength = 1.f - static_cast<float>(i) / (halo + 1);
        border({frame.x - i, frame.y - i, frame.width + i * 2, frame.height + i * 2},
               {1.f, .48f, .07f, .28f * strength * strength});
        if (i * 2 < size) {
            border({frame.x + i, frame.y + i, frame.width - i * 2, frame.height - i * 2},
                   {1.f, .60f, .15f, .18f * strength * strength});
        }
    }
    border(frame, {1.f, .65f, .20f, .94f});
    border(item, {1.f, .79f, .36f, .98f});
    if (size > 6) {
        border({item.x + 1, item.y + 1, item.width - 2, item.height - 2}, {1.f, .70f, .24f, .88f});
        border({item.x + 2, item.y + 2, item.width - 4, item.height - 4}, {1.f, .55f, .12f, .62f});
    }

    const int perimeter = 2 * (frame.width + frame.height);
    const int lengths[]{frame.width, frame.height, frame.width, frame.height};
    const int stride = std::max(4, perimeter / 72);
    int walked = 0;
    for (int side = 0; side < 4; ++side) {
        const int length = lengths[side];
        for (int offset = 0; offset < length; offset += stride) {
            const int span = std::min(stride, length - offset);
            const float point = (walked + offset + span * .5f) / perimeter;
            const float delta = std::abs(point - phase);
            const float distance = std::min(delta, 1.f - delta);
            const float lead = std::max(0.f, 1.f - distance / .17f);
            const float trail = std::max(0.f, 1.f - std::abs(distance - .5f) / .10f);
            const float strength = std::max(lead * lead, .55f * trail * trail);
            if (strength < .012f) continue;
            const IntRect segments[]{
                {frame.x + offset, frame.y, span, 4},
                {frame.x + frame.width - 4, frame.y + offset, 4, span},
                {frame.x + frame.width - offset - span, frame.y + frame.height - 4, span, 4},
                {frame.x, frame.y + frame.height - offset - span, 4, span}
            };
            paint(segments[side], {1.f, .84f, .42f, .96f * strength});
        }
        walked += length;
    }

    const int room[]{
        frame.y - grid.y,
        grid.x + grid.width - frame.x - frame.width,
        grid.y + grid.height - frame.y - frame.height,
        frame.x - grid.x
    };
    int sides[4]{};
    int sideCount = 0;
    for (int side = 0; side < 4; ++side) {
        if (room[side] >= 6) sides[sideCount++] = side;
    }
    if (!sideCount) return;

    // Seed each ember once so its drift survives redraws. Move particles from
    // blocked edges to the open sides, especially on the last row or column.
    constexpr float emberScale = .70f;
    const int count = static_cast<int>(std::lround(std::clamp(perimeter / 8, 24, 44) * emberScale));
    uint32_t seed = static_cast<uint32_t>(item.x) * 313u + static_cast<uint32_t>(item.y) * 587u + 11u;
    for (int i = 0; i < count; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const int side = sides[i % sideCount];
        const float age = phase + (seed & 1023u) / 1024.f;
        const float life = age - std::floor(age);
        const float fade = std::sin(3.14159265f * life);
        const float opacity = fade * (.82f + ((seed >> 20) & 7u) / 40.f);
        if (opacity < .12f) continue;
        const float alpha = opacity * emberScale;

        const int drift = static_cast<int>(std::lround((static_cast<int>((seed >> 24) & 15u) - 7) * life));
        const int along = static_cast<int>((seed >> 10) % lengths[side]) + drift;
        const int maxAway = std::min(room[side] - 3, halo + 12 + static_cast<int>(seed >> 28));
        const int away = 3 + static_cast<int>(std::lround((maxAway - 3) * life));
        const int right = frame.x + frame.width - 1;
        const int bottom = frame.y + frame.height - 1;
        const int x[]{frame.x + along, right + away, right - along, frame.x - away};
        const int y[]{frame.y - away, frame.y + along, bottom + away, bottom - along};
        const int px = x[side], py = y[side];
        const bool large = (seed & 3u) == 0;
        const int haloSize = static_cast<int>(std::lround((large ? 7 : 5) * emberScale));
        const int haloStart = haloSize / 2;
        paint({px - haloStart, py - haloStart, haloSize, haloSize},
              {1.f, .51f, .11f, alpha * .38f});
        if (large) {
            const int streak = static_cast<int>(std::lround(5 * emberScale));
            paint({px - streak / 2, py, streak, 1}, {1.f, .74f, .27f, alpha * .74f});
            paint({px, py - streak / 2, 1, streak}, {1.f, .74f, .27f, alpha * .74f});
        }
        const int coreSize = static_cast<int>(std::lround(2 * emberScale));
        paint({px, py, coreSize, coreSize}, {1.f, .87f, .46f, alpha});
    }
}

} // namespace StashSearch
