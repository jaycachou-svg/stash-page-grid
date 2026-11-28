#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

namespace StashSearch {

// Offset = delta from the docked default (original behaviour).
// Panel  = absolute offset from the bank panel's top-left, in panel units.
// Anchor = measured from a named widget's TOP-RIGHT corner, in panel units, so
//          the placement survives resolution / UI-scale / aspect-ratio changes
//          and does not depend on the client language.
// Absolute (search only) uses pixels measured from the game client's origin.
enum class PositionMode { Offset, Panel, Anchor, Absolute };
enum class DepositMode { Compatible, Builtin };
// 0.4.1: page grid appearance. Classic keeps the original Chaos-Era grey iron;
// DarkRed is the NewWang awakened skin (recessed dark iron, warm gold numerals).
enum class SearchSelectionSkin { GoldEmbers, GoldOrbit, IceStarlight };
enum class GridSkin { Classic, DarkRed, DarkRedUltra };
inline constexpr const char* GridSkinName(GridSkin skin) {
    switch (skin) {
        case GridSkin::DarkRed: return "darkred-lite";
        case GridSkin::DarkRedUltra: return "darkred-ultra";
        default: return "classic";
    }
}
struct UiPoint { int x{}, y{}; };
struct PositionOptions {
    PositionMode mode = PositionMode::Offset;
    int x{}, y{};
    // Only used by PositionMode::Anchor: the widget searched under the bank
    // panel whose top-right corner becomes the origin (e.g. "grid" = the native
    // item grid, "BankTabs" = the tab row). ASCII only.
    std::string anchor = "grid";
};
struct AbsoluteSearchPosition {
    int x = -1;
    int y = -1;
    int baseHeight = 0;
};
struct LayoutResolution {
    int width = 2560;
    int height = 1440;
    auto operator==(const LayoutResolution&) const noexcept -> bool = default;

    [[nodiscard]] bool Contains(UiPoint point) const noexcept {
        return point.x >= 0 && point.x < width && point.y >= 0 && point.y < height;
    }
};

struct ReferenceStashAnchor {
    UiPoint topLeft{};
    float scale{};
};

// A position in the reference client is exact at the measured client size. Other sizes carry the
// measured offset along with the current storage widget and its UI scale.
inline UiPoint ResolveReferencePosition(UiPoint point, LayoutResolution measuredAt, int clientW, int clientH,
                                        const ReferenceStashAnchor& reference,
                                        const ReferenceStashAnchor& current) noexcept {
    if (clientW == measuredAt.width && clientH == measuredAt.height) return point;
    if (std::isfinite(reference.scale) && reference.scale > 0 &&
        std::isfinite(current.scale) && current.scale > 0) {
        const double ratio = static_cast<double>(current.scale) / reference.scale;
        return {
            current.topLeft.x + static_cast<int>(std::lround((point.x - reference.topLeft.x) * ratio)),
            current.topLeft.y + static_cast<int>(std::lround((point.y - reference.topLeft.y) * ratio))
        };
    }
    const double ratio = static_cast<double>(clientH) / measuredAt.height;
    return {static_cast<int>(std::lround(point.x * ratio)), static_cast<int>(std::lround(point.y * ratio))};
}

struct NoteOptions {
    std::wstring font = L"yahei";
    std::wstring boldFont;
    int pixelSize = 0;
    bool bold = true;
};

// 0.4 layout: one side = one seven-slot record.
//
//   grid_right = 1, 3, 1199, 150, 99, auto, 23
//                |  |   |     |    |   |     +-- rows      (0 = auto)
//                |  |   |     |    |   +-------- cell height (0 = auto)
//                |  |   |     |    +------------ cell width  (0 = auto)
//                |  |   |     +----------------- origin Y, only when snap = false
//                |  |   +----------------------- origin X, only when snap = false
//                |  +--------------------------- columns (0 = auto)
//                +------------------------------ enabled (0/1)
//
// A zero in every optional slot means "work it out from the space available".
// Missing slots are filled with auto, so `grid_right = 1` is already valid.
struct GridSideSpec {
    bool enabled    = false;
    int  columns    = 0;   // 0 = auto, otherwise 1..MaxRailColumns
    int  originX    = 0;   // snap = true ignores both origins entirely
    int  originY    = 0;
    int  cellWidth  = 0;   // 0 = auto
    int  cellHeight = 0;   // 0 = auto
    int  rows       = 0;   // 0 = auto (legacy config)
    bool referencePosition = false;
};

inline constexpr int DefaultSearchWidth = 584;
inline constexpr int MinimumSearchWidth = 280;

struct GridPreferences {
    bool customPositions = false;
    PositionOptions search, deposit;
    AbsoluteSearchPosition searchAbsolute;
    LayoutResolution layoutMeasuredAt;
    bool searchEnabled = true;
    bool searchPreviewEnabled = true;
    bool searchOriginalNames = false;
    std::wstring searchExtraSymbols;
    std::optional<UiPoint> searchBox;
    std::optional<UiPoint> depositButton;
    int searchWidth = 0; // Use the native width when omitted.
    int searchGlowCycleMs = 1800;
    int searchGoldOrbitSpeedPercent = 80;

    [[nodiscard]] int GoldOrbitCycleMs() const noexcept {
        const auto speed = std::clamp(searchGoldOrbitSpeedPercent, 10, 300);
        return static_cast<int>(std::clamp(100LL * searchGlowCycleMs / speed, 1LL,
            static_cast<long long>(std::numeric_limits<int>::max())));
    }
    SearchSelectionSkin searchSelectionSkin = SearchSelectionSkin::GoldEmbers;
    std::optional<bool> depositCustomPosition;
    NoteOptions note;

    // 0.4 grid layout.
    bool snap = true;          // true = pin to the native storage rectangle
    GridSideSpec left{}, right{ true, 0, 0, 0, 0, 0, 0 };  // out of the box: one auto rail on the right
    bool logBounds = false;
    GridSkin skin = GridSkin::Classic;   // grid_skin = classic | darkred-lite | darkred-ultra

    // When non-zero, the written origin X/Y of each side are treated as screen
    // pixels measured in a client window THIS tall (e.g. 1440 for 2560x1440).
    // At draw time they are scaled by (current client height / this value), so
    // one config lands in the same visual spot at 720p / 1080p / 1440p / 4K.
    // 0 keeps the legacy behaviour: origins are raw, unscaled screen pixels.
    int coordBaseHeight = 0;

    [[nodiscard]] bool AnySideEnabled() const noexcept { return left.enabled || right.enabled; }
    [[nodiscard]] bool IsSplit() const noexcept { return left.enabled && right.enabled; }

    bool depositEnabled = true;
    DepositMode depositMode = DepositMode::Compatible;
};

// Keep the search box and space for at least one result inside the client.
inline bool ResolveAbsoluteSearchPosition(const AbsoluteSearchPosition& options,
                                          int clientW, int clientH, int boxW,
                                          int reservedHeight, UiPoint& out) noexcept {
    if (options.x < 0 || options.y < 0 || options.baseHeight <= 0 ||
        boxW <= 0 || reservedHeight <= 0 || clientW < boxW || clientH < reservedHeight) return false;

    const double scale = static_cast<double>(clientH) / options.baseHeight;
    out.x = static_cast<int>(std::round(std::min(options.x * scale, static_cast<double>(clientW - boxW))));
    out.y = static_cast<int>(std::round(std::min(options.y * scale, static_cast<double>(clientH - reservedHeight))));
    return true;
}

// Offsets use the original widget scale. Manual values use the parent panel's scale.
inline bool ResolvePosition(bool enabled, const PositionOptions& options,
                            UiPoint original, float widgetScale,
                            UiPoint parent, float panelScale, UiPoint& out) noexcept {
    out = original;
    if (!enabled) return true;
    const bool manual = options.mode == PositionMode::Panel;
    const auto origin = manual ? parent : original;
    const double scale = manual ? panelScale : widgetScale;
    if (!std::isfinite(scale) || scale <= 0 || (manual && (options.x < 0 || options.y < 0))) return false;
    const double x = origin.x + std::round(options.x * scale);
    const double y = origin.y + std::round(options.y * scale);
    if (x < std::numeric_limits<int>::min() || x > std::numeric_limits<int>::max() ||
        y < std::numeric_limits<int>::min() || y > std::numeric_limits<int>::max()) return false;
    out = {static_cast<int>(x), static_cast<int>(y)};
    return true;
}

// Anchor mode: the box's RIGHT edge sits `options.x` panel units left of the
// anchor widget's right edge, and its TOP edge sits `options.y` panel units
// below the anchor's top edge (`y` may be negative to climb into the header).
//
// Both numbers are in the same design units the mod's layout JSON uses, so they
// are multiplied by the anchor's own UI scale at draw time. Because the whole
// bank panel scales uniformly with the UI, the same pair of numbers lands in the
// same visual spot at 1080p, 1440p, 4K or in a narrow window.
inline bool ResolveAnchoredPosition(bool enabled, const PositionOptions& options,
                                    UiPoint original, UiPoint anchorOrigin,
                                    int anchorDesignWidth, float anchorScale,
                                    int boxWidthPx, UiPoint& out) noexcept {
    out = original;
    if (!enabled) return true;
    if (!std::isfinite(anchorScale) || anchorScale <= 0 || anchorDesignWidth <= 0) return false;
    const double anchorRightPx = static_cast<double>(anchorOrigin.x) +
                                 static_cast<double>(anchorDesignWidth) * static_cast<double>(anchorScale);
    const double x = anchorRightPx - static_cast<double>(options.x) * static_cast<double>(anchorScale) -
                     static_cast<double>(boxWidthPx);
    const double y = static_cast<double>(anchorOrigin.y) +
                     static_cast<double>(options.y) * static_cast<double>(anchorScale);
    if (x < std::numeric_limits<int>::min() || x > std::numeric_limits<int>::max() ||
        y < std::numeric_limits<int>::min() || y > std::numeric_limits<int>::max()) return false;
    out = {static_cast<int>(std::round(x)), static_cast<int>(std::round(y))};
    return true;
}

// The inverse, used once per session to print "what would this be in anchor
// units?" so an existing offset can be migrated without guessing numbers.
inline bool ExpressAsAnchored(bool enabled, UiPoint box, UiPoint anchorOrigin,
                              int anchorDesignWidth, float anchorScale,
                              int boxWidthPx, int& outX, int& outY) noexcept {
    if (!enabled) return false;
    if (!std::isfinite(anchorScale) || anchorScale <= 0 || anchorDesignWidth <= 0) return false;
    const double anchorRightPx = static_cast<double>(anchorOrigin.x) +
                                 static_cast<double>(anchorDesignWidth) * static_cast<double>(anchorScale);
    outX = static_cast<int>(std::lround((anchorRightPx - (static_cast<double>(box.x) + boxWidthPx)) /
                                        static_cast<double>(anchorScale)));
    outY = static_cast<int>(std::lround((static_cast<double>(box.y) - anchorOrigin.y) /
                                        static_cast<double>(anchorScale)));
    return true;
}

} // namespace StashSearch
