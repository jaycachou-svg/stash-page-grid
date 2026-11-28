#include <memory>
#pragma once
#include "stash_localization.hpp"
#include <algorithm>
#include <cmath>
#include "grid_preferences.hpp"

#include <windows.h>
#include <climits>
#include "stash_grid_layout.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace StashSearch {

inline constexpr size_t kMaxQueryChars            = 64;
inline constexpr size_t kMaxTabNameChars          = static_cast<size_t>(INT_MAX); // platform EDIT capacity; no product name-length rule
inline constexpr size_t kMaxMatches               = 4096;
inline constexpr size_t kMaxDropdownVisibleRows   = 8;
// Window geometry counts item rows separately from page headings.
inline size_t MaxDropdownHeadings(const std::vector<size_t>& groupStarts, size_t count, size_t rows) noexcept {
    if (groupStarts.empty() || !rows || rows > count) return 0;
    size_t maxHeadings = 1, first = 0, next = 0;
    for (size_t start = 0; start <= count - rows; ++start) {
        while (first < groupStarts.size() && groupStarts[first] <= start) ++first;
        next = std::max(next, first);
        while (next < groupStarts.size() && groupStarts[next] < start + rows) ++next;
        maxHeadings = std::max(maxHeadings, 1 + next - first);
    }
    return maxHeadings;
}

struct OriginalDropdownPlan {
    struct Window {
        size_t count{};
        int height{};
    };
    std::vector<int> rowHeights;
    std::vector<Window> windows;
    size_t maxScroll{};
    int headerHeight{};

    size_t Reveal(size_t current, size_t selected) const noexcept {
        if (selected < current) return std::min(selected, maxScroll);
        if (current < windows.size() && selected - current < windows[current].count) return current;
        const size_t lookback = kMaxDropdownVisibleRows - 1;
        auto start = std::min(maxScroll, std::max(current, selected > lookback ? selected - lookback : 0));
        while (start < maxScroll && selected - start >= windows[start].count) ++start;
        return start;
    }
};

inline OriginalDropdownPlan PlanOriginalDropdown(const std::vector<size_t>& lineCounts,
                                                  const std::vector<size_t>& groupStarts,
                                                  int baseHeight, int available, int headerHeight) {
    OriginalDropdownPlan plan;
    if (lineCounts.empty() || baseHeight <= 0 || available < baseHeight) return plan;
    const auto count = lineCounts.size();
    plan.headerHeight = !groupStarts.empty() && available - baseHeight >= headerHeight ? headerHeight : 0;
    const int pitch = std::max(1, baseHeight * 2 / 3);
    const int limit = available - plan.headerHeight;
    plan.rowHeights.reserve(count);
    for (const auto lines : lineCounts) {
        const auto extra = lines > 1 ? std::min(lines - 1, static_cast<size_t>(limit / pitch)) : 0;
        plan.rowHeights.push_back(std::min(limit, baseHeight + static_cast<int>(extra) * pitch));
    }
    plan.windows.resize(count);
    bool foundTail = false;
    for (size_t start = 0; start < count; ++start) {
        auto& window = plan.windows[start];
        auto nextGroup = std::upper_bound(groupStarts.begin(), groupStarts.end(), start);
        for (auto row = start; row < count && window.count < kMaxDropdownVisibleRows; ++row) {
            const bool header = row == start || (nextGroup != groupStarts.end() && *nextGroup == row);
            const int height = plan.rowHeights[row] + (header ? plan.headerHeight : 0);
            if (height > available - window.height) break;
            window.height += height;
            ++window.count;
            if (row != start && header) ++nextGroup;
        }
        if (!foundTail && start + window.count == count) {
            plan.maxScroll = start;
            foundTail = true;
        }
    }
    return plan;
}

inline constexpr size_t kPagePickerParentTabRows  = 4; // Personal, Gems, Materials, Runes
inline constexpr size_t kMaxPageGridVisibleRows   = 64;
inline constexpr size_t kMaxPageGridVisibleCells  = 2048;
inline constexpr int    kItemLocationStashPage    = 4;

inline constexpr UINT kWorkerMsgSyncEditFocus   = 0x8001;
inline constexpr UINT kWorkerMsgUnfocusHideEdit = 0x8002;
inline constexpr UINT kWorkerMsgDestroyEdit     = 0x8003;
inline constexpr UINT kWorkerMsgShutdownThread  = 0x8004;
inline constexpr UINT_PTR kWorkerTimerId        = 1;
inline constexpr UINT     kWorkerTimerIntervalMs = 100;
inline bool IsWorkerTimerMessage(const MSG& message,UINT_PTR actualTimerId) noexcept {return actualTimerId!=0&&message.message==WM_TIMER&&message.wParam==actualTimerId;}

struct IntRect {
    int x{}, y{}, width{}, height{};

    [[nodiscard]] constexpr bool IsValid() const noexcept {
        return width > 0 && height > 0;
    }

    [[nodiscard]] constexpr bool FullyContains(const IntRect& rect) const noexcept {
        const auto dx = static_cast<int64_t>(rect.x) - x;
        const auto dy = static_cast<int64_t>(rect.y) - y;
        return rect.IsValid() && dx >= 0 && dy >= 0 &&
               dx + rect.width <= width && dy + rect.height <= height;
    }

    [[nodiscard]] constexpr bool Contains(int px, int py) const noexcept {
        const auto dx = static_cast<int64_t>(px) - x;
        const auto dy = static_cast<int64_t>(py) - y;
        return 0 <= dx && dx < width && 0 <= dy && dy < height;
    }
};

struct Color4f {
    float r{}, g{}, b{}, a{};
};

constexpr Color4f UiTint(uint32_t color, float opacity) noexcept {
    constexpr float unit = 1.f / 255.f;
    return {static_cast<float>((color >> 16) & 0xff) * unit,
            static_cast<float>((color >> 8) & 0xff) * unit,
            static_cast<float>(color & 0xff) * unit, opacity};
}

// Charcoal, worn brass and ivory for the native (non-texture) fallback.
inline constexpr auto kColorDropdownRowBg   = UiTint(0x161615, .97f);
inline constexpr auto kColorFocusedBorder   = UiTint(0xBC9A56, 1.f);
inline constexpr auto kColorUnfocusedBorder = UiTint(0x514637, .98f);
inline constexpr auto kColorScrollbarTrack  = UiTint(0x24221F, .98f);
inline constexpr auto kColorScrollbarThumb  = UiTint(0x846B43, .98f);
inline constexpr auto kColorTextSelectionBg = UiTint(0x7E6843, .80f);
inline constexpr auto kColorMatchEdgeOuter  = UiTint(0xD5B068, .98f);
inline constexpr auto kColorMatchEdgeInner  = UiTint(0xEDDCAC, .90f);
inline constexpr auto kColorPageBtnHoverBg  = UiTint(0x43392A, .95f);

struct StashPageTarget {
    bool isShared{};
    uint64_t pageIndex{};
};

inline std::wstring FormatSearchHeading(std::wstring_view setName, bool shared, uint64_t page,
                                       const StashUi::Strings& labels) {
    std::wstring title;
    if (!setName.empty())
        title.append(L"[").append(labels.set).append(L"]-").append(setName).append(L"  ·  ");
    title.append(shared ? labels.shared : labels.personal);
    if (shared) title.append(L" ").append(std::to_wstring(page + 1));
    return title;
}

inline std::wstring SearchSocketLabel(uint32_t count, StashUi::Language language) {
    auto label = std::to_wstring(count);
    if (StashUi::IsChinese(language)) label += L"孔";
    else if (!StashUi::UsesSocketRing(language)) label += count == 1 ? L" Socket" : L" Sockets";
    return label;
}

inline int SearchPreviewColumnWidth(bool enabled, int buttonWidth, int gap) noexcept {
    return enabled && buttonWidth > 0 ? buttonWidth + gap : 0;
}

struct MatchEntry {
    StashPageTarget target{};
    bool hasTarget{};
    int itemX{-1}, itemY{-1};
    uint32_t itemId{}, sockets{};
    uint64_t count{};
    bool basicItem{}, ethereal{};
    uint32_t itemColor{0xffffff};

    std::wstring displayText;
    std::wstring hoverText;
    std::wstring itemTypeText;
    std::wstring setName;
    std::shared_ptr<const std::wstring> itemPreview;
};

enum class SlashCommandState : uint8_t { None, MissingNumber, InvalidNumber, ValidPage };

struct SlashPageCommand {
    SlashCommandState state{SlashCommandState::None};
    uint64_t pageNumber{};
};

struct SearchBarLayout {
	bool     valid               = false;
	float    scale               = 0.0f;
	IntRect  searchBox{};
	IntRect  searchTextRect{};
	IntRect  pageButtonRect{};
	IntRect  dropdownRows[kMaxDropdownVisibleRows]{};
    IntRect  dropdownHeaders[kMaxDropdownVisibleRows]{};
    IntRect  dropdownPreviews[kMaxDropdownVisibleRows]{};
    IntRect  dropdownSockets[kMaxDropdownVisibleRows]{};
	IntRect  dropdownTextRects[kMaxDropdownVisibleRows]{};
	int      dropdownTitleWidths[kMaxDropdownVisibleRows]{};
    std::shared_ptr<const std::vector<std::wstring>> dropdownOriginalLines[kMaxDropdownVisibleRows]{};
	uint64_t dropdownMatchIndices[kMaxDropdownVisibleRows]{};
	size_t   visibleRowCount     = 0;
	IntRect  dropdownBox{};
	IntRect  scrollbarTrack{};
	IntRect  scrollbarThumb{};
	float    dropdownScale       = 0.0f;
	size_t   clampedScrollOffset = 0;
    size_t   maxDropdownScroll = 0;
    std::shared_ptr<const OriginalDropdownPlan> originalDropdown;
	bool     hasScrollbar        = false;

	// PoE-style side tab flyout layout (docked to the right outer edge of the Stash panel)
	bool     pagePickerOpen       = false;
	IntRect  pagePickerBox{};
	IntRect  pagePickerRightBox{};
	bool ContainsPagePicker(int x,int y) const noexcept {return pagePickerBox.Contains(x,y)||pagePickerRightBox.Contains(x,y);}
	IntRect  pagePickerDividerRect{};
	IntRect  pagePickerScrollbarTrack{};
	IntRect  pagePickerScrollbarThumb{};
	bool     pagePickerHasScrollbar = false;
	// Split layout draws a second rail on the right; it scrolls on its own.
	IntRect  pagePickerRightScrollbarTrack{};
	IntRect  pagePickerRightScrollbarThumb{};
	bool     pagePickerRightHasScrollbar = false;
	size_t   pagePickerRightTotalRows = 0;
	size_t   pagePickerRightVisRows   = 0;
	size_t   pagePickerRightScrollRow = 0;
	size_t   pagePickerRightColumns   = 5;
	// A rail wider than the window scrolls sideways instead of shrinking.
	IntRect  pagePickerScrollbarTrackH{};
	IntRect  pagePickerScrollbarThumbH{};
	bool     pagePickerHasScrollbarH  = false;
	size_t   pagePickerScrollCol      = 0;
	size_t   pagePickerVisColumns     = 0;
	IntRect  pagePickerRightScrollbarTrackH{};
	IntRect  pagePickerRightScrollbarThumbH{};
	bool     pagePickerRightHasScrollbarH = false;
	size_t   pagePickerRightScrollCol  = 0;
	size_t   pagePickerRightVisColumns = 0;
	bool     pagePickerSplit          = false;
	IntRect  pageCellRects[kMaxPageGridVisibleCells]{};
	uint64_t pageCellIndices[kMaxPageGridVisibleCells]{};  // 0-based shared page index (or parent tab index when !pageCellIsShared[i])
	bool     pageCellIsShared[kMaxPageGridVisibleCells]{}; // true = Shared subpage, false = Parent tab (0=Personal, 2=Gems, 3=Materials, 4=Runes)
	size_t   pageCellCount        = 0;
	size_t   pagePickerTotalPages = 0;
	size_t   pagePickerLeftPages  = 0;   // split layout: pages [0, leftPages) belong to the left rail
	size_t   pagePickerScrollRow  = 0;
	size_t   pagePickerColumns    = StashGrid::Columns;
	size_t   pagePickerTotalRows  = 0;
	size_t   pagePickerVisRows    = 0;

    [[nodiscard]] bool UsesRightPagePicker(uint64_t page) const noexcept {
        return pagePickerSplit && pagePickerRightTotalRows && page >= pagePickerLeftPages;
    }

    [[nodiscard]] bool IsSharedPageCellFullyVisible(uint64_t page) const noexcept {
        if (!valid || !pagePickerOpen) return false;
        const auto& viewport = UsesRightPagePicker(page) ? pagePickerRightBox : pagePickerBox;
        for (size_t i = 0; i < pageCellCount; ++i) {
            if (pageCellIsShared[i] && pageCellIndices[i] == page) {
                return viewport.FullyContains(pageCellRects[i]);
            }
        }
        return false;
    }
};

// Pure string & command helpers (implemented in native.cpp, tested in unit_tests.cpp)
auto Utf8ToWideWithAcpFallback(std::string_view input) -> std::wstring;
auto Utf8ToWideStrict(const char* input) -> std::wstring;
auto WideToUtf8Strict(std::wstring_view input, std::string& outUtf8) -> bool;
auto NormalizeWideTooltipLine(std::wstring_view raw) -> std::wstring;
auto ParseSlashPageCommand(std::wstring_view query) noexcept -> SlashPageCommand;
auto FormatSlashPagePrompt(const SlashPageCommand& cmd) -> std::wstring;
void AdjustDropdownSelectionAndScroll(
	size_t  matchCount,
	size_t  visibleCapacity,
	size_t  desiredIndex,
	size_t& inOutSelectedIndex,
	size_t& inOutScrollOffset) noexcept;
//------------------------------------------------------------------------------
// Page tab colours
//
// A page cell can carry its own text colour (number + name). `0` means "not set"
// and falls back to the default parchment colour, so it is never written to the
// TOML file. Anything else is stored as 0xRRGGBB and written as "#RRGGBB", which
// also lets a user hand-edit an arbitrary colour the palette does not offer.
//
// 24 custom colors in four rows, with a separate default-color control.
inline constexpr std::size_t kTabColorPaletteSize = 24;
inline constexpr std::uint32_t kTabColorPalette[kTabColorPaletteSize] = {
	0xFFFFFF, 0x6E6EFF, 0xFFFF64, 0xC9B57B, 0x00FF00, 0xAE00FF,
	0xFFAA00, 0x86C7FF, 0xD24242, 0xFF84FF, 0x6D6D6D, 0xCB6333,
	0xFFA58E, 0xFFC16D, 0xCCFF00, 0xB1E074, 0x67E4A5, 0x59DDD4,
	0x78DAFF, 0xA0AEFF, 0xC49AF5, 0x00FF99, 0xEF819F, 0xDFE5EF,
};
inline constexpr int kTabColorPaletteColumns = 6;
inline constexpr int kTabColorDefaultIndex = static_cast<int>(kTabColorPaletteSize);
inline constexpr float kChinesePaletteFontSize = 19.f;

struct TabColorPanel {
	IntRect panel{};
	int swatch{}, gap{}, pad{}, defaultHeight{};

	void Resize(float scale, bool chinese = false) noexcept {
		const auto pixels = [scale](int units) { return std::max(1, static_cast<int>(std::lround(units * scale))); };
		swatch = pixels(22);
		defaultHeight = chinese ? pixels(24) : swatch;
		gap = pixels(4);
		pad = std::max(4, pixels(8));
		panel.width = kTabColorPaletteColumns * swatch + (kTabColorPaletteColumns - 1) * gap + 2 * pad;
		panel.height = defaultHeight + 4 * swatch + 4 * gap + 2 * pad;
	}

	IntRect Bounds(int index) const noexcept {
		const int x = panel.x + pad;
		const int y = panel.y + pad;
		const int stride = swatch + gap;
		if (index == kTabColorDefaultIndex)
			return {x, y, panel.width - 2 * pad, defaultHeight};
		return {x + (index % kTabColorPaletteColumns) * stride,
		        y + defaultHeight + gap + (index / kTabColorPaletteColumns) * stride, swatch, swatch};
	}

	int Hit(int x, int y) const noexcept {
		if (!panel.IsValid() || !panel.Contains(x, y)) return -1;
		for (int index = 0; index <= kTabColorDefaultIndex; ++index)
			if (Bounds(index).Contains(x, y)) return index;
		return -1;
	}
};

struct StashSearchConfig {
	GridPreferences preferences;
	bool                                           tabFlyoutExpanded = false;
	std::wstring                                   personalTabName;
	std::vector<std::pair<uint64_t, std::wstring>> sharedTabNames;  // (0-based shared page index, custom label)
	std::uint32_t                                  personalTabColor = 0; // 0xRRGGBB, 0 = default
	std::vector<std::pair<uint64_t, std::uint32_t>> sharedTabColors;     // (0-based shared page index, 0xRRGGBB)
};

auto ParseStashSearchConfig(std::string_view tomlText, bool defaultExpanded = false) -> StashSearchConfig;
auto SerializeStashSearchConfig(std::string_view existingToml, const StashSearchConfig& cfg) -> std::string;
auto ParseTabFlyoutExpandedConfig(std::string_view tomlText, bool defaultValue = false) noexcept -> bool;
auto UpdateTabFlyoutExpandedConfig(std::string_view tomlText, bool expanded) -> std::string;

} // namespace StashSearch

