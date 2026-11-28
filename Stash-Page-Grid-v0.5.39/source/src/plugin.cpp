#include <array>
#include <optional>
#include "stash_texture_overlay.hpp"
#include "stash_skin.hpp"
#include "material_deposit.hpp"
#include "material_deposit_native.hpp"
#include "native.h"
#include "native_paging.hpp"
#include "native_direct.hpp"
#include "stash_search.h"
#include "oc_stash_lookup.hpp"
#include "search_selection_glow.hpp"
#include "standalone/ui_localization.hpp"
#include <D2RLPlugin/api.h>
#include <imm.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>
#include <limits>

namespace StashSearch {
namespace {

// Global plugin state (mirrors .data 0x1b000..0x1b4f0)
std::mutex               g_StateMutex;
std::wstring             g_QueryText;                        // 0x1b050..0x1b068
std::wstring             g_EditSyncedQuery;                  // 0x1b070..0x1b088
std::wstring             g_TabLabelPersonal  = L"Personal";
std::wstring             g_TabLabelGems      = L"Gems";
std::wstring             g_TabLabelMaterials = L"Materials";
std::wstring             g_TabLabelRunes     = L"Runes";
std::wstring             g_ImeCompositionText;               // 0x1b0b0..0x1b0c8
std::atomic<bool>        g_MatchesDirty{ true };             // 0x1b0d0
std::atomic<uint64_t>    g_QueryGeneration{ 1 };             // 0x1b0d8
using MatchList = std::vector<MatchEntry>;
const auto kEmptyMatches = std::make_shared<const MatchList>();
auto g_Matches = kEmptyMatches;

bool                     g_PendingJumpIsShared  = false;     // 0x1b248
uint64_t                 g_PendingJumpPageIndex = 0;         // 0x1b250
bool                     g_PendingJumpClearFlag = false;     // 0x1b258
uint32_t                 g_PendingJumpRetryCount = 0;        // 0x1b25c
bool                     g_HasPendingJump       = false;     // 0x1b260

bool                     g_IsFocused            = false;     // 0x1b268
bool                     g_PlaceholderResolved  = false;     // 0x1b269
bool                     g_ImeComposing         = false;     // 0x1b26a
std::atomic<bool>        g_ShuttingDown{ false };            // 0x1b26b
std::atomic<bool>        g_WorkerReady{ false };             // 0x1b26c
std::atomic<bool>        g_WorkerFocusRequested{ false };    // 0x1b26d
bool                     g_SuppressEditSync     = false;     // 0x1b26e

uint32_t                 g_ImeCursorStart       = 0;         // 0x1b270
uint32_t                 g_ImeCursorEnd         = 0;         // 0x1b274
uint32_t                 g_ImeCursorPos         = 0;         // 0x1b278
uint32_t                 g_SelStart             = 0;
uint32_t                 g_SelEnd               = 0;
size_t                   g_SelectedIndex        = 0;         // 0x1b280
bool                     g_SearchKeyboardSelection = false;
size_t                   g_ScrollOffset         = 0;         // 0x1b288
bool                     g_WasPanelActive          = false;
bool                     g_PlaceholderSelected     = false;
bool                     g_PlaceholderCleared      = false;
bool                     g_SelectAllOnFocus        = false;
bool                     g_PagePickerOpen          = false;
bool                     g_PersistedPagePickerOpen = false;
size_t                   g_PagePickerScrollRow     = 0;
size_t                   g_PagePickerRightScrollRow = 0;
size_t                   g_PagePickerScrollCol     = 0;
size_t                   g_PagePickerRightScrollCol = 0;
bool                     g_PendingCenterPagePicker = false;
size_t                   g_PendingCenterPageIndex  = 0;
int32_t                  g_PendingWheelSteps    = 0;
int32_t                  g_PendingParentTabWheelSteps = 0;

std::wstring                                   g_CustomPersonalTabName;
std::vector<std::pair<uint64_t, std::wstring>> g_CustomSharedTabNames;
bool                                           g_IsRenamingTab        = false;
bool                                           g_RenamingTabIsShared  = true;
uint64_t                                       g_RenamingTabPageIndex = 0;
std::wstring                                   g_TabRenameText;

// Page colours (0 = default parchment). Parallel to the tab-name containers above
// so a page can be coloured without carrying a custom name.
uint32_t                                   g_CustomPersonalTabColor = 0;
std::vector<std::pair<uint64_t, uint32_t>> g_CustomSharedTabColors;
// Colour palette state. Opened together with the rename editor on right click.
bool     g_TabColorPickerOpen    = false;
bool     g_TabColorPickerShared  = true;
uint64_t g_TabColorPickerPage    = 0;
int      g_TabColorPickerHover   = -1;
TabColorPanel g_TabColorPickerGeometry{};
uint32_t g_TabColorPickerCurrent = 0;

enum class ScrollbarDragMode : uint8_t {
	None            = 0,
	PagePicker      = 1,
	SearchDropdown  = 2,
	PagePickerRight = 3,
	PagePickerH     = 4,
	PagePickerRightH = 5,
};
std::atomic<uint8_t>     g_ScrollbarDragMode{ 0 };
int                      g_ScrollbarDragGrabOffsetY = 0;
int                      g_SearchDragTrackY = 0;
int                      g_SearchDragTravel = 0;
int                      g_ScrollbarDragGrabOffsetX = 0;


SearchBarLayout          g_CurrentLayout{};                  // 0x1b290..0x1b3a0
uint64_t                 g_LastRenderTickMs     = 0;         // 0x1b3a8
uint64_t                 g_BuiltGeneration      = 0;         // 0x1b3b0
uint64_t                 g_LastBuildTickMs      = 0;         // 0x1b3b8
uint64_t g_LastSearchScrollTickMs = 0;
uint64_t                 g_LastTabSwitchTickMs  = 0;

std::atomic<DWORD>       g_WorkerThreadId{ 0 };              // 0x1b3c0
HANDLE                   g_WorkerThreadHandle   = nullptr;   // 0x1b3c8
HANDLE                   g_WorkerReadyEvent     = nullptr;   // 0x1b3d0
HHOOK                    g_MouseHook            = nullptr;   // 0x1b3d8
HKL g_LastEditorKeyboardLayout{};
bool g_EditorFocusLogged=false;
HHOOK                    g_KeyboardHook         = nullptr;   // 0x1b3e0
HWND                     g_EditHwnd             = nullptr;   // 0x1b3e8
uint8_t                  g_ForwardedKeyDown[256]{};          // 0x1b3f0..0x1b4ef
WNDPROC                  g_OriginalEditWndProc  = nullptr;   // 0x1b4f0
const D2RL::PluginContext* g_PluginCtx          = nullptr;
GridPreferences g_GridPreferences;
std::atomic<bool>        g_LoggedFirstStashFrame{ false };

constexpr uint64_t kLayoutActiveTimeoutMs  = 301;  // 0x12d ms in 0xC2B0 / 0xE620
constexpr uint64_t kPeriodicRefreshMs      = 3000; // 3000 ms in 0xE460
constexpr uint64_t kMinTabSwitchIntervalMs = 120;  // Coalesce rapid tab/page switches to prevent D2Render texture-cache & widget lifecycle thrashing

// 0xF5E0: Clears match list and bumps query generation (caller holds g_StateMutex)
struct SelectedSearchItem { bool shared{}; uint64_t page{}; uint32_t id{}; uint64_t animationStart{}; };
SelectedSearchItem g_ClickedSearchItem{};
bool g_SearchResultsPinned = false;

void MarkQueryChangedLocked() noexcept {
    g_ClickedSearchItem = {};
    g_SearchResultsPinned = false;
	g_Matches = kEmptyMatches;
	g_HasPendingJump = false;
	g_EditSyncedQuery.clear();
	g_SelectedIndex = 0;
	g_SearchKeyboardSelection = false;
	g_ScrollOffset  = 0;
	g_QueryGeneration.fetch_add(1, std::memory_order_seq_cst);
	g_MatchesDirty.store(true, std::memory_order_release);
}

// 0xC2B0: Checks whether BankPanel was rendered within the last 301ms (caller holds g_StateMutex)
auto IsSearchBarActiveLocked(uint64_t nowTickMs) noexcept -> bool {
	if (!g_ShuttingDown.load(std::memory_order_acquire) &&
		g_CurrentLayout.valid &&
        (!StashTexture::Ready() || StashTexture::FrameVisible()) &&
		g_LastRenderTickMs != 0 &&
		nowTickMs >= g_LastRenderTickMs &&
		(nowTickMs - g_LastRenderTickMs) < kLayoutActiveTimeoutMs) {
		return true;
	}
	g_IsFocused     = false;
	g_IsRenamingTab = false;
	g_TabRenameText.clear();
	g_EditSyncedQuery.clear();
	g_ScrollbarDragMode.store(static_cast<uint8_t>(ScrollbarDragMode::None), std::memory_order_release);
	g_ScrollbarDragGrabOffsetY = 0;
	g_ScrollbarDragGrabOffsetX = 0;
	return false;
}

// 0xC220: Thread-safe check whether search bar is currently active and focused
auto IsSearchBarFocusedAndActive() -> bool {
	const uint64_t nowTickMs = GetTickCount64();
	std::lock_guard<std::mutex> lock(g_StateMutex);
	if (g_ShuttingDown.load(std::memory_order_acquire)) {
		return false;
	}
	return IsSearchBarActiveLocked(nowTickMs) && g_IsFocused;
}

// 0xDAB0 / 0xDC50: Updates cached layout and render timestamp
void ClearCurrentLayout(uint64_t nowTickMs) {
    {std::lock_guard<std::mutex> lock(g_StateMutex);
    g_CurrentLayout = SearchBarLayout{};
    g_LastRenderTickMs = nowTickMs;}
    StashTexture::Invalidate();
}

void UpdateCurrentLayout(const SearchBarLayout& layout, bool valid, uint64_t nowTickMs) {
	std::lock_guard<std::mutex> lock(g_StateMutex);
	g_CurrentLayout       = layout;
	g_CurrentLayout.valid = valid;
	g_LastRenderTickMs    = nowTickMs;
}

void DropEditorFocusLocked() noexcept;

void ResetSearchState() {
    g_ShuttingDown.store(true, std::memory_order_release);
    OcStashLookup::generatedTitleJob.store({});
    OcStashLookup::generatedTitles.store({});
    g_WorkerFocusRequested.store(false, std::memory_order_release);
    g_MatchesDirty.store(true, std::memory_order_release);
    g_QueryGeneration.store(1, std::memory_order_release);
    g_BuiltGeneration = g_LastBuildTickMs = g_LastSearchScrollTickMs = 0;

    std::lock_guard<std::mutex> lock(g_StateMutex);
    DropEditorFocusLocked();
    g_QueryText.clear();
    g_Matches = kEmptyMatches;
    g_ClickedSearchItem = {};
    g_SearchResultsPinned = g_HasPendingJump = g_SearchKeyboardSelection = g_WasPanelActive = false;
    g_SelectedIndex = g_ScrollOffset = 0;

    g_PlaceholderResolved = false;
    g_TabLabelPersonal = L"Personal";
    g_TabLabelGems = L"Gems";
    g_TabLabelMaterials = L"Materials";
    g_TabLabelRunes = L"Runes";

    g_PagePickerOpen = g_PersistedPagePickerOpen = g_PendingCenterPagePicker = false;
    g_PagePickerScrollRow = g_PagePickerRightScrollRow = 0;
    g_PagePickerScrollCol = g_PagePickerRightScrollCol = 0;
    g_PendingCenterPageIndex = 0;
    g_PendingWheelSteps = g_PendingParentTabWheelSteps = 0;
    g_ScrollbarDragMode.store(static_cast<uint8_t>(ScrollbarDragMode::None), std::memory_order_release);
    g_ScrollbarDragGrabOffsetX = g_ScrollbarDragGrabOffsetY = 0;

    g_CustomPersonalTabName.clear();
    g_CustomSharedTabNames.clear();
    g_CustomSharedTabColors.clear();
    g_CustomPersonalTabColor = 0;
    g_IsRenamingTab = false;
    g_RenamingTabIsShared = true;
    g_RenamingTabPageIndex = 0;
    g_TabRenameText.clear();

    g_TabColorPickerOpen = false;
    g_TabColorPickerShared = true;
    g_TabColorPickerPage = 0;
    g_TabColorPickerHover = -1;
    g_TabColorPickerGeometry = {};
    g_TabColorPickerCurrent = 0;
    g_CurrentLayout = {};
    g_LastRenderTickMs = g_LastTabSwitchTickMs = 0;
}

std::wstring TrimTabNameWhitespace(std::wstring_view input) {
    constexpr auto space = L" \t\r\n";
    const auto first = input.find_first_not_of(space);
    if (first == input.npos) return {};
    return std::wstring(input.substr(first, input.find_last_not_of(space) - first + 1));
}

template<class Records>
auto FindPageRecord(Records& records, uint64_t page) {
    return std::lower_bound(records.begin(), records.end(), page,
        [](const auto& record, uint64_t idx) { return record.first < idx; });
}

template<class T>
bool UpdateSharedPageRecord(std::vector<std::pair<uint64_t, T>>& records, uint64_t page, T value) {
    const auto found = FindPageRecord(records, page);
    if (found == records.end() || found->first != page) {
        if (value == T{}) return false;
        records.emplace(found, page, std::move(value));
        return true;
    }
    if (value == T{}) {
        records.erase(found);
        return true;
    }
    if (value == found->second) return false;
    found->second = std::move(value);
    return true;
}

std::wstring GetCustomSharedTabNameLocked(uint64_t page) {
    const auto found = FindPageRecord(g_CustomSharedTabNames, page);
    return found != g_CustomSharedTabNames.end() && found->first == page ? found->second : std::wstring{};
}

uint32_t GetTabColorLocked(bool shared, uint64_t page) {
    if (!shared) return g_CustomPersonalTabColor;
    const auto found = FindPageRecord(g_CustomSharedTabColors, page);
    return found != g_CustomSharedTabColors.end() && found->first == page ? found->second : 0;
}

bool SetTabColorLocked(bool shared, uint64_t page, uint32_t color) {
    return shared ? UpdateSharedPageRecord(g_CustomSharedTabColors, page, color)
                  : std::exchange(g_CustomPersonalTabColor, color) != color;
}

bool SetCustomTabNameLocked(bool shared, uint64_t page, std::wstring_view input) {
    auto name = TrimTabNameWhitespace(input);
    bool changed = false;
    if (shared) {
        changed = UpdateSharedPageRecord(g_CustomSharedTabNames, page, std::move(name));
    } else if (!page && g_CustomPersonalTabName != name) {
        g_CustomPersonalTabName.swap(name);
        changed = true;
    }
    if (changed) g_MatchesDirty.store(true, std::memory_order_release);
    return changed;
}

bool CommitActiveTabRenameLocked() {
    if (!std::exchange(g_IsRenamingTab, false)) return false;
    return SetCustomTabNameLocked(g_RenamingTabIsShared, g_RenamingTabPageIndex,
                                  std::exchange(g_TabRenameText, std::wstring{}));
}

StashSearchConfig SnapshotPersistedConfigLocked() {
    StashSearchConfig snapshot{};
    snapshot.personalTabName = g_CustomPersonalTabName;
    snapshot.personalTabColor = g_CustomPersonalTabColor;
    snapshot.sharedTabNames = g_CustomSharedTabNames;
    snapshot.sharedTabColors = g_CustomSharedTabColors;
    snapshot.tabFlyoutExpanded = g_PersistedPagePickerOpen;
    return snapshot;
}

// Loads and saves `tab_flyout_expanded` and custom tab names in the user's D2RLoader plugin configuration (`stash-search.toml`)
auto ReadPersistedText(const D2RL::PluginContext* ctx, std::string& text) -> bool {
 std::vector<char> buf(16384);uint32_t required=0;
 bool ok=ctx->ReadConfig(buf.data(),static_cast<uint32_t>(buf.size()),&required);
 if(!ok&&required>buf.size()){buf.resize(static_cast<size_t>(required)+1);ok=ctx->ReadConfig(buf.data(),static_cast<uint32_t>(buf.size()),&required);}
 if(!ok)return false;const auto n=strnlen_s(buf.data(),buf.size());if(n==buf.size())return false;text.assign(buf.data(),n);return true;
}
void LoadPersistedConfig(const D2RL::PluginContext* ctx) noexcept {
 if(!ctx)return;try {(void)ctx->EnsureConfig();std::string text;StashSearchConfig cfg{};
 if(ReadPersistedText(ctx,text))cfg=ParseStashSearchConfig(text,true);else cfg.tabFlyoutExpanded=true;
 std::lock_guard<std::mutex> lock(g_StateMutex);g_PagePickerOpen=cfg.tabFlyoutExpanded||!cfg.preferences.searchEnabled;g_PersistedPagePickerOpen=cfg.tabFlyoutExpanded;g_CustomPersonalTabName=std::move(cfg.personalTabName);g_CustomSharedTabNames=std::move(cfg.sharedTabNames);g_CustomPersonalTabColor=cfg.personalTabColor;g_CustomSharedTabColors=std::move(cfg.sharedTabColors);g_GridPreferences=std::move(cfg.preferences);
 }catch(...){ctx->LogError("Stash grid: could not load names.");}
}
void SavePersistedConfig(const D2RL::PluginContext* ctx,const StashSearchConfig& cfg) noexcept {
 if(!ctx)return;try{std::string current;if(!ReadPersistedText(ctx,current)){ctx->LogError("Stash grid: config read failed; existing file left intact.");return;}
 const auto updated=SerializeStashSearchConfig(current,cfg);if(!ctx->WriteConfig(updated.c_str()))ctx->LogError("Stash grid: saving names failed.");
 }catch(...){ctx->LogError("Stash grid: saving names failed.");}
}

// 0x9CB0 & 0x9C30: Finds the main game window for the current process
struct GameWindowCandidate {
    DWORD process;
    HWND window{};
    int64_t area{-1};
};

BOOL CALLBACK EvaluateGameWindow(HWND window, LPARAM argument) {
    auto& best = *reinterpret_cast<GameWindowCandidate*>(argument);
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process != best.process || !IsWindowVisible(window) || GetWindow(window, GW_OWNER))
        return TRUE;
    RECT client{};
    if (GetClientRect(window, &client)) {
        const int64_t area = static_cast<int64_t>(std::max(0L, client.right - client.left)) *
                             std::max(0L, client.bottom - client.top);
        if (area >= best.area) best = {process, window, area};
    }
    return TRUE;
}

HWND FindGameWindow() noexcept {
    GameWindowCandidate best{GetCurrentProcessId()};
    if (const HWND foreground = GetForegroundWindow()) {
        DWORD process = 0;
        GetWindowThreadProcessId(foreground, &process);
        if (process == best.process) return foreground;
    }
    EnumWindows(EvaluateGameWindow, reinterpret_cast<LPARAM>(&best));
    return best.window;
}

void SyncWorkerThreadKeyboardState() noexcept {
    if (GetFocus() != g_EditHwnd) {
        if (const HWND game = FindGameWindow()) {
            const DWORD thread = GetWindowThreadProcessId(game, nullptr);
            const HKL layout = g_LastEditorKeyboardLayout ? g_LastEditorKeyboardLayout :
                (thread ? GetKeyboardLayout(thread) : nullptr);
            if (layout && layout != GetKeyboardLayout(0)) ActivateKeyboardLayout(layout, 0);
        }
    }

    std::array<BYTE, 256> state{};
    if (!GetKeyboardState(state.data())) state.fill(0);
    for (const int key : {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL,
                         VK_MENU, VK_LMENU, VK_RMENU}) {
        state[key] = static_cast<BYTE>((state[key] & 0x7f) | ((GetAsyncKeyState(key) >> 8) & 0x80));
    }
    for (const int key : {VK_CAPITAL, VK_NUMLOCK}) {
        state[key] = static_cast<BYTE>((state[key] & 0xfe) | (GetKeyState(key) & 1));
    }
    SetKeyboardState(state.data());
}

struct EditorSelection {
    DWORD begin = 0;
    DWORD end = 0;

    bool HasRange() const noexcept { return begin != end; }
};

EditorSelection GetEditorSelection(HWND edit) noexcept {
    EditorSelection range;
    SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&range.begin),
                 reinterpret_cast<LPARAM>(&range.end));
    return range;
}

void SyncEditControlText(HWND window) {
    if (!window || g_SuppressEditSync) return;
    const int length = GetWindowTextLengthW(window);
    if (length < 0 || length == INT_MAX) return;
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(window, value.data(), length + 1);
    if (copied < 0) return;
    value.resize(static_cast<size_t>(copied));

    size_t limit;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        limit = g_IsRenamingTab ? kMaxTabNameChars : kMaxQueryChars;
    }
    auto selection = GetEditorSelection(window);
    if (value.size() > limit) {
        auto end = limit;
        if (end && value[end - 1] >= 0xD800 && value[end - 1] <= 0xDBFF) --end;
        value.resize(end);
        selection.begin = std::min(selection.begin, static_cast<DWORD>(end));
        selection.end = std::min(selection.end, static_cast<DWORD>(end));
        g_SuppressEditSync = true;
        const BOOL accepted = SetWindowTextW(window, value.c_str());
        g_SuppressEditSync = false;
        SendMessageW(window, EM_SETSEL, selection.begin, selection.end);
        if (!accepted) return;
    }

    const auto active = g_WorkerFocusRequested.load(std::memory_order_acquire);
    const auto tick = GetTickCount64();
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (!active || !g_IsFocused || !IsSearchBarActiveLocked(tick)) return;
    const auto lengthInUnits = static_cast<uint32_t>(value.size());
    g_SelStart = std::min<uint32_t>(std::min(selection.begin, selection.end), lengthInUnits);
    g_SelEnd = std::min<uint32_t>(std::max(selection.begin, selection.end), lengthInUnits);
    if (g_IsRenamingTab) {
        g_TabRenameText = value;
    } else {
        const bool changed = g_QueryText != value;
        if (changed || !value.empty()) {
            g_PlaceholderSelected = false;
            g_PlaceholderCleared = true;
        }
        if (changed) {
            g_QueryText = value;
            MarkQueryChangedLocked();
        }
    }
    g_EditSyncedQuery = std::move(value);
}

void CenterPagePickerOnSharedPageLocked(size_t page, size_t knownPages = 0) noexcept {
    g_PendingCenterPageIndex = page;
    g_PendingCenterPagePicker = true;
    const auto& grid = g_CurrentLayout;
    if (grid.UsesRightPagePicker(page)) {
        const auto localPage = page - grid.pagePickerLeftPages;
        g_PagePickerRightScrollRow = StashGrid::CenterScroll(localPage, grid.pagePickerRightTotalRows,
            grid.pagePickerRightVisRows, grid.pagePickerRightColumns);
    } else {
        const auto total = grid.pagePickerTotalRows ? grid.pagePickerTotalRows : knownPages / 3 + (knownPages % 3 != 0);
        const auto visible = grid.pagePickerVisRows ? grid.pagePickerVisRows : kMaxPageGridVisibleRows;
        g_PagePickerScrollRow = StashGrid::CenterScroll(page, total, visible, grid.pagePickerColumns);
    }
}

void UpdatePagePickerForSearchTargetLocked(size_t page) noexcept {
    const auto& grid = g_CurrentLayout;
    if (grid.IsSharedPageCellFullyVisible(page)) {
        g_PendingCenterPagePicker = false;
        return;
    }

    CenterPagePickerOnSharedPageLocked(page);
    if (!grid.valid || !grid.pagePickerOpen) return;

    const bool right = grid.UsesRightPagePicker(page);
    const auto columns = right ? grid.pagePickerRightColumns : grid.pagePickerColumns;
    const auto visible = right ? grid.pagePickerRightVisColumns : grid.pagePickerVisColumns;
    if (!visible || visible >= columns) return;

    const auto localPage = right ? page - grid.pagePickerLeftPages : page;
    const auto column = localPage % columns;
    auto& offset = right ? g_PagePickerRightScrollCol : g_PagePickerScrollCol;
    if (column < offset) {
        offset = column;
    } else if (column - offset >= visible) {
        offset = column - visible + 1;
    }
}

void RequestEditorFocus(bool active) noexcept;
void ClearCompositionLocked() noexcept;

void QueueStashJumpLocked(bool shared, uint64_t page, bool clearQuery = false) {
    g_PendingJumpPageIndex = page;
    g_PendingJumpIsShared = shared;
    g_PendingJumpRetryCount = 0;
    g_PendingJumpClearFlag = clearQuery;
    g_HasPendingJump = true;
}

void OpenSearchTargetLocked(const MatchEntry& match, uint64_t now) {
    const auto target = match.target;
    g_SearchKeyboardSelection = false;
    g_SearchResultsPinned = true;
    g_ClickedSearchItem = {target.isShared, target.pageIndex, match.itemId, now};
    QueueStashJumpLocked(target.isShared, target.pageIndex);
    if (target.isShared) UpdatePagePickerForSearchTargetLocked(static_cast<size_t>(target.pageIndex));
    g_IsFocused = false;
    g_EditSyncedQuery.clear();
    g_SelStart = g_SelEnd = 0;
    ClearCompositionLocked();
}

bool HandleEnterKey() {
    std::optional<StashSearchConfig> toSave;
    bool releaseEditor = false;
    const auto now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!g_IsFocused || !IsSearchBarActiveLocked(now)) return false;
        if (g_IsRenamingTab) {
            if (CommitActiveTabRenameLocked()) toSave = SnapshotPersistedConfigLocked();
            DropEditorFocusLocked();
            releaseEditor = true;
        } else if (g_SearchKeyboardSelection && g_SelectedIndex < g_Matches->size()) {
            const auto& match = (*g_Matches)[g_SelectedIndex];
            if (match.hasTarget) {
                OpenSearchTargetLocked(match, now);
                releaseEditor = true;
            }
        }
    }
    if (toSave) SavePersistedConfig(g_PluginCtx, *toSave);
    if (releaseEditor) RequestEditorFocus(false);
    return true;
}

bool HandleNavigationKey(uint32_t key) {
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (!g_IsFocused || !IsSearchBarActiveLocked(GetTickCount64())) return false;
    if (g_IsRenamingTab) return true;
    if (key != VK_UP && key != VK_DOWN && key != VK_PRIOR && key != VK_NEXT) return false;
    const size_t count = g_Matches->size();
    if (!count || !g_Matches->front().hasTarget) return true;

    const size_t visible = g_CurrentLayout.visibleRowCount ? g_CurrentLayout.visibleRowCount : 4;
    size_t next = g_SelectedIndex;
    if (!std::exchange(g_SearchKeyboardSelection, true)) {
        next = std::min(g_ScrollOffset, count - 1);
    } else {
        const size_t distance = key == VK_PRIOR || key == VK_NEXT ? visible : 1;
        if (key == VK_PRIOR || key == VK_UP) {
            next -= std::min(next, distance);
        } else if (next < count) {
            next += std::min(count - 1 - next, distance);
        }
    }
    const auto& pageModel = g_CurrentLayout.originalDropdown;
    if (pageModel && pageModel->windows.size() == count) {
        g_SelectedIndex = std::min(next, count - 1);
        g_ScrollOffset = pageModel->Reveal(g_ScrollOffset, g_SelectedIndex);
    } else {
        AdjustDropdownSelectionAndScroll(count, visible, next, g_SelectedIndex, g_ScrollOffset);
    }
    return true;
}

// Real game-child EDIT focus, matching the original working input route.
auto FocusEditorWindow(HWND game,HWND target) noexcept -> bool {
 if(!IsWindow(game)||!IsWindow(target))return false;
 const DWORD gameTid=GetWindowThreadProcessId(game,nullptr),own=GetCurrentThreadId();
 const bool attach=gameTid!=own;
 if(attach&&!AttachThreadInput(own,gameTid,TRUE))return false;
 SetFocus(target);const bool focused=GetFocus()==target;
 if(attach)AttachThreadInput(own,gameTid,FALSE);
 return focused;
}
auto ActiveEditorRect() -> IntRect {
 std::lock_guard<std::mutex> lock(g_StateMutex);auto rect=g_CurrentLayout.searchTextRect;
 if(g_IsRenamingTab)for(size_t i=0;i<g_CurrentLayout.pageCellCount;++i)
  if(g_CurrentLayout.pageCellIsShared[i]==g_RenamingTabIsShared&&g_CurrentLayout.pageCellIndices[i]==g_RenamingTabPageIndex){rect=g_CurrentLayout.pageCellRects[i];break;}
 return rect;
}
void PositionEditorAndIme() {
 if(!g_EditHwnd||!IsWindow(g_EditHwnd))return;const auto rect=ActiveEditorRect();if(!rect.IsValid())return;
 SetWindowPos(g_EditHwnd,nullptr,rect.x,rect.y,1,1,SWP_NOACTIVATE|SWP_NOZORDER);
 HIMC ime=ImmGetContext(g_EditHwnd);if(!ime)return;
 COMPOSITIONFORM comp{};comp.dwStyle=CFS_POINT;comp.ptCurrentPos={0,rect.height+3};ImmSetCompositionWindow(ime,&comp);
 CANDIDATEFORM cand{};cand.dwIndex=0;cand.dwStyle=CFS_EXCLUDE;cand.ptCurrentPos={0,rect.height+3};cand.rcArea={0,0,rect.width,rect.height};ImmSetCandidateWindow(ime,&cand);ImmReleaseContext(g_EditHwnd,ime);
}
void UnfocusAndHideEditControl() noexcept {
 std::memset(g_ForwardedKeyDown,0,sizeof(g_ForwardedKeyDown));g_WorkerFocusRequested.store(false,std::memory_order_release);
 if(!g_EditHwnd||!IsWindow(g_EditHwnd))return;
 g_LastEditorKeyboardLayout=GetKeyboardLayout(0);
 HIMC ime=ImmGetContext(g_EditHwnd);if(ime){ImmNotifyIME(ime,NI_COMPOSITIONSTR,CPS_CANCEL,0);ImmReleaseContext(g_EditHwnd,ime);} // Keep IME open/conversion state.
 const HWND game=GetParent(g_EditHwnd);
 if(!g_ShuttingDown.load(std::memory_order_acquire)&&GetFocus()==g_EditHwnd&&GetForegroundWindow()==game)FocusEditorWindow(game,game);
 ShowWindow(g_EditHwnd,SW_HIDE);
}

// 0x6850: Restores WndProc and destroys the hidden EDIT control
void DestroyEditControl() noexcept {
	const HWND hwnd = g_EditHwnd;
	g_EditHwnd      = nullptr;
	if (hwnd != nullptr && IsWindow(hwnd)) {
		SendMessageW(hwnd, kWorkerMsgDestroyEdit, 0, 0);
	} else {
		g_OriginalEditWndProc = nullptr;
	}
}

// 0x9530: Subclassed WndProc for the hidden EDIT control
void SetSearchPlaceholderSelection(bool selected) {
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (g_IsRenamingTab) return;
    g_PlaceholderCleared = !selected;
    g_PlaceholderSelected = selected;
}

void SelectAllEditorText(HWND edit) {
    if (GetWindowTextLengthW(edit) == 0) {
        SetSearchPlaceholderSelection(true);
    }
    SendMessageW(edit, EM_SETSEL, 0, -1);
    SyncEditControlText(edit);
}

void ClearCompositionLocked() noexcept {
    g_ImeCursorStart = g_ImeCursorEnd = g_ImeCursorPos = 0;
    g_ImeComposing = false;
    g_ImeCompositionText.clear();
}

void CancelEditor(LPARAM keyState) {
    const auto now = GetTickCount64();
    bool dismissStash = true;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (IsSearchBarActiveLocked(now)) {
            dismissStash = !(g_IsRenamingTab || !g_QueryText.empty() ||
                             g_PlaceholderSelected || g_PlaceholderCleared);
            if (g_IsRenamingTab) {
                g_TabRenameText.clear();
                g_IsRenamingTab = false;
            } else if (!g_QueryText.empty()) {
                g_QueryText.clear();
                MarkQueryChangedLocked();
            }
            g_IsFocused = g_PlaceholderCleared = g_PlaceholderSelected = g_SelectAllOnFocus = false;
            g_EditSyncedQuery.clear();
            g_SelStart = g_SelEnd = 0;
            ClearCompositionLocked();
        }
    }
    g_WorkerFocusRequested.store(false, std::memory_order_release);
    UnfocusAndHideEditControl();
    if (!dismissStash) return;
    ClearCurrentLayout(now);
    if (const HWND game = FindGameWindow(); game && IsWindow(game)) {
        PostMessageW(game, WM_KEYDOWN, VK_ESCAPE, keyState);
        constexpr LPARAM releaseBits = 0xC0000000;
        PostMessageW(game, WM_KEYUP, VK_ESCAPE, keyState | releaseBits);
    }
}

bool IsDropdownNavigation(WPARAM key) noexcept {
    switch (key) {
    case VK_DOWN: case VK_UP: case VK_NEXT: case VK_PRIOR:
        return true;
    default:
        return false;
    }
}

enum class EditorKeyAction { Dispatch, Consume, DispatchWithoutSync };

EditorKeyAction EditorKeyPressed(HWND edit, WPARAM key, LPARAM keyState) {
    if (IsDropdownNavigation(key) || key == VK_ESCAPE || key == VK_RETURN) {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (g_ImeComposing) return EditorKeyAction::DispatchWithoutSync;
    }
    switch (key) {
    case VK_ESCAPE:
        CancelEditor(keyState);
        return EditorKeyAction::Consume;
    case VK_RETURN:
        HandleEnterKey();
        return EditorKeyAction::Consume;
    case VK_TAB:
        return EditorKeyAction::Consume;
    case 'A':
        if (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
            SelectAllEditorText(edit);
            return EditorKeyAction::Consume;
        }
        break;
    case VK_BACK: case VK_DELETE: {
        const EditorSelection selection = GetEditorSelection(edit);
        const DWORD boundary = key == VK_BACK ? 0 : static_cast<DWORD>(GetWindowTextLengthW(edit));
        const bool noCharacter = key == VK_BACK ? selection.begin == 0 : selection.begin >= boundary;
        if (!selection.HasRange() && noCharacter) {
            SetSearchPlaceholderSelection(false);
            SyncEditControlText(edit);
            return EditorKeyAction::Consume;
        }
        break;
    }
    case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END:
        if (GetWindowTextLengthW(edit) == 0) SetSearchPlaceholderSelection(false);
        break;
    default:
        if (IsDropdownNavigation(key)) {
            HandleNavigationKey(static_cast<uint32_t>(key));
            return EditorKeyAction::Consume;
        }
        break;
    }
    return EditorKeyAction::Dispatch;
}

bool ConsumeEditorChar(HWND edit, WPARAM character) {
    switch (character) {
    case 1:
        SelectAllEditorText(edit);
        return true;
    case VK_BACK: {
        const EditorSelection selection = GetEditorSelection(edit);
        return selection.begin == 0 && !selection.HasRange();
    }
    case 0x03: case 0x16: case 0x18: case 0x1A:
        return false;
    default:
        if (character < 0x20 || character == 0x7F) return true;
    }
    int limit;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        limit = static_cast<int>(g_IsRenamingTab ? kMaxTabNameChars : kMaxQueryChars);
    }
    return GetWindowTextLengthW(edit) >= limit && !GetEditorSelection(edit).HasRange();
}

void RefreshEditorComposition(HWND edit) {
    std::wstring composition;
    uint32_t cursorPosition = 0;
    if (const HIMC context = ImmGetContext(edit)) {
        const LONG bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
        if (bytes > 0) {
            composition.resize(static_cast<size_t>(bytes) / sizeof(wchar_t));
            const LONG written = ImmGetCompositionStringW(context, GCS_COMPSTR, composition.data(),
                                                           static_cast<DWORD>(bytes));
            if (written < 0) composition.clear();
        }
        const LONG index = ImmGetCompositionStringW(context, GCS_CURSORPOS, nullptr, 0);
        cursorPosition = static_cast<uint32_t>(std::max(0L, index));
        ImmReleaseContext(edit, context);
    }
    const EditorSelection selection = GetEditorSelection(edit);
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_ImeComposing = !composition.empty();
    g_ImeCompositionText.swap(composition);
    g_ImeCursorStart = selection.begin;
    g_ImeCursorEnd = selection.end;
    g_ImeCursorPos = cursorPosition;
}

LRESULT CALLBACK SubclassedEditWndProc(HWND edit, UINT message, WPARAM key, LPARAM data) {
    const WNDPROC original = g_OriginalEditWndProc;
    const auto dispatch = [&] {
        return original ? CallWindowProcW(original, edit, message, key, data)
                        : DefWindowProcW(edit, message, key, data);
    };
    switch (message) {
    case kWorkerMsgDestroyEdit:
        if (original) SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original));
        g_OriginalEditWndProc = nullptr;
        DestroyWindow(edit);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(edit, &paint);
        EndPaint(edit, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_INPUTLANGCHANGE:
        g_LastEditorKeyboardLayout = GetKeyboardLayout(0);
        return dispatch();
    case WM_KEYDOWN:
        switch (EditorKeyPressed(edit, key, data)) {
        case EditorKeyAction::Consume: return 0;
        case EditorKeyAction::DispatchWithoutSync: return dispatch();
        default: break;
        }
        break;
    case WM_CHAR:
        if (ConsumeEditorChar(edit, key)) return 0;
        break;
    case WM_IME_STARTCOMPOSITION:
        {
            std::lock_guard<std::mutex> lock(g_StateMutex);
            g_ImeComposing = true;
        }
        return dispatch();
    case WM_IME_COMPOSITION: {
        const LRESULT result = dispatch();
        RefreshEditorComposition(edit);
        if (data & GCS_RESULTSTR) SyncEditControlText(edit);
        return result;
    }
    case WM_KILLFOCUS: case WM_IME_ENDCOMPOSITION: {
        const bool lostFocus = message == WM_KILLFOCUS;
        {
            std::lock_guard<std::mutex> lock(g_StateMutex);
            ClearCompositionLocked();
            if (lostFocus) g_IsFocused = false;
        }
        if (lostFocus) g_WorkerFocusRequested.store(false, std::memory_order_release);
        const LRESULT result = dispatch();
        if (!lostFocus) SyncEditControlText(edit);
        return result;
    }
    default:
        break;
    }
    const LRESULT result = dispatch();
    switch (message) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: case WM_UNICHAR:
    case WM_PASTE: case WM_CUT: case WM_CLEAR: case WM_SETTEXT:
        SyncEditControlText(edit);
        break;
    default:
        break;
    }
    return result;
}

HWND EnsureGameEditor(HWND game) {
    if (g_EditHwnd && IsWindow(g_EditHwnd)) return g_EditHwnd;
    g_EditHwnd = nullptr;
    g_OriginalEditWndProc = nullptr;
    const HWND window = CreateWindowExW(
        WS_EX_NOPARENTNOTIFY, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 1, 1, game, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return nullptr;

    SendMessageW(window, EM_LIMITTEXT, kMaxQueryChars, 0);
    SetLastError(ERROR_SUCCESS);
    const auto previous = SetWindowLongPtrW(window, GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(SubclassedEditWndProc));
    if (!previous && GetLastError() != ERROR_SUCCESS) {
        DestroyWindow(window);
        return nullptr;
    }
    g_OriginalEditWndProc = reinterpret_cast<WNDPROC>(previous);
    g_EditHwnd = window;
    return window;
}

void SyncHiddenEditWindow() {
    const HWND game = FindGameWindow();
    const HWND window = game ? EnsureGameEditor(game) : nullptr;
    if (!window) return;
    std::wstring text;
    size_t limit = kMaxQueryChars;
    bool selectAll = false;
    bool needsFocus = false, needsText = true;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        needsFocus = g_IsFocused && IsSearchBarActiveLocked(GetTickCount64());
        if (needsFocus) {
            text = g_IsRenamingTab ? g_TabRenameText : g_QueryText;
            limit = g_IsRenamingTab ? kMaxTabNameChars : kMaxQueryChars;
            selectAll = std::exchange(g_SelectAllOnFocus, false);
            needsText = selectAll || text.empty() || text != g_EditSyncedQuery ||
                !g_WorkerFocusRequested.load(std::memory_order_acquire);
        }
    }
    if (!needsFocus) {
        UnfocusAndHideEditControl();
        return;
    }
    SendMessageW(window, EM_LIMITTEXT, limit == kMaxTabNameChars ? 0 : limit, 0);
    if (text.size() > limit) {
        auto end = limit;
        if (end && text[end - 1] >= 0xD800 && text[end - 1] <= 0xDBFF) --end;
        text.resize(end);
    }
    if (needsText) {
        const auto end = static_cast<DWORD>(text.size());
        const DWORD begin = selectAll ? 0 : end;
        g_SuppressEditSync = true;
        SetWindowTextW(window, text.c_str());
        SendMessageW(window, EM_SETSEL, begin, end);
        g_SuppressEditSync = false;
        std::lock_guard<std::mutex> lock(g_StateMutex);
        g_EditSyncedQuery.swap(text);
        g_SelStart = begin;
        g_SelEnd = end;
    }
    PositionEditorAndIme();
    ShowWindow(window, SW_SHOWNOACTIVATE);
    if (GetFocus() != window) {
        SyncWorkerThreadKeyboardState();
        const bool focused = FocusEditorWindow(game, window);
        if (g_PluginCtx && !g_EditorFocusLogged) {
            g_PluginCtx->LogInfo(focused ? "Stash grid: real EDIT keyboard focus acquired for native IME."
                                       : "Stash grid: real EDIT focus request failed.");
            g_EditorFocusLogged = true;
        }
    }
    g_WorkerFocusRequested.store(true, std::memory_order_release);
}

struct DropdownHitResult {
    uint64_t matchIndex{};
    bool hit{};
};

DropdownHitResult HitTestDropdownRowLocked(int x, int y) noexcept {
    const auto& view = g_CurrentLayout;
    const size_t displayed = std::min(view.visibleRowCount, kMaxDropdownVisibleRows);
    for (size_t slot = 0; slot < displayed; ++slot) {
        const size_t entry = view.dropdownMatchIndices[slot];
        if (entry >= g_Matches->size()) continue;
        if (view.dropdownRows[slot].Contains(x, y)) return {entry, true};
    }
    return {};
}

bool HitTestScrollbarRect(const IntRect& box, float scale, int x, int y) noexcept {
    const auto localX = static_cast<int64_t>(x) - box.x;
    const auto localY = static_cast<int64_t>(y) - box.y;
    const auto pad = static_cast<int64_t>(ScaleBorderThickness(6, scale));
    return box.IsValid() && localY >= 0 && localY < box.height &&
           localX >= -pad && localX < box.width + pad;
}

// Updates page-picker or search-dropdown scroll offset from a client Y coordinate during scrollbar drag (caller holds g_StateMutex)
void ApplyScrollbarDragAtYLocked(ScrollbarDragMode mode, int clientY) noexcept {
	if (mode == ScrollbarDragMode::PagePickerH || mode == ScrollbarDragMode::PagePickerRightH) {
		return; // horizontal bars are driven by X, see ApplyScrollbarDragAtXLocked
	}
	if (mode == ScrollbarDragMode::PagePicker || mode == ScrollbarDragMode::PagePickerRight) {
		const bool    right    = mode == ScrollbarDragMode::PagePickerRight;
		const bool    hasBar   = right ? g_CurrentLayout.pagePickerRightHasScrollbar : g_CurrentLayout.pagePickerHasScrollbar;
		const size_t  totalRow = right ? g_CurrentLayout.pagePickerRightTotalRows : g_CurrentLayout.pagePickerTotalRows;
		const size_t  visRows  = right ? g_CurrentLayout.pagePickerRightVisRows : g_CurrentLayout.pagePickerVisRows;
		if (!g_PagePickerOpen || !hasBar || totalRow <= visRows) {
			return;
		}
		g_PendingCenterPagePicker = false;
		const IntRect& track      = right ? g_CurrentLayout.pagePickerRightScrollbarTrack : g_CurrentLayout.pagePickerScrollbarTrack;
		const IntRect& thumb      = right ? g_CurrentLayout.pagePickerRightScrollbarThumb : g_CurrentLayout.pagePickerScrollbarThumb;
		size_t&        scrollRow  = right ? g_PagePickerRightScrollRow : g_PagePickerScrollRow;
		const size_t   maxScroll  = totalRow - visRows;
		const int      availH     = track.height - thumb.height;
		if (availH <= 0 || maxScroll == 0) {
			scrollRow = 0;
			return;
		}
		const int    relY  = std::clamp(clientY - track.y - g_ScrollbarDragGrabOffsetY, 0, availH);
		const double ratio = static_cast<double>(relY) / static_cast<double>(availH);
		scrollRow = std::clamp<size_t>(
			static_cast<size_t>(std::llround(ratio * static_cast<double>(maxScroll))),
			0,
			maxScroll);
	} else if (mode == ScrollbarDragMode::SearchDropdown) {
		const size_t matchCount = g_Matches->size();
        if (!g_CurrentLayout.hasScrollbar || !matchCount) return;
        const auto& original = g_CurrentLayout.originalDropdown;
        const bool variable = original && original->windows.size() == matchCount;
		const IntRect& track     = g_CurrentLayout.scrollbarTrack;
		const IntRect& thumb     = g_CurrentLayout.scrollbarThumb;
		const size_t   maxScroll = std::min(g_CurrentLayout.maxDropdownScroll, matchCount - 1);
		const int      availH    = variable ? g_SearchDragTravel : track.height - thumb.height;
		if (availH <= 0 || maxScroll == 0) {
			g_ScrollOffset = 0;
			return;
		}
        const int origin = variable ? g_SearchDragTrackY : track.y;
		const int    relY      = std::clamp(clientY - origin - g_ScrollbarDragGrabOffsetY, 0, availH);
		const double ratio     = static_cast<double>(relY) / static_cast<double>(availH);
		const size_t newScroll = std::clamp<size_t>(
			static_cast<size_t>(std::llround(ratio * static_cast<double>(maxScroll))),
			0,
			maxScroll);
		g_ScrollOffset = newScroll;
        g_LastSearchScrollTickMs = GetTickCount64();
        const auto visRows = variable ? original->windows[newScroll].count :
            std::min(g_CurrentLayout.visibleRowCount, matchCount - newScroll);
        if (!visRows) return;
		if (g_SelectedIndex < g_ScrollOffset) {
			g_SelectedIndex = g_ScrollOffset;
		} else if (g_SelectedIndex >= g_ScrollOffset + visRows) {
			g_SelectedIndex = g_ScrollOffset + visRows - 1;
		}
	}
}

// Horizontal variant for rails that overflow sideways (caller holds g_StateMutex)
void ApplyScrollbarDragAtXLocked(ScrollbarDragMode mode, int clientX) noexcept {
	const bool    right      = mode == ScrollbarDragMode::PagePickerRightH;
	const bool    hasBar     = right ? g_CurrentLayout.pagePickerRightHasScrollbarH
									 : g_CurrentLayout.pagePickerHasScrollbarH;
	const size_t  totalCols  = right ? g_CurrentLayout.pagePickerRightColumns
									 : g_CurrentLayout.pagePickerColumns;
	const size_t  visCols    = right ? g_CurrentLayout.pagePickerRightVisColumns
									 : g_CurrentLayout.pagePickerVisColumns;
	if (!g_PagePickerOpen || !hasBar || totalCols <= visCols || visCols == 0) {
		return;
	}
	g_PendingCenterPagePicker = false;
	const IntRect& track     = right ? g_CurrentLayout.pagePickerRightScrollbarTrackH
									 : g_CurrentLayout.pagePickerScrollbarTrackH;
	const IntRect& thumb     = right ? g_CurrentLayout.pagePickerRightScrollbarThumbH
									 : g_CurrentLayout.pagePickerScrollbarThumbH;
	size_t&        scrollCol = right ? g_PagePickerRightScrollCol : g_PagePickerScrollCol;
	const size_t   maxScroll = totalCols - visCols;
	const int      availW    = track.width - thumb.width;
	if (availW <= 0 || maxScroll == 0) {
		scrollCol = 0;
		return;
	}
	const int    relX  = std::clamp(clientX - track.x - g_ScrollbarDragGrabOffsetX, 0, availW);
	const double ratio = static_cast<double>(relX) / static_cast<double>(availW);
	scrollCol = std::clamp<size_t>(
		static_cast<size_t>(std::llround(ratio * static_cast<double>(maxScroll))),
		0,
		maxScroll);
}

// Same hit test, but padded vertically instead of horizontally (horizontal bars)
auto HitTestScrollbarRectH(const IntRect& rect, float scale, int x, int y) noexcept -> bool {
	if (!rect.IsValid()) {
		return false;
	}
	const int padY = ScaleBorderThickness(6, scale);
	return y >= (rect.y - padY) && y < (rect.y + rect.height + padY) &&
		   x >= rect.x && x < (rect.x + rect.width);
}

// ---- page colour palette -------------------------------------------------
//
// Keeps the hover highlight in sync while the palette is open.
void UpdateColorPickerHover(POINT screenPt) noexcept {
	{
		std::lock_guard<std::mutex> lock(g_StateMutex);
		if (!g_TabColorPickerOpen) {
			return;
		}
	}
	const HWND foreground = GetForegroundWindow();
	if (foreground == nullptr) {
		return;
	}
	DWORD pid = 0;
	if (GetWindowThreadProcessId(foreground, &pid) == 0 || pid != GetCurrentProcessId()) {
		return;
	}
	POINT clientPt = screenPt;
	if (!ScreenToClient(foreground, &clientPt)) {
		return;
	}
	std::lock_guard<std::mutex> lock(g_StateMutex);
	if (!g_TabColorPickerOpen) {
		return;
	}
	const int index = g_TabColorPickerGeometry.Hit(clientPt.x, clientPt.y);
	if (index != g_TabColorPickerHover) {
		g_TabColorPickerHover = index;
	}
}

// Returns true when the palette ate the click. A miss closes it and lets the
// click continue to the normal handlers.
auto HandleColorPickerClick(int clientX, int clientY) -> bool {
	bool              saveConfig = false;
	StashSearchConfig savedCfg{};
	{
		std::lock_guard<std::mutex> lock(g_StateMutex);
		if (!g_TabColorPickerOpen) {
			return false;
		}
		const int index = g_TabColorPickerGeometry.Hit(clientX, clientY);
		if (index < 0) {
			g_TabColorPickerOpen  = false;
			g_TabColorPickerHover = -1;
			g_TabColorPickerGeometry  = {};
			return false;
		}
		const uint32_t picked = index == kTabColorDefaultIndex ? 0 : kTabColorPalette[index];
		(void)SetTabColorLocked(g_TabColorPickerShared, g_TabColorPickerPage, picked);
		g_TabColorPickerCurrent = picked;
		g_TabColorPickerOpen    = false;
		g_TabColorPickerHover   = -1;
		g_TabColorPickerGeometry    = {};
		saveConfig = true;
		savedCfg   = SnapshotPersistedConfigLocked();
	}
	if (saveConfig) {
		SavePersistedConfig(g_PluginCtx, savedCfg);
	}
	return true;
}

// 0xB670: Handles WM_LBUTTONDOWN in client coordinates
auto PageGridCellAt(const SearchBarLayout& layout, int x, int y) noexcept -> size_t {
    const size_t count = std::min(layout.pageCellCount, kMaxPageGridVisibleCells);
    for (size_t i = 0; i < count; ++i)
        if (layout.pageCellRects[i].Contains(x, y)) return i;
    return count;
}

struct RailPointerTarget {
    ScrollbarDragMode mode;
    const IntRect* track;
    const IntRect* thumb;
    bool enabled;
    bool horizontal;
};

bool StartPageRailDragLocked(const SearchBarLayout& view, int x, int y) {
    const RailPointerTarget rails[] = {
        {ScrollbarDragMode::PagePicker, &view.pagePickerScrollbarTrack, &view.pagePickerScrollbarThumb,
            view.pagePickerHasScrollbar, false},
        {ScrollbarDragMode::PagePickerRight, &view.pagePickerRightScrollbarTrack, &view.pagePickerRightScrollbarThumb,
            view.pagePickerRightHasScrollbar, false},
        {ScrollbarDragMode::PagePickerH, &view.pagePickerScrollbarTrackH, &view.pagePickerScrollbarThumbH,
            view.pagePickerHasScrollbarH, true},
        {ScrollbarDragMode::PagePickerRightH, &view.pagePickerRightScrollbarTrackH, &view.pagePickerRightScrollbarThumbH,
            view.pagePickerRightHasScrollbarH, true},
    };
    for (const auto& rail : rails) {
        if (!rail.enabled) continue;
        const bool hit = rail.horizontal ? HitTestScrollbarRectH(*rail.track, view.scale, x, y)
                                         : HitTestScrollbarRect(*rail.track, view.scale, x, y);
        if (!hit) continue;
        auto& grab = rail.horizontal ? g_ScrollbarDragGrabOffsetX : g_ScrollbarDragGrabOffsetY;
        const int pos = rail.horizontal ? x : y;
        const int first = rail.horizontal ? rail.thumb->x : rail.thumb->y;
        const int size = rail.horizontal ? rail.thumb->width : rail.thumb->height;
        const int offset = pos - first;
        g_PendingCenterPagePicker = false;
        if (offset >= 0 && offset < size) {
            grab = offset;
        } else {
            grab = size / 2;
            if (rail.horizontal) ApplyScrollbarDragAtXLocked(rail.mode, x);
            else ApplyScrollbarDragAtYLocked(rail.mode, y);
        }
        g_ScrollbarDragMode.store(static_cast<uint8_t>(rail.mode), std::memory_order_release);
        return true;
    }
    return false;
}

enum class EditorFocusChange { None, Enter, Leave };

bool ActivateStashPointerTargetLocked(int x, int y, bool dropdown, bool search, bool toggle,
                                      uint64_t tick, bool& save, EditorFocusChange& editor) {
    auto& view = g_CurrentLayout;
    if (toggle) {
        g_PagePickerOpen = !g_PagePickerOpen;
        g_PersistedPagePickerOpen = g_PagePickerOpen;
        g_PagePickerScrollRow = g_PagePickerRightScrollRow = 0;
        g_PagePickerScrollCol = g_PagePickerRightScrollCol = 0;
        g_PendingCenterPagePicker = false;
        save = true;
        return true;
    }
    if (search) {
        if (!g_IsFocused) g_SearchKeyboardSelection = false;
        g_IsFocused = true;
        g_EditSyncedQuery.clear();
        const bool empty = g_QueryText.empty();
        g_PlaceholderSelected = empty;
        g_SelectAllOnFocus = !empty;
        if (empty) {
            g_PlaceholderCleared = false;
        } else {
            g_SelStart = 0;
            g_SelEnd = static_cast<uint32_t>(g_QueryText.size());
        }
        g_ImeCompositionText = g_QueryText;
        g_ImeCursorStart = static_cast<uint32_t>(view.searchBox.x);
        g_ImeCursorEnd = static_cast<uint32_t>(view.searchBox.y);
        g_ImeCursorPos = static_cast<uint32_t>(view.searchBox.width);
        g_ImeComposing = false;
        editor = EditorFocusChange::Enter;
        return true;
    }
    if (!dropdown && g_PagePickerOpen) {
        if (StartPageRailDragLocked(view, x, y)) return true;
        if (view.ContainsPagePicker(x, y)) {
            const auto cell = PageGridCellAt(view, x, y);
            if (cell < std::min(view.pageCellCount, kMaxPageGridVisibleCells)) {
                QueueStashJumpLocked(view.pageCellIsShared[cell], view.pageCellIndices[cell]);
            }
            return true;
        }
    }
    if (dropdown && view.hasScrollbar && HitTestScrollbarRect(view.scrollbarTrack, view.scale, x, y)) {
        const auto& thumb = view.scrollbarThumb;
        g_SearchDragTrackY = view.scrollbarTrack.y;
        g_SearchDragTravel = view.scrollbarTrack.height - thumb.height;
        const int offset = y - thumb.y;
        if (offset >= 0 && offset < thumb.height) {
            g_ScrollbarDragGrabOffsetY = offset;
        } else {
            g_ScrollbarDragGrabOffsetY = thumb.height / 2;
            ApplyScrollbarDragAtYLocked(ScrollbarDragMode::SearchDropdown, y);
        }
        g_ScrollbarDragMode.store(static_cast<uint8_t>(ScrollbarDragMode::SearchDropdown), std::memory_order_release);
        return true;
    }
    const auto hit = HitTestDropdownRowLocked(x, y);
    if (hit.hit) {
        DropEditorFocusLocked();
        g_SearchKeyboardSelection = false;
        g_SelectedIndex = static_cast<size_t>(hit.matchIndex);
        const MatchEntry& match = (*g_Matches)[g_SelectedIndex];
        if (match.hasTarget) OpenSearchTargetLocked(match, tick);
        editor = EditorFocusChange::Leave;
        return true;
    }
    if (!dropdown && g_IsFocused) {
        DropEditorFocusLocked();
        editor = EditorFocusChange::Leave;
    }
    return dropdown;
}

bool HandleMouseClick(int x, int y) {
    const auto tick = GetTickCount64();
    auto editor = EditorFocusChange::None;
    std::optional<StashSearchConfig> persist;
    bool handled;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!IsSearchBarActiveLocked(tick)) return false;
        const auto& view = g_CurrentLayout;
        const bool dropdown = view.dropdownBox.Contains(x, y);
        const bool toggle = view.pageButtonRect.Contains(x, y);
        const bool search = view.searchBox.Contains(x, y) && !toggle;
        if (!dropdown && !search) {
            g_SearchResultsPinned = false;
            if (g_IsFocused && !g_IsRenamingTab) {
                g_IsFocused = false;
                editor = EditorFocusChange::Leave;
            }
        }
        g_ScrollbarDragMode.store(static_cast<uint8_t>(ScrollbarDragMode::None), std::memory_order_release);
        g_ScrollbarDragGrabOffsetY = 0;
        bool save = false;
        if (g_IsRenamingTab) {
            save = CommitActiveTabRenameLocked();
            if (!search) {
                DropEditorFocusLocked();
                editor = EditorFocusChange::Leave;
            }
        }
        handled = ActivateStashPointerTargetLocked(x, y, dropdown, search, toggle, tick, save, editor);
        if (save) persist = SnapshotPersistedConfigLocked();
    }
    if (persist) SavePersistedConfig(g_PluginCtx, *persist);
    if (editor != EditorFocusChange::None) RequestEditorFocus(editor == EditorFocusChange::Enter);
    return handled;
}

size_t WheelOffset(size_t offset, size_t limit, size_t steps, bool forward) noexcept {
    if (!forward) return offset - std::min(offset, steps);
    offset = std::min(offset, limit);
    return offset + std::min(limit - offset, steps);
}

bool HandleMouseWheel(int x, int y, int delta) {
    const auto now = GetTickCount64();
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto& view = g_CurrentLayout;
    if (!delta || !view.valid || !IsSearchBarActiveLocked(now)) return false;

    const bool forward = delta < 0;
    const auto magnitude = static_cast<size_t>(forward ? -static_cast<int64_t>(delta) : delta);
    const auto steps = std::max<size_t>(1, magnitude / WHEEL_DELTA);
    if (view.dropdownBox.Contains(x, y)) {
        const auto count = g_Matches->size();
        if (view.hasScrollbar && count) {
            const auto max = std::min(view.maxDropdownScroll, count - 1);
            g_ScrollOffset = WheelOffset(std::min(g_ScrollOffset, max), max, steps, forward);
            const auto& planned = view.originalDropdown;
            const size_t visible = planned && planned->windows.size() == count
                ? planned->windows[g_ScrollOffset].count
                : std::min(view.visibleRowCount, count - g_ScrollOffset);
            if (visible) g_SelectedIndex = std::clamp(g_SelectedIndex, g_ScrollOffset, g_ScrollOffset + visible - 1);
            g_LastSearchScrollTickMs = now;
        }
        return true;
    }
    const bool shift = GetAsyncKeyState(VK_SHIFT) < 0;
    if (g_PagePickerOpen && view.ContainsPagePicker(x, y)) {
        g_PendingCenterPagePicker = false;
        const bool right = view.pagePickerRightBox.Contains(x,y);
        const bool hasX = right ? view.pagePickerRightHasScrollbarH : view.pagePickerHasScrollbarH;
        const bool hasY = right ? view.pagePickerRightHasScrollbar : view.pagePickerHasScrollbar;
        if (hasX && (!hasY || shift)) {
            auto& offset = right ? g_PagePickerRightScrollCol : g_PagePickerScrollCol;
            const auto total = right ? view.pagePickerRightColumns : view.pagePickerColumns;
            const auto visible = right ? view.pagePickerRightVisColumns : view.pagePickerVisColumns;
            if (total > visible) offset = WheelOffset(offset, total - visible, steps, forward);
        } else if (hasY) {
            auto& offset = right ? g_PagePickerRightScrollRow : g_PagePickerScrollRow;
            const auto total = right ? view.pagePickerRightTotalRows : view.pagePickerTotalRows;
            const auto visible = right ? view.pagePickerRightVisRows : view.pagePickerVisRows;
            if (total > visible) offset = WheelOffset(offset, total - visible, steps, forward);
        }
        return true;
    }
    if (GetAsyncKeyState(VK_CONTROL) >= 0 || GetAsyncKeyState(VK_MENU) < 0) return false;
    auto& pending = shift ? g_PendingParentTabWheelSteps : g_PendingWheelSteps;
    const auto change = static_cast<int32_t>(steps);
    pending = std::clamp(pending + (forward ? change : -change), -16, 16);
    return true;
}

HWND ForegroundGame() noexcept {
    const HWND window = GetForegroundWindow();
    DWORD process = 0;
    if (!window || !GetWindowThreadProcessId(window, &process)) return nullptr;
    return process == GetCurrentProcessId() ? window : nullptr;
}

void RequestEditorFocus(bool active) noexcept {
    g_WorkerFocusRequested.store(active, std::memory_order_release);
    const DWORD thread = g_WorkerThreadId.load(std::memory_order_acquire);
    if (thread && g_WorkerReady.load(std::memory_order_acquire) &&
        !g_ShuttingDown.load(std::memory_order_acquire)) {
        PostThreadMessageW(thread, active ? kWorkerMsgSyncEditFocus : kWorkerMsgUnfocusHideEdit, 0, 0);
    }
}

void CommitRenameForPointerAction(std::optional<StashSearchConfig>& config) {
    if (g_IsRenamingTab && CommitActiveTabRenameLocked()) config = SnapshotPersistedConfigLocked();
}

void DismissEditorFromOutsideClient() {
    std::optional<StashSearchConfig> changed;
    bool hadFocus;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        CommitRenameForPointerAction(changed);
        g_SearchResultsPinned = false;
        hadFocus = g_IsFocused;
        if (hadFocus) DropEditorFocusLocked();
    }
    if (changed) SavePersistedConfig(g_PluginCtx, *changed);
    if (hadFocus) RequestEditorFocus(false);
}

bool PointInPageAreaLocked(POINT point, bool includeHorizontal) {
    if (!g_PagePickerOpen) return false;
    const SearchBarLayout& view = g_CurrentLayout;
    if (view.ContainsPagePicker(point.x, point.y)) return true;
    if (view.pagePickerHasScrollbar &&
        HitTestScrollbarRect(view.pagePickerScrollbarTrack, view.scale, point.x, point.y)) return true;
    if (!includeHorizontal) return false;
    return (view.pagePickerHasScrollbarH &&
            HitTestScrollbarRectH(view.pagePickerScrollbarTrackH, view.scale, point.x, point.y)) ||
           (view.pagePickerRightHasScrollbarH &&
            HitTestScrollbarRectH(view.pagePickerRightScrollbarTrackH, view.scale, point.x, point.y));
}

void BeginPageRenameFromPointerLocked(size_t cell, std::optional<StashSearchConfig>& changed) {
    const bool shared = g_CurrentLayout.pageCellIsShared[cell];
    const uint64_t page = g_CurrentLayout.pageCellIndices[cell];
    if (g_IsRenamingTab && (g_RenamingTabIsShared != shared || g_RenamingTabPageIndex != page)) {
        CommitRenameForPointerAction(changed);
    }

    DropEditorFocusLocked();
    g_TabRenameText = shared ? GetCustomSharedTabNameLocked(page) : g_CustomPersonalTabName;
    g_IsRenamingTab = true;
    g_RenamingTabIsShared = shared;
    g_RenamingTabPageIndex = page;
    g_IsFocused = true;
    g_SelectAllOnFocus = !g_TabRenameText.empty();
    g_SelEnd = static_cast<uint32_t>(g_TabRenameText.size());
    g_TabColorPickerOpen = true;
    g_TabColorPickerShared = shared;
    g_TabColorPickerPage = page;
    g_TabColorPickerHover = -1;
    g_TabColorPickerCurrent = GetTabColorLocked(shared, page);
    g_TabColorPickerGeometry = {};
}

bool HandleRightPointerPress(POINT point) {
    std::optional<StashSearchConfig> saved;
    std::optional<bool> focus;
    bool handled = false;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!IsSearchBarActiveLocked(GetTickCount64())) return false;
        const auto contains = [&](const IntRect& bounds) { return bounds.Contains(point.x, point.y); };
        if (contains(g_CurrentLayout.dropdownBox)) return true;
        if (!contains(g_CurrentLayout.searchBox)) {
            g_SearchResultsPinned = false;
            if (g_IsFocused && !g_IsRenamingTab) {
                g_IsFocused = false;
                focus = false;
            }
        }
        if (contains(g_CurrentLayout.searchBox) && !contains(g_CurrentLayout.pageButtonRect)) {
            CommitRenameForPointerAction(saved);
            g_QueryText.clear();
            g_IsRenamingTab = false;
            g_IsFocused = g_PlaceholderCleared = true;
            g_PlaceholderSelected = g_SelectAllOnFocus = false;
            g_SelStart = g_SelEnd = 0;
            ClearCompositionLocked();
            MarkQueryChangedLocked();
            handled = true;
            focus = true;
        } else if (PointInPageAreaLocked(point, false)) {
            const auto cell = PageGridCellAt(g_CurrentLayout, point.x, point.y);
            if (cell < std::min(g_CurrentLayout.pageCellCount, kMaxPageGridVisibleCells) &&
                (g_CurrentLayout.pageCellIsShared[cell] || g_CurrentLayout.pageCellIndices[cell] == 0)) {
                BeginPageRenameFromPointerLocked(cell, saved);
                focus = true;
            }
            handled = true;
        }
    }
    if (saved) SavePersistedConfig(g_PluginCtx, *saved);
    if (focus) RequestEditorFocus(*focus);
    return handled;
}

bool HandlePointerRelease(POINT point, bool left) {
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (!IsSearchBarActiveLocked(GetTickCount64())) return false;
    const auto& view = g_CurrentLayout;
    const auto contains = [&](const IntRect& box) { return box.Contains(point.x, point.y); };
    if (contains(view.dropdownBox) || PointInPageAreaLocked(point, left)) return true;
    if (!left) return contains(view.searchBox) && !contains(view.pageButtonRect);

    if (contains(view.searchBox) || contains(view.pageButtonRect)) return true;
    if (HitTestDropdownRowLocked(point.x, point.y).hit) return true;
    return HitTestScrollbarRect(view.scrollbarTrack, view.scale, point.x, point.y) ||
           HitTestScrollbarRect(view.scrollbarThumb, view.scale, point.x, point.y);
}

constexpr uint8_t noScrollbarDrag = static_cast<uint8_t>(ScrollbarDragMode::None);

void HandlePointerMotion(POINT point) {
    UpdateColorPickerHover(point);
    const auto mode = static_cast<ScrollbarDragMode>(g_ScrollbarDragMode.load(std::memory_order_acquire));
    if (mode == ScrollbarDragMode::None) return;
    const HWND window = ForegroundGame();
    if (!window) {
        g_ScrollbarDragMode.store(noScrollbarDrag, std::memory_order_release);
        return;
    }
    if (!ScreenToClient(window, &point)) return;
    std::lock_guard<std::mutex> lock(g_StateMutex);
    if (!IsSearchBarActiveLocked(GetTickCount64())) {
        g_ScrollbarDragMode.store(noScrollbarDrag, std::memory_order_release);
        return;
    }
    if (mode == ScrollbarDragMode::PagePickerH || mode == ScrollbarDragMode::PagePickerRightH) {
        ApplyScrollbarDragAtXLocked(mode, point.x);
    } else {
        ApplyScrollbarDragAtYLocked(mode, point.y);
    }
}

bool ConsumePointerEvent(UINT message, const MSLLHOOKSTRUCT& event) {
    if (message == WM_MOUSEMOVE) {
        HandlePointerMotion(event.pt);
        return false;
    }
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MOUSEWHEEL:
        break;
    default:
        return false;
    }
    const bool endedDrag = message == WM_LBUTTONUP &&
        g_ScrollbarDragMode.exchange(noScrollbarDrag, std::memory_order_acq_rel) != noScrollbarDrag;
    const HWND window = ForegroundGame();
    POINT point = event.pt;
    RECT client{};
    if (!window || !ScreenToClient(window, &point) || !GetClientRect(window, &client)) return false;
    if (!PtInRect(&client, point)) {
        if (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN) DismissEditorFromOutsideClient();
        return false;
    }
    switch (message) {
    case WM_LBUTTONDOWN:
        return HandleColorPickerClick(point.x, point.y) || HandleMouseClick(point.x, point.y);
    case WM_RBUTTONDOWN:
        return HandleRightPointerPress(point);
    case WM_LBUTTONUP:
        return endedDrag || HandlePointerRelease(point, true);
    case WM_RBUTTONUP:
        return HandlePointerRelease(point, false);
    case WM_MOUSEWHEEL:
        return HandleMouseWheel(point.x, point.y, static_cast<short>(HIWORD(event.mouseData)));
    default:
        return false;
    }
}

LRESULT CALLBACK LowLevelMouseHookProc(int code, WPARAM message, LPARAM data) {
    if (code >= 0 && data && !g_ShuttingDown.load(std::memory_order_acquire) &&
        ConsumePointerEvent(static_cast<UINT>(message), *reinterpret_cast<const MSLLHOOKSTRUCT*>(data))) {
        return 1;
    }
    return CallNextHookEx(g_MouseHook, code, message, data);
}

bool IsModifierOrSystemVk(DWORD key) noexcept {
    constexpr DWORD reserved[] = {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL,
        VK_MENU, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN, VK_CAPITAL, VK_NUMLOCK, VK_SCROLL};
    return std::find(std::begin(reserved), std::end(reserved), key) != std::end(reserved);
}

bool HandleForwardedKey(const KBDLLHOOKSTRUCT& key, UINT message) {
    if (!ForegroundGame() || (g_EditHwnd && GetFocus() == g_EditHwnd)) return false;
    const auto vk = key.vkCode;
    if (vk >= std::size(g_ForwardedKeyDown) || IsModifierOrSystemVk(vk)) return false;
    const bool alt = (key.flags & LLKHF_ALTDOWN) || GetAsyncKeyState(VK_MENU) < 0;
    const bool ctrl = GetAsyncKeyState(VK_CONTROL) < 0;
    if (GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0 || (alt && !ctrl)) return false;

    auto& forwarded = g_ForwardedKeyDown[vk];
    const bool release = message == WM_KEYUP;
    if (release) {
        if (!std::exchange(forwarded, uint8_t{0})) return false;
    } else if (!g_WorkerFocusRequested.load(std::memory_order_acquire) || !IsSearchBarFocusedAndActive()) {
        if (vk == VK_ESCAPE) {
            {
                std::lock_guard<std::mutex> lock(g_StateMutex);
                g_SearchResultsPinned = false;
            }
            ClearCurrentLayout(GetTickCount64());
        }
        return false;
    }

    const HWND editor = g_EditHwnd;
    if (!editor || !IsWindow(editor)) {
        forwarded = 0;
        return false;
    }
    uint32_t flags = 1u | ((key.scanCode & 0xff) << 16);
    if (key.flags & LLKHF_EXTENDED) flags |= 1u << 24;
    if (key.flags & LLKHF_ALTDOWN) flags |= 1u << 29;
    if (release) flags |= (1u << 30) | (1u << 31);
    const bool editShortcut = !release && ctrl && !alt &&
        (vk == 'A' || vk == 'C' || vk == 'V' || vk == 'X' || vk == 'Z');
    const UINT target = editShortcut ? WM_CHAR : message;
    const WPARAM value = editShortcut ? vk - 'A' + 1 : vk;
    const BOOL queued = PostMessageW(editor, target, value, static_cast<LPARAM>(flags));
    forwarded = queued && !release ? 1 : 0;
    return queued != FALSE;
}

LRESULT CALLBACK LowLevelKeyboardHookProc(int code, WPARAM message, LPARAM event) {
    if (code >= 0 && event && (message == WM_KEYDOWN || message == WM_KEYUP) &&
        !g_ShuttingDown.load(std::memory_order_acquire) &&
        HandleForwardedKey(*reinterpret_cast<const KBDLLHOOKSTRUCT*>(event), static_cast<UINT>(message))) {
        return 1;
    }
    return CallNextHookEx(g_KeyboardHook, code, message, event);
}

void DropEditorFocusLocked() noexcept {
    g_IsFocused = g_PlaceholderSelected = g_PlaceholderCleared = g_SelectAllOnFocus = false;
    g_EditSyncedQuery.clear();
    g_SelStart = g_SelEnd = 0;
    ClearCompositionLocked();
}

bool CheckAndExpireInactivePanel() {
    const auto tick = GetTickCount64();
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!g_LastRenderTickMs ||
            (tick >= g_LastRenderTickMs && tick - g_LastRenderTickMs < kLayoutActiveTimeoutMs)) {
            return false;
        }
        DropEditorFocusLocked();
        g_QueryText.clear();
        MarkQueryChangedLocked();
        g_WasPanelActive = false;
        g_PagePickerOpen = g_PersistedPagePickerOpen || !g_GridPreferences.searchEnabled;
        g_PagePickerScrollRow = g_PagePickerRightScrollRow = 0;
        g_PagePickerScrollCol = g_PagePickerRightScrollCol = 0;
        g_PendingCenterPagePicker = false;
        g_PendingCenterPageIndex = 0;
        g_PendingWheelSteps = 0;
        g_ScrollbarDragMode.store(static_cast<uint8_t>(ScrollbarDragMode::None), std::memory_order_release);
        g_ScrollbarDragGrabOffsetY = 0;
        g_CurrentLayout = {};
        g_LastRenderTickMs = 0;
    }
    g_WorkerFocusRequested.store(false, std::memory_order_release);
    const DWORD thread = g_WorkerThreadId.load(std::memory_order_acquire);
    if (thread && g_WorkerReady.load(std::memory_order_acquire) &&
        !g_ShuttingDown.load(std::memory_order_acquire)) {
        PostThreadMessageW(thread, kWorkerMsgUnfocusHideEdit, 0, 0);
    }
    return true;
}

void PollInputWorker() {
    StashTexture::Poll();
    MaterialDeposit::PollPosition([]() noexcept { return reinterpret_cast<std::uintptr_t>(FindGameWindow()); });
    if (!ForegroundGame()) {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (g_IsFocused) DropEditorFocusLocked();
    }
    if (g_EditHwnd && GetFocus() == g_EditHwnd) PositionEditorAndIme();
    if (!CheckAndExpireInactivePanel() &&
        g_WorkerFocusRequested.load(std::memory_order_acquire) && !IsSearchBarFocusedAndActive()) {
        UnfocusAndHideEditControl();
    }
}

DWORD WINAPI InputWorkerThreadMain(LPVOID) {
    MSG message{};
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
    g_WorkerThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    const UINT_PTR timer = SetTimer(nullptr, kWorkerTimerId, kWorkerTimerIntervalMs, nullptr);
    HMODULE module{};
    constexpr DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (timer && GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&InputWorkerThreadMain), &module)) {
        g_MouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseHookProc, module, 0);
        g_KeyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardHookProc, module, 0);
    }
    const bool ready = g_MouseHook && g_KeyboardHook;
    g_WorkerReady.store(ready, std::memory_order_release);
    if (g_WorkerReadyEvent) SetEvent(g_WorkerReadyEvent);
    if (ready) {
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (message.message == kWorkerMsgShutdownThread) break;
            if (IsWorkerTimerMessage(message, timer)) {
                PollInputWorker();
                continue;
            }
            switch (message.message) {
            case kWorkerMsgSyncEditFocus: SyncHiddenEditWindow(); break;
            case kWorkerMsgUnfocusHideEdit: UnfocusAndHideEditControl(); break;
            case kWorkerMsgDestroyEdit: DestroyEditControl(); break;
            default:
                if ((message.message == WM_KEYDOWN || message.message == WM_KEYUP) &&
                    GetFocus() != g_EditHwnd) SyncWorkerThreadKeyboardState();
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        UnfocusAndHideEditControl();
        DestroyEditControl();
    }
    if (timer) KillTimer(nullptr, timer);
    if (const HHOOK hook = std::exchange(g_KeyboardHook, nullptr)) UnhookWindowsHookEx(hook);
    if (const HHOOK hook = std::exchange(g_MouseHook, nullptr)) UnhookWindowsHookEx(hook);
    std::fill(std::begin(g_ForwardedKeyDown), std::end(g_ForwardedKeyDown), uint8_t{0});
    g_WorkerFocusRequested.store(false, std::memory_order_release);
    g_WorkerReady.store(false, std::memory_order_release);
    g_WorkerThreadId.store(0, std::memory_order_release);
    return 0;
}

void StopInputWorkerThread() noexcept {
    const DWORD worker = g_WorkerThreadId.load(std::memory_order_acquire);
    if (worker) PostThreadMessageW(worker, kWorkerMsgShutdownThread, 0, 0);
    if (const HANDLE thread = std::exchange(g_WorkerThreadHandle, nullptr)) {
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
    }
    if (const HANDLE ready = std::exchange(g_WorkerReadyEvent, nullptr)) CloseHandle(ready);
    g_WorkerFocusRequested.store(false, std::memory_order_release);
    g_WorkerReady.store(false, std::memory_order_release);
    g_WorkerThreadId.store(0, std::memory_order_release);
}

bool StartInputWorkerThread() {
    if (g_WorkerThreadHandle || g_WorkerReadyEvent) return false;
    g_WorkerFocusRequested.store(false, std::memory_order_release);
    g_WorkerReady.store(false, std::memory_order_release);
    g_WorkerThreadId.store(0, std::memory_order_release);
    g_WorkerReadyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_WorkerReadyEvent) return false;
    g_WorkerThreadHandle = CreateThread(nullptr, 0, InputWorkerThreadMain, nullptr, 0, nullptr);
    if (g_WorkerThreadHandle && WaitForSingleObject(g_WorkerReadyEvent, 5000) == WAIT_OBJECT_0 &&
        g_WorkerReady.load(std::memory_order_acquire) && g_WorkerThreadId.load(std::memory_order_acquire)) return true;
    StopInputWorkerThread();
    return false;
}

auto BuildSearchResults(std::wstring_view query) -> std::vector<MatchEntry> {
    constexpr std::wstring_view whitespace = L" \t\r\n";
    const auto first = query.find_first_not_of(whitespace);
    if (first == std::wstring_view::npos) {
        return {};
    }
    query = query.substr(first, query.find_last_not_of(whitespace) - first + 1);

    auto found = OcStashLookup::Search(g_PluginCtx, query, kMaxMatches, g_GridPreferences.searchExtraSymbols);
    std::vector<MatchEntry> results;
    const auto& strings = StashUi::Text();
    if (found.rows.empty()) {
        MatchEntry message{};
        message.displayText = strings.searchStatus[static_cast<size_t>(found.status)];
        results.push_back(std::move(message));
        return results;
    }

    results.reserve(found.rows.size());
    for (auto& row : found.rows) {
        MatchEntry entry{};
        entry.target = {row.shared, row.page};
        entry.hasTarget = true;
        entry.count = row.count;
        const auto title = OcStashLookup::TitleKey(row.name);
        entry.hoverText = title.empty() ? std::wstring(strings.unknownName) : title;
        const auto type = OcStashLookup::TitleKey(row.typeName);
        if (!type.empty()) entry.hoverText.append(L" | ").append(type);
        if (g_GridPreferences.searchOriginalNames && !row.originalName.empty()) {
            entry.displayText = std::move(row.originalName);
        } else {
            entry.displayText = row.name.empty() ? entry.hoverText : std::move(row.name);
            entry.itemTypeText = std::move(row.typeName);
        }
        entry.setName = std::move(row.setName);
        entry.basicItem = row.basicItem;
        entry.ethereal = row.ethereal;
        entry.itemColor = row.color;
        entry.itemX=row.x; entry.itemY=row.y; entry.itemId=row.runtimeId;
        entry.sockets=row.sockets;
        if(row.sockets && row.color==0xFFFFFF) entry.itemColor=OcStashLookup::TooltipColor(L'5', row.color);
        if (!row.preview.empty()) {
            entry.itemPreview = std::make_shared<const std::wstring>(std::move(row.preview));
        }
        results.push_back(std::move(entry));
    }
    return results;
}

// 0xDD50 & 0xE460: Refreshes search results when dirty, generation changed, or 3s timer elapsed
void CommitSearchResults(std::vector<MatchEntry>&& newMatches, uint64_t generation, uint64_t nowTickMs) {
	std::lock_guard<std::mutex> lock(g_StateMutex);
	if (g_QueryGeneration.load(std::memory_order_acquire) != generation) {
		return;
	}
	const uint64_t prevGen = g_BuiltGeneration;
    const auto sameResult = [](const MatchEntry& a, const MatchEntry& b) {
        const bool samePreview = a.itemPreview == b.itemPreview ||
            (a.itemPreview && b.itemPreview && *a.itemPreview == *b.itemPreview);
        return samePreview && a.displayText == b.displayText && a.itemTypeText == b.itemTypeText &&
            a.setName == b.setName && a.itemColor == b.itemColor &&
            a.basicItem == b.basicItem && a.ethereal == b.ethereal && a.sockets == b.sockets && a.hasTarget == b.hasTarget &&
            a.target.isShared == b.target.isShared && a.target.pageIndex == b.target.pageIndex &&
            a.itemX == b.itemX && a.itemY == b.itemY && a.itemId == b.itemId && a.count == b.count;
    };
    if (!std::equal(newMatches.begin(), newMatches.end(), g_Matches->begin(), g_Matches->end(), sameResult))
        g_Matches = std::make_shared<const MatchList>(std::move(newMatches));
	if (g_Matches->empty() || !g_Matches->front().hasTarget) g_SearchKeyboardSelection = false;
	if (generation == prevGen) {
        if (g_GridPreferences.searchOriginalNames && !g_Matches->empty()) {
            const auto last = g_Matches->size() - 1;
            g_SelectedIndex = std::min(g_SelectedIndex, last);
            g_ScrollOffset = std::min(g_ScrollOffset, last);
        } else {
            const size_t cap = g_CurrentLayout.visibleRowCount != 0 ? g_CurrentLayout.visibleRowCount : kMaxDropdownVisibleRows;
            AdjustDropdownSelectionAndScroll(g_Matches->size(), cap, g_SelectedIndex, g_SelectedIndex, g_ScrollOffset);
        }
	} else {
		g_SelectedIndex = 0;
		g_SearchKeyboardSelection = false;
		g_ScrollOffset = 0;
	}
	g_MatchesDirty.store(false, std::memory_order_release);
	g_BuiltGeneration = generation;
	g_LastBuildTickMs = nowTickMs;
}

void RefreshMatchesIfNeeded(uint64_t nowTickMs) {
	const uint64_t gen = g_QueryGeneration.load(std::memory_order_acquire);
	std::wstring querySnapshot;
    bool scrolling{};
	{
		std::lock_guard<std::mutex> lock(g_StateMutex);
		querySnapshot = g_QueryText;
        scrolling = static_cast<ScrollbarDragMode>(g_ScrollbarDragMode.load(std::memory_order_acquire)) ==
                        ScrollbarDragMode::SearchDropdown ||
                    (g_LastSearchScrollTickMs && nowTickMs >= g_LastSearchScrollTickMs &&
                     nowTickMs - g_LastSearchScrollTickMs < 220);
	}
	static bool namedAtPreviousBuild = false;
    const bool namedNow = static_cast<bool>(OcStashLookup::catalog.load());
    static uint64_t lastTitleRevision = 0;
    const auto titleRevision = OcStashLookup::generatedTitleRevision.load(std::memory_order_acquire);
    const bool periodicDue = !scrolling && !querySnapshot.empty() &&
        (g_LastBuildTickMs == 0 || (nowTickMs - g_LastBuildTickMs) >= kPeriodicRefreshMs);
    const bool titlesChanged = !scrolling && !querySnapshot.empty() &&
        (namedNow != namedAtPreviousBuild || titleRevision != lastTitleRevision);
    if (g_MatchesDirty.load(std::memory_order_acquire) || gen != g_BuiltGeneration || periodicDue || titlesChanged) {
        namedAtPreviousBuild = namedNow;
        lastTitleRevision = titleRevision;
        std::vector<MatchEntry> built = BuildSearchResults(querySnapshot);
		CommitSearchResults(std::move(built), gen, nowTickMs);
	}
}


// Direct navigation with exact environment guards. Unsupported hosts never silently use native steps.
auto SwitchSharedStashSubpage(uintptr_t bankPanel,uint64_t pageIndex,bool* outDidSwitch=nullptr,bool* outCanContinue=nullptr) noexcept -> bool {
 if(outDidSwitch)*outDidSwitch=false;if(outCanContinue)*outCanContinue=false;
 if(!DirectPagingReady()||DirectPagingBlocked()){
  if(g_PluginCtx)g_PluginCtx->LogWarn(DirectPagingReason());return false;
 }
 char message[240]{};const auto result=TryDirectSharedPage(bankPanel,pageIndex,message,sizeof(message));
 if(g_PluginCtx&&message[0]){if(result==DirectPaging::Result::Complete||result==DirectPaging::Result::AlreadyThere)g_PluginCtx->LogInfo(message);else g_PluginCtx->LogWarn(message);}
 if(outDidSwitch)*outDidSwitch=result==DirectPaging::Result::Complete;
 return result==DirectPaging::Result::Complete||result==DirectPaging::Result::AlreadyThere;
}

struct ParentTabBar {
    uintptr_t widget = 0;
    uint32_t count = 0;
    uint32_t active = UINT32_MAX;

    bool IsEnabled(uint32_t tab) const noexcept {
        constexpr uintptr_t enabledOffset = 0x1788;
        uint8_t enabled = 0;
        return tab < count && SafeReadU8(reinterpret_cast<const uint8_t*>(widget + enabledOffset + tab), &enabled) &&
            enabled != 0;
    }
};

std::optional<ParentTabBar> ReadParentTabs(uintptr_t panel) noexcept {
    constexpr uintptr_t countOffset = 0x558;
    constexpr uintptr_t activeOffset = 0x16C4;
    ParentTabBar tabs;
    if (!SafeCall_FindChild(g_Native.fnWidgetFindChild, panel, "BankTabs", &tabs.widget) || !tabs.widget ||
        !SafeReadU32(reinterpret_cast<const uint32_t*>(tabs.widget + countOffset), &tabs.count) ||
        tabs.count < 1 || tabs.count > 16 ||
        !SafeReadU32(reinterpret_cast<const uint32_t*>(tabs.widget + activeOffset), &tabs.active)) {
        return std::nullopt;
    }
    return tabs;
}

bool SafeSelectBankParentTab(uintptr_t panel, uint32_t tab, bool* changed = nullptr) noexcept {
    if (changed) *changed = false;
    const auto tabs = ReadParentTabs(panel);
    if (!tabs || !g_Native.fnTabBarSelectTab || !tabs->IsEnabled(tab)) return false;
    if (tabs->active == tab) return true;
    const bool switched = SafeCall_SelectTab(g_Native.fnTabBarSelectTab, tabs->widget, tab, 0);
    if (changed) *changed = switched;
    return switched;
}

void GetSharedStashPageInfo(uintptr_t,uint64_t*,int64_t*) noexcept;
void ProcessPendingTabAndPageSwitch(uintptr_t bankPanel,uint64_t nowTickMs) {
 bool shared=false;uint64_t target=0;uint32_t frames=0;
 {std::lock_guard<std::mutex> lock(g_StateMutex);if(!g_HasPendingJump)return;
  if(g_PendingJumpRetryCount==0&&g_LastTabSwitchTickMs&&nowTickMs-g_LastTabSwitchTickMs<kMinTabSwitchIntervalMs)return;
  shared=g_PendingJumpIsShared;target=g_PendingJumpPageIndex;frames=g_PendingJumpRetryCount;}
 bool changed=false,done=false,abort=false;
 if(!shared){done=SafeSelectBankParentTab(bankPanel,static_cast<uint32_t>(target),&changed);abort=!done;}
 else {uint8_t tab=255;
  if(!SafeCall_U8FromPtr(g_Native.fnBankPanelGetSelectedTab,bankPanel,&tab))abort=true;
  else if(tab!=1){if(frames>0)abort=true;else abort=!SafeSelectBankParentTab(bankPanel,1,&changed);}
  else {uint64_t count=0;int64_t current=-1;GetSharedStashPageInfo(bankPanel,&count,&current);
   if(current<0||target>=count)abort=true;
   else {bool pending=false;done=SwitchSharedStashSubpage(bankPanel,target,&changed,&pending);abort=!done&&!pending;}
  }
 }
 {std::lock_guard<std::mutex> lock(g_StateMutex);
  if(!g_HasPendingJump||g_PendingJumpIsShared!=shared||g_PendingJumpPageIndex!=target)return;
  if(done||abort||frames>=1024){g_HasPendingJump=false;g_PendingJumpRetryCount=0;if(changed||done)g_LastTabSwitchTickMs=nowTickMs;}
  else ++g_PendingJumpRetryCount;
 }
 if((abort||frames>=1024)&&g_PluginCtx)g_PluginCtx->LogWarn("Stash grid: page request stopped; inspect direct-page logs. Failed direct requests are not retried through native steps.");
}

// Queries shared stash page count and currently active 0-based shared subpage (-1 if Personal tab is active)
void GetSharedStashPageInfo(uintptr_t panel, uint64_t* sharedCount, int64_t* activePage) noexcept {
    uint64_t pages = 0;
    SafeCall_U64FromPtr(g_Native.fnBankPanelGetSharedCount, panel, &pages);
    if (sharedCount) *sharedCount = pages;
    if (!activePage) return;
    *activePage = -1;
    if (!pages) return;

    uint8_t tab = 0;
    uint8_t archivedSeason = 0;
    if (!SafeCall_BoolFromPtr(g_Native.fnBankPanelGetSelectedTab, panel, &tab) || tab != 1 ||
        !SafeCall_BoolFromPtr(g_Native.fnBankPanelIsPrevSeason, panel, &archivedSeason)) {
        return;
    }
    constexpr uintptr_t activeIndexOffset = 0x168;
    const uintptr_t storage = panel + activeIndexOffset + (archivedSeason ? sizeof(uint64_t) : 0);
    uint64_t idx = 0;
    if (SafeReadU64(reinterpret_cast<const uint64_t*>(storage), &idx) && idx < pages) {
        *activePage = static_cast<int64_t>(idx);
    }
}

size_t WrappedIndex(int64_t index, size_t count) noexcept {
    const auto length = static_cast<int64_t>(count);
    index %= length;
    return static_cast<size_t>(index < 0 ? index + length : index);
}

bool CycleParentTab(uintptr_t panel, int32_t delta) {
    const auto tabs = ReadParentTabs(panel);
    if (!tabs || tabs->count < 2) return false;
    std::array<uint32_t, 16> route{};
    size_t count = 0, current = 0;
    for (uint32_t tab = 0; tab < tabs->count; ++tab) {
        if (!tabs->IsEnabled(tab)) continue;
        if (tab == tabs->active) current = count;
        route[count++] = tab;
    }
    if (count < 2) return false;
    const uint32_t target = route[WrappedIndex(static_cast<int64_t>(current) + delta, count)];
    bool changed = false;
    return SafeSelectBankParentTab(panel, target, &changed) && changed;
}

void ProcessPendingWheelPageStep(uintptr_t panel, uint64_t now) {
    if (!panel) return;
    int32_t shared, parents;
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (g_LastTabSwitchTickMs && now >= g_LastTabSwitchTickMs &&
            now - g_LastTabSwitchTickMs < kMinTabSwitchIntervalMs) return;
        shared = std::exchange(g_PendingWheelSteps, 0);
        parents = std::exchange(g_PendingParentTabWheelSteps, 0);
    }
    const bool parentChanged = parents && CycleParentTab(panel, parents);
    if (shared) {
        uint64_t count = 0;
        int64_t selected = -1;
        GetSharedStashPageInfo(panel, &count, &selected);
        if (count && count <= INT64_MAX) {
            const auto target = WrappedIndex(std::max<int64_t>(selected, 0) + shared, static_cast<size_t>(count));
            std::lock_guard<std::mutex> lock(g_StateMutex);
            QueueStashJumpLocked(true, target, g_PendingJumpClearFlag);
            CenterPagePickerOnSharedPageLocked(target, static_cast<size_t>(count));
        }
    }
    if (parentChanged) {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        g_LastTabSwitchTickMs = now;
    }
}

bool ComputeWidgetHierarchyScale(uintptr_t widget, float* scale) noexcept {
    if (!widget || !scale) return false;
    constexpr uintptr_t parentOffset = 0x30;
    constexpr uintptr_t scaleOffset = 0x80;
    constexpr float upper = 8.f;
    float product = 1.f;
    for (unsigned depth = 0; depth < 64; ++depth) {
        float factor = 0.f;
        uint64_t parent = 0;
        if (widget > UINTPTR_MAX - scaleOffset ||
            !SafeReadFloat(reinterpret_cast<const float*>(widget + scaleOffset), &factor) ||
            !SafeReadU64(reinterpret_cast<const uint64_t*>(widget + parentOffset), &parent) ||
            !(factor > 0.f && factor <= upper)) return false;

        const double combined = static_cast<double>(product) * factor;
        if (!(combined > 0.0 && combined <= upper)) return false;
        product = static_cast<float>(combined);
        if (!parent) {
            if (product <= 0.f) return false;
            *scale = product;
            return true;
        }
        if (widget == parent) return false;
        widget = parent;
    }
    return false;
}

struct ItemGridGeometry {
    uintptr_t widget{};
    IntRect bounds{};
    int32_t columns{};
    int32_t rows{};
    float scale{};
    double stepX{};
    double stepY{};
};

auto ReadItemGridGeometry(uintptr_t panel, ItemGridGeometry& grid) noexcept -> bool {
    uintptr_t widget{};
    if (!panel || !SafeCall_FindChild(g_Native.fnWidgetFindChild, panel, "grid", &widget) || !widget) {
        return false;
    }

    uint32_t cellWidth{}, cellHeight{}, columns{}, rows{};
    if (!SafeReadU32(reinterpret_cast<const uint32_t*>(widget + 0x5B8), &cellWidth) ||
        !SafeReadU32(reinterpret_cast<const uint32_t*>(widget + 0x5BC), &cellHeight) ||
        !SafeReadU32(reinterpret_cast<const uint32_t*>(widget + 0x628), &columns) ||
        !SafeReadU32(reinterpret_cast<const uint32_t*>(widget + 0x62C), &rows) ||
        cellWidth == 0 || cellWidth > 4096 || cellHeight == 0 || cellHeight > 4096 ||
        columns == 0 || columns > 64 || rows == 0 || rows > 64) {
        return false;
    }

    int32_t pos[2]{}, rect[4]{};
    float scale{};
    int width{}, height{};
    if (!SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos, widget, pos) ||
        !SafeCall_WidgetGetRect(g_Native.fnWidgetGetSize, widget, rect) ||
        !ComputeWidgetHierarchyScale(widget, &scale) ||
        !ScalePositiveCoord(rect[2], scale, &width) ||
        !ScalePositiveCoord(rect[3], scale, &height) ||
        static_cast<int64_t>(pos[0]) + width > INT32_MAX ||
        static_cast<int64_t>(pos[1]) + height > INT32_MAX) {
        return false;
    }
    const double stepX = static_cast<double>(cellWidth) * scale;
    const double stepY = static_cast<double>(cellHeight) * scale;
    if (!std::isfinite(stepX) || stepX < 1.0 || !std::isfinite(stepY) || stepY < 1.0) {
        return false;
    }
    grid = {widget, {pos[0], pos[1], width, height}, static_cast<int32_t>(columns),
            static_cast<int32_t>(rows), scale, stepX, stepY};
    return true;
}

void DrawSearchMatchFrame(IntRect item) {
    const int inset=std::clamp(std::min(item.width,item.height)/24,1,4);
    const IntRect frame{item.x+inset,item.y+inset,item.width-2*inset,item.height-2*inset};
    if(!frame.IsValid())return;
    const int depth=std::clamp(std::min(frame.width,frame.height)/7,3,13);
    const Color4f tint{.84f,.90f,1.f,1.f};
    DrawRectBorder(item,{.02f,.018f,.015f,.86f},inset);
    for(int layer=0;layer<depth;++layer){
        const float falloff=1.f-static_cast<float>(layer)/depth;
        auto shade=tint;
        shade.a=.34f*falloff*falloff;
        DrawRectBorder({frame.x+layer,frame.y+layer,frame.width-2*layer,frame.height-2*layer},shade,1);
    }
    // Keep the grain stable as the pointer moves. Its density follows edge length.
    uint32_t salt=static_cast<uint32_t>(frame.width*313+frame.height*587+11);
    const int count=std::clamp((frame.width+frame.height)/6,12,78);
    for(int i=0;i<count;++i){
        salt=salt*1664525u+1013904223u;
        const int side=i%4;
        const int length=side%2==0?frame.width:frame.height;
        const int along=static_cast<int>((salt>>8)%static_cast<uint32_t>(length));
        const int distance=static_cast<int>((salt>>21)%static_cast<uint32_t>(depth));
        const int x=side%2==0?frame.x+along:
            (side==1?frame.x+frame.width-1-distance:frame.x+distance);
        const int y=side%2!=0?frame.y+along:
            (side==0?frame.y+distance:frame.y+frame.height-1-distance);
        auto particle=tint;
        particle.a=.42f*(1.f-static_cast<float>(distance)/depth)*
                   (.45f+static_cast<float>(salt&15u)/27.f);
        DrawFilledRect({x,y,1,1},particle);
    }

}

void DrawMatchedStashItems(uintptr_t bank, uint8_t tab, int64_t page,
                           const std::vector<MatchEntry>& matches, SelectedSearchItem selected, StashTexture::SelectionEffect& effect) {
    if (tab > 1 || (tab == 1 && page < 0) || matches.empty() || !matches.front().hasTarget) return;
    ItemGridGeometry grid;
    if (!ReadItemGridGeometry(bank,grid) || !g_Native.fnInventoryGridGetItems) return;
    struct Box {int x0,y0,x1,y1;bool selected;};
    std::unordered_map<uintptr_t, Box> found;
    const bool shared=tab==1;
    const uint64_t index=shared?static_cast<uint64_t>(page):0;
    const auto at=[&](int x,int y,uintptr_t& item){
        const int32_t xy[]{x,y};
        return SafeCall_GetGridCellItem(g_Native.fnInventoryGridGetItems,grid.widget,xy,&item);
    };
    bool expectsVisibleMatch=false;
    const auto first = std::lower_bound(matches.begin(), matches.end(), std::pair{shared, index},
        [](const MatchEntry& match, const auto& page) {
            return std::pair{match.target.isShared, match.target.pageIndex} < page;
        });
    for (auto it = first; it != matches.end() && it->target.isShared == shared &&
                          it->target.pageIndex == index; ++it) {
        const auto& match = *it;
        if (match.itemX < 0 || match.itemY < 0 || match.itemX >= grid.columns || match.itemY >= grid.rows)
            continue;
        expectsVisibleMatch=true;
        uintptr_t unit{};
        if(at(match.itemX,match.itemY,unit)&&unit)
            found.try_emplace(unit,Box{match.itemX,match.itemY,match.itemX+1,match.itemY+1,
                selected.id!=0&&selected.shared==shared&&selected.page==index&&selected.id==match.itemId});
    }
    if(expectsVisibleMatch && found.empty()) return;
    const auto bounds=[&](int x0,int y0,int x1,int y1){
        int x=grid.bounds.x+static_cast<int>(std::lround(grid.stepX*x0));
        int y=grid.bounds.y+static_cast<int>(std::lround(grid.stepY*y0));
        const int right=std::min(grid.bounds.x+grid.bounds.width,
                                 grid.bounds.x+static_cast<int>(std::lround(grid.stepX*x1)));
        const int bottom=std::min(grid.bounds.y+grid.bounds.height,
                                  grid.bounds.y+static_cast<int>(std::lround(grid.stepY*y1)));
        return IntRect{x,y,right-x,bottom-y};
    };
    std::vector<IntRect> dimmed;
    for (int y = 0; y < grid.rows; ++y) {
        int runStart = 0;
        for (int x = 0; x < grid.columns; ++x) {
            uintptr_t unit{};
            if (!at(x, y, unit)) return;
            auto match = found.find(unit);
            if (match == found.end()) continue;
            if (x > runStart) dimmed.push_back(bounds(runStart, y, x, y + 1));
            runStart = x + 1;
            auto& box = match->second;
            box.x0 = std::min(box.x0, x);
            box.y0 = std::min(box.y0, y);
            box.x1 = std::max(box.x1, x + 1);
            box.y1 = std::max(box.y1, y + 1);
        }
        if (runStart < grid.columns) dimmed.push_back(bounds(runStart, y, grid.columns, y + 1));
    }
    for(const auto& rect:dimmed)DrawFilledRect(rect,{0.f,0.f,0.f,.74f});
    IntRect selectedRect{};
    for (const auto& [unit, box] : found) {
        const auto rect = bounds(box.x0, box.y0, box.x1, box.y1);
        if (!rect.IsValid()) continue;
        if (box.selected) selectedRect = rect;
        else DrawSearchMatchFrame(rect);
    }
    const auto now = GetTickCount64();
    const auto elapsed = now >= selected.animationStart ? now - selected.animationStart : 0;
    const auto skin = g_GridPreferences.searchSelectionSkin;
    if (skin != SearchSelectionSkin::GoldEmbers && StashTexture::Ready()) {
        const auto cycle = skin == SearchSelectionSkin::GoldOrbit
            ? g_GridPreferences.GoldOrbitCycleMs() : g_GridPreferences.searchGlowCycleMs;
        effect = {selectedRect, grid.bounds, {}, elapsed, cycle, skin};
    } else {
        PaintSearchSelection(selectedRect, grid.bounds, elapsed, g_GridPreferences.searchGlowCycleMs, DrawFilledRect);
    }
}

// 0x68D0: Dims non-matching stash items and highlights matching items in the "grid" child widget
void DrawChevronIcon(const IntRect& box, bool up, const Color4f& ink, float scale) noexcept {
    if (!box.IsValid()) return;
    const int radius = std::clamp(ScaleBorderThickness(7, scale), 3, std::max(3, box.width / 3));
    const int left = box.x + box.width / 2;
    const int top = box.y + box.height / 2 - radius / 2;
    for (int y = 0; y <= radius; ++y) {
        const int spread = up ? y : radius - y;
        DrawFilledRect({left - spread, top + y, 2 * spread + 1, 1}, ink);
    }
}

// Helper: Draws the search box background, chevron button highlight, divider, and border with a rounded top-right corner
void DrawSearchBoxWithRoundedTopRight(
 const IntRect& boxRect,const IntRect& btnRect,bool drawBtnBg,
 const Color4f&,const Color4f& borderColor,bool pagePickerOpen,int,float scale) noexcept {
 auto draw=[](const IntRect& r,const Color4f& c){DrawFilledRect(r,c);};
 const auto& skin=StashSkin::For(g_GridPreferences.skin!=GridSkin::Classic);
 StashSkin::Paint(boxRect,false,false,scale,draw,skin);
 if(borderColor.r>.5f&&boxRect.width>6&&boxRect.height>6)DrawRectBorder(IntRect{boxRect.x+2,boxRect.y+2,boxRect.width-4,boxRect.height-4},skin.Gold,1);
 StashSkin::Paint(btnRect,pagePickerOpen,drawBtnBg,scale,draw,skin);
 DrawChevronIcon(btnRect,pagePickerOpen,skin.Recessed?skin.Inner:kColorMatchEdgeInner,scale);
}



// Resolve the actual native pagination arrow rather than a screenshot pixel.
// This mod's reference point is captured once from its native storage widget.
auto GetReferenceStashAnchor(LayoutResolution measuredAt, int clientW, int clientH, const ReferenceStashAnchor& current)
    -> ReferenceStashAnchor {
    static ReferenceStashAnchor reference{};
    static bool read = false;
    static LayoutResolution cachedSize{};
    if (cachedSize != measuredAt) {
        cachedSize = measuredAt;
        reference = {};
        read = false;
    }
    if (reference.scale > 0.f) return reference;
    const bool canCapture = clientW == measuredAt.width && clientH == measuredAt.height &&
        current.scale >= .001f && current.scale <= 8.f &&
        current.topLeft.x >= 0 && current.topLeft.x < clientW &&
        current.topLeft.y >= 0 && current.topLeft.y < clientH;
    if (read && !canCapture) return reference;
    const auto* ctx = g_PluginCtx;
    const bool legacyQhd = measuredAt == LayoutResolution{};
    const auto suffix = legacyQhd ? std::wstring(L".qhd-layout.ini")
        : L".layout-" + std::to_wstring(measuredAt.width) + L"x" + std::to_wstring(measuredAt.height) + L".ini";
    const std::wstring file = ctx && ctx->pluginConfigPath && *ctx->pluginConfigPath
        ? std::wstring(ctx->pluginConfigPath) + suffix : std::wstring{};
    const wchar_t* section = legacyQhd ? L"qhd" : L"layout";
    if (!read) {
        read = true;
        if (!file.empty()) {
            wchar_t value[64]{};
            GetPrivateProfileStringW(section, L"storage", L"", value, ARRAYSIZE(value), file.c_str());
            int x{}, y{};
            float scale{};
            if (swscanf_s(value, L"%d,%d,%f", &x, &y, &scale) == 3 &&
                measuredAt.Contains({x, y}) &&
                scale >= .001f && scale <= 8.f) {
                reference = {{x, y}, scale};
                return reference;
            }
        }
    }
    if (canCapture) {
        reference = current;
        wchar_t value[64]{};
        swprintf_s(value, L"%d,%d,%.9g", current.topLeft.x, current.topLeft.y, current.scale);
        const bool saved = !file.empty() && WritePrivateProfileStringW(section, L"storage", value, file.c_str());
        if (ctx) {
            char message[144]{};
            std::snprintf(message, sizeof(message), saved
                ? "Stash grid: saved %dx%d warehouse-position calibration."
                : "Stash grid: %dx%d calibration is in memory; saving it for the next launch failed.",
                measuredAt.width, measuredAt.height);
            if (saved) ctx->LogInfo(message);
            else ctx->LogError(message);
        }
    }
    return reference;
}

auto FindSharedStashRightArrow(uintptr_t panel) noexcept -> uintptr_t {
    constexpr const char* path[]{"basicstash_container","SharedStashTabContainer","StashNavigation","StashRightArrow"};
    auto node=panel;
    for(const auto* name:path){uintptr_t child=0;if(!SafeCall_FindChild(g_Native.fnWidgetFindChild,node,name,&child)||!child)return 0;node=child;}
    return node;
}

// Locate the visible stock inventory; the lookup is optional on unsupported builds.
auto GetVisibleInventoryPanel(int clientW, int& left) noexcept -> uintptr_t {
    left = 0;
    if (!g_Native.fnFindTopLevelPanel) return 0;
    constexpr uintptr_t visibleOffset = 0x51;
    constexpr const char* names[]{"PlayerInventoryExpansionLayout",
                                  "PlayerInventoryOriginalLayout", "PlayerInventoryPanel"};
    for (const char* name : names) {
        uintptr_t panel{};
        uint8_t visible{};
        int32_t pos[2]{};
        if (SafeCall_PtrFromPtr(g_Native.fnFindTopLevelPanel, reinterpret_cast<uintptr_t>(name), &panel) &&
            panel && SafeReadU8(reinterpret_cast<const uint8_t*>(panel + visibleOffset), &visible) && visible &&
            SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos, panel, pos) &&
            pos[0] > 0 && pos[0] < clientW) {
            left = pos[0];
            return panel;
        }
    }
    return 0;
}

auto GetVisibleInventoryLeft(int clientW) noexcept -> int {
    int left{};
    GetVisibleInventoryPanel(clientW, left);
    return left;
}

// 0x5210: Computes the screen-space layout of the search bar, page-picker button/grid, dropdown rows, and scrollbar
// Keep source color tokens in the wrapped lines so each original segment can
// be painted in its source color. Split on a full UTF-16 character.
template <class Measure>
std::vector<std::wstring> WrapOriginalSearchTitle(std::wstring_view text, int width, Measure measure) {
    std::vector<std::wstring> result;
    while (!text.empty()) {
        const auto newline = text.find(L'\n');
        auto line = text.substr(0, newline);
        if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);
        while (!line.empty()) {
            if (measure(OcStashLookup::PlainLine(line)) <= width) {
                result.emplace_back(line);
                break;
            }
            size_t cut = 0, word = 0;
            for (size_t i = 0; i < line.size();) {
                if (const auto color = OcStashLookup::ColorTokenLength(line, i)) {
                    i += color;
                    continue;
                }
                const auto ch = line[i++];
                if (ch >= 0xD800 && ch <= 0xDBFF && i < line.size() &&
                    line[i] >= 0xDC00 && line[i] <= 0xDFFF) ++i;
                if (measure(OcStashLookup::PlainLine(line.substr(0, i))) > width && cut) break;
                cut = i;
                if (ch == L' ') word = i;
            }
            if (!cut || cut == line.size()) {
                result.emplace_back(line);
                break;
            }
            if (word > cut / 2) cut = word;
            result.emplace_back(line.substr(0, cut));
            line.remove_prefix(cut);
        }
        if (newline == std::wstring_view::npos) break;
        text.remove_prefix(newline + 1);
    }
    return result;
}

SearchBarLayout ComputeSearchBarLayout(uintptr_t bankPanel, bool showDropdown,
    const std::shared_ptr<const MatchList>& searchSnapshot, size_t scrollOffset,
    bool pagePickerOpen, size_t sharedPageCount, size_t pagePickerScrollRow,
    size_t pagePickerRightScrollRow, size_t pagePickerScrollCol,
    size_t pagePickerRightScrollCol, const void* textStyleBuf) {
    SearchBarLayout layout{};
	// Every early exit here hides the entire UI, so each one names itself in the
	// log exactly once. Without this a missing anchor and a placement overflow
	// look identical from inside the game.
	auto bail = [&](const char* reason) -> SearchBarLayout {
		if (g_PluginCtx != nullptr) {
			static std::string loggedReason;
			if (loggedReason != reason) {
				loggedReason = reason;
				g_PluginCtx->LogError(reason);
			}
		}
		return layout;
	};
	if (bankPanel == 0) {
		return bail("Stash grid: bank panel handle is null; the search box and page grid cannot be placed this frame.");
	}
    const auto& prefs = g_GridPreferences;
    uintptr_t anchor = 0;
    uintptr_t tabBar = 0;
    if (prefs.searchEnabled)
        SafeCall_FindChild(g_Native.fnWidgetFindChild, bankPanel, "StashSearchAnchor", &anchor);
    SafeCall_FindChild(g_Native.fnWidgetFindChild, bankPanel, "BankTabs", &tabBar);
    const uintptr_t scaleSource = anchor ? anchor : tabBar ? tabBar : prefs.searchEnabled ? 0 : bankPanel;
    float totalScale = 1.f;
    if (!scaleSource || !ComputeWidgetHierarchyScale(scaleSource, &totalScale))
        return bail("Stash grid: UI scale could not be resolved.");
	const HWND gameHwnd = FindGameWindow();
	RECT       clientRc{};
	if (gameHwnd == nullptr || !GetClientRect(gameHwnd, &clientRc) ||
		clientRc.left != 0 || clientRc.top != 0 ||
		clientRc.right <= 0 || clientRc.bottom <= 0) {
		return bail("Stash grid: game window client rect unavailable; the search box and page grid stay hidden.");
	}
	const int clientW = clientRc.right;
	const int clientH = clientRc.bottom;

  uintptr_t storage{};
  int32_t storagePos[2]{},storageRect[4]{};
  float storageScale=totalScale;
  int storageWidth{},storageHeight{};
  const bool storageMeasured=
      SafeCall_FindChild(g_Native.fnWidgetFindChild,bankPanel,"grid",&storage)&&storage&&
      SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos,storage,storagePos)&&
      SafeCall_WidgetGetRect(g_Native.fnWidgetGetSize,storage,storageRect)&&
      ComputeWidgetHierarchyScale(storage,&storageScale)&&
      ScalePositiveCoord(storageRect[2],storageScale,&storageWidth)&&
      ScalePositiveCoord(storageRect[3],storageScale,&storageHeight);
  const bool hasStorageBounds=storageMeasured&&storagePos[0]>0&&storagePos[0]<clientW&&storageWidth<clientW-storagePos[0];
  const ReferenceStashAnchor currentAnchor{{storagePos[0], storagePos[1]}, storageMeasured ? storageScale : 0.f};
  const bool usesReferencePosition = (prefs.searchEnabled && prefs.searchBox) || prefs.left.referencePosition || prefs.right.referencePosition;
  const auto referenceAnchor = usesReferencePosition
      ? GetReferenceStashAnchor(prefs.layoutMeasuredAt, clientW, clientH, currentAnchor) : ReferenceStashAnchor{};
  const auto referencePosition = [&](UiPoint point) {
      return ResolveReferencePosition(point, prefs.layoutMeasuredAt, clientW, clientH, referenceAnchor, currentAnchor);
  };

    int boxX{}, boxY{}, boxW{}, boxH{};
    if (prefs.searchEnabled) {
        int32_t screenPos[2]{};
        int32_t widgetRect[4]{};
        bool hasValidAnchor = anchor &&
            SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos, anchor, screenPos) &&
            SafeCall_WidgetGetRect(g_Native.fnWidgetGetSize, anchor, widgetRect) &&
            widgetRect[2] > 0 && widgetRect[3] > 0;

        int32_t tabsOrigin[2]{};
        int runesX = 0, runesY = 0;
        if (tabBar && SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos, tabBar, tabsOrigin) &&
            ScalePositiveCoord(990, totalScale, &runesX) && ScalePositiveCoord(2, totalScale, &runesY)) {
            if (!hasValidAnchor || screenPos[1] > tabsOrigin[1] + 50)
                screenPos[0] = tabsOrigin[0] + runesX;
            screenPos[1] = tabsOrigin[1] + runesY;
            widgetRect[2] = DefaultSearchWidth;
            widgetRect[3] = 56;
            hasValidAnchor = true;
        }
        // Position-only change: dock beside the current mod's native right-page arrow.
        const auto rightArrow=FindSharedStashRightArrow(bankPanel);
        int32_t arrowPosition[2]{},arrowRect[4]{};float arrowScale=totalScale;
        int arrowWidth=0,arrowHeight=0,searchHeight=0,gap=0;
        if(rightArrow&&SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos,rightArrow,arrowPosition)
           &&SafeCall_WidgetGetRect(g_Native.fnWidgetGetSize,rightArrow,arrowRect)
           &&ComputeWidgetHierarchyScale(rightArrow,&arrowScale)
           &&ScalePositiveCoord(arrowRect[2],arrowScale,&arrowWidth)
           &&ScalePositiveCoord(arrowRect[3],arrowScale,&arrowHeight)
           &&ScalePositiveCoord(56,totalScale,&searchHeight)
           &&ScalePositiveCoord(64,totalScale,&gap)) {
            screenPos[0]=arrowPosition[0]+arrowWidth+gap;
            screenPos[1]=arrowPosition[1]+(arrowHeight-searchHeight)/2;
            widgetRect[2]=DefaultSearchWidth;widgetRect[3]=56;hasValidAnchor=true;
            static bool reported=false;if(!reported&&g_PluginCtx){g_PluginCtx->LogInfo("Stash grid: search bar docked beside StashRightArrow.");reported=true;}
        }
    	if (!hasValidAnchor) {
    		// Silence here used to mean "the whole UI vanished with no trace".
    		// One error line is enough to tell a missing anchor from a placement bug.
    		if (g_PluginCtx != nullptr) {
    			static bool loggedMissingAnchor = false;
    			if (!loggedMissingAnchor) {
    				loggedMissingAnchor = true;
    				g_PluginCtx->LogError(
    					"Stash grid: no search-bar anchor in this mod (StashSearchAnchor and BankTabs both missing); "
    					"the search box and page grid stay hidden.");
    			}
    		}
    		return layout;
    	}

    	boxW = 0;
    	boxH = 0;
    	const int width = g_GridPreferences.searchWidth > 0 ? g_GridPreferences.searchWidth : widgetRect[2];
    	if (!ScalePositiveCoord(width, totalScale, &boxW) ||
    		!ScalePositiveCoord(widgetRect[3], totalScale, &boxH)) {
    		return bail("Stash grid: anchor size could not be scaled; the search box and page grid stay hidden.");
    	}

        boxX = screenPos[0];
        boxY = screenPos[1];
        if (g_GridPreferences.customPositions && !g_GridPreferences.searchBox) {
            const auto& option = g_GridPreferences.search;
            RECT viewport{};
            const HWND window = FindGameWindow();
            const bool canClamp = window != nullptr && GetClientRect(window, &viewport);
            UiPoint requested{};
            bool placementOk = false;
            bool anchorMeasured = false;
            int32_t anchorPos[2]{};
            int32_t anchorRect[4]{};
            float   anchorScale = totalScale;

            // Anchor mode: measure from a named widget's TOP-RIGHT corner instead of
            // from the docked default. Everything is expressed in the mod's design
            // units and multiplied by that widget's own UI scale at draw time, so the
            // same numbers land in the same spot at 1080p / 1440p / 4K, and they do
            // not depend on the client language (no text metrics involved).
            if (option.mode == PositionMode::Absolute) {
                const int reservedHeight = 2 * boxH + ScaleBorderThickness(28, totalScale);
                placementOk = canClamp && ResolveAbsoluteSearchPosition(
                    g_GridPreferences.searchAbsolute, viewport.right, viewport.bottom, boxW, reservedHeight, requested);
                if (!placementOk) {
                    // Incomplete absolute settings retain the configured legacy offset.
                    ResolvePosition(true, option, {boxX, boxY}, totalScale, {}, totalScale, requested);
                    placementOk = true;
                }
            } else if (option.mode == PositionMode::Anchor) {
                uintptr_t anchorWidget = 0;
                anchorMeasured =
                    SafeCall_FindChild(g_Native.fnWidgetFindChild, bankPanel, option.anchor.c_str(), &anchorWidget) &&
                    anchorWidget != 0 &&
                    SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos, anchorWidget, anchorPos) &&
                    SafeCall_WidgetGetRect(g_Native.fnWidgetGetSize, anchorWidget, anchorRect) &&
                    ComputeWidgetHierarchyScale(anchorWidget, &anchorScale) &&
                    anchorRect[2] > 0;
                if (anchorMeasured) {
                    placementOk = ResolveAnchoredPosition(true, option, {boxX, boxY},
                                                          {anchorPos[0], anchorPos[1]},
                                                          anchorRect[2], anchorScale, boxW, requested);
                } else if (g_PluginCtx != nullptr) {
                    static std::string loggedBadAnchor;
                    if (loggedBadAnchor != option.anchor) {
                        loggedBadAnchor = option.anchor;
                        char message[256]{};
                        std::snprintf(message, sizeof(message),
                            "Stash grid: anchor widget '%s' not found under BankPanel; search box stays docked. "
                            "Check search_anchor in the plugin TOML.",
                            option.anchor.c_str());
                        g_PluginCtx->LogError(message);
                    }
                }
            } else {
                int32_t panelPos[2]{};
                float panelScale = totalScale;
                const bool hasPanel = option.mode != PositionMode::Panel ||
                    (SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos, bankPanel, panelPos) &&
                     ComputeWidgetHierarchyScale(bankPanel, &panelScale));
                placementOk = hasPanel &&
                    ResolvePosition(true, option, {boxX, boxY}, totalScale,
                                    {panelPos[0], panelPos[1]}, panelScale, requested);
                // Make migration painless: report the anchor pair that reproduces the
                // current on-screen rect, so an offset config can be converted by
                // copying two numbers instead of re-measuring by eye.
                uintptr_t probe = 0;
                if (g_PluginCtx != nullptr && placementOk &&
                    SafeCall_FindChild(g_Native.fnWidgetFindChild, bankPanel, option.anchor.c_str(), &probe) && probe != 0 &&
                    SafeCall_WidgetGetScreenPos(g_Native.fnWidgetGetScreenPos, probe, anchorPos) &&
                    SafeCall_WidgetGetRect(g_Native.fnWidgetGetSize, probe, anchorRect) &&
                    ComputeWidgetHierarchyScale(probe, &anchorScale) && anchorRect[2] > 0) {
                    anchorMeasured = true;
                }
            }

            if (placementOk && canClamp &&
                requested.x >= 0 && requested.y >= 0 &&
                static_cast<int64_t>(requested.x) + boxW <= viewport.right &&
                static_cast<int64_t>(requested.y) + 2LL * boxH +
                    ScaleBorderThickness(28, totalScale) <= viewport.bottom) {
                boxX = requested.x;
                boxY = requested.y;
            } else if (option.mode == PositionMode::Anchor && g_PluginCtx != nullptr) {
                static bool loggedAnchorRejected = false;
                if (!loggedAnchorRejected) {
                    loggedAnchorRejected = true;
                    char message[288]{};
                    std::snprintf(message, sizeof(message),
                        "Stash grid: anchor placement rejected (box %d,%d size %dx%d, client %ldx%ld); "
                        "the box keeps its docked position. Lower search_x/search_y.",
                        requested.x, requested.y, boxW, boxH,
                        viewport.right, viewport.bottom);
                    g_PluginCtx->LogError(message);
                }
            }

            if (g_PluginCtx != nullptr && option.mode == PositionMode::Absolute && canClamp) {
                const auto& coords = g_GridPreferences.searchAbsolute;
                const auto current = std::array<int, 4>{viewport.right, viewport.bottom, boxX, boxY};
                static std::array<int, 4> last{};
                if (last != current) {
                    last = current;
                    char message[224]{};
                    std::snprintf(message, sizeof(message),
                        "Stash grid: absolute search box at (%d,%d) in %ldx%ld client; configured (%d,%d), base height %d.",
                        boxX, boxY, viewport.right, viewport.bottom, coords.x, coords.y, coords.baseHeight);
                    g_PluginCtx->LogInfo(message);
                }
            }

            if (g_PluginCtx != nullptr && anchorMeasured) {
                static bool loggedAnchorEquivalent = false;
                if (!loggedAnchorEquivalent) {
                    loggedAnchorEquivalent = true;
                    int eqX = 0, eqY = 0;
                    if (ExpressAsAnchored(true, {boxX, boxY}, {anchorPos[0], anchorPos[1]},
                                          anchorRect[2], anchorScale, boxW, eqX, eqY)) {
                        char message[288]{};
                        std::snprintf(message, sizeof(message),
                            "Stash grid: search box at (%d,%d) %dx%d = anchor '%s' top-right %d,%d "
                            "-> search_position_mode=\"anchor\" search_anchor=\"%s\" search_x=%d search_y=%d",
                            boxX, boxY, boxW, boxH, option.anchor.c_str(), anchorRect[2], anchorRect[3],
                            option.anchor.c_str(), eqX, eqY);
                        g_PluginCtx->LogError(message);
                    }
                }
            }
        }
    	const int64_t boxEndX = static_cast<int64_t>(boxX) + static_cast<int64_t>(boxW);
    	const int64_t boxEndY = static_cast<int64_t>(boxY) + static_cast<int64_t>(boxH);
    	if (boxEndX < -2147483648LL || boxEndX > 2147483647LL ||
    		boxEndY < -2147483648LL || boxEndY > 2147483647LL ||
    		static_cast<int>(boxEndX) <= boxX ||
    		static_cast<int>(boxEndY) <= boxY) {
    		return layout;
    	}

      if (prefs.searchBox) {
          const auto target = referencePosition(*prefs.searchBox);
          boxX = std::clamp(target.x, 0, std::max(0, clientW - boxW));
          boxY = std::clamp(target.y, 0, std::max(0, clientH - 2 * boxH - ScaleBorderThickness(28, totalScale)));
          if (g_PluginCtx) {
              const std::array<int, 4> current{clientW, clientH, boxX, boxY};
              static std::array<int, 4> previous{};
              if (previous != current) {
                  previous = current;
                  char message[176]{};
                  std::snprintf(message, sizeof(message),
                      "Stash grid: reference search position (%d,%d) in %dx%d; storage calibration=%s.",
                      boxX, boxY, clientW, clientH, referenceAnchor.scale > 0 ? "ready" : "pending");
                  g_PluginCtx->LogInfo(message);
              }
          }
      }

    	// A windowed client or a mod whose tab strip sits further right can push the
    	// docked bar past an edge. Slide it back inside instead of dropping the whole
    	// UI: a slightly moved search box is far more useful than no search box, and
    	// the page grid keeps working because the layout stays valid.
    	if (boxW > clientW) boxW = clientW;
    	if (boxH > clientH) boxH = clientH;
    	if (boxW <= 0 || boxH <= 0) {
    		return bail("Stash grid: anchor reported a zero-sized box; the search box and page grid stay hidden.");
    	}
    	const int maxBoxX = std::max(0, clientW - boxW);
    	const int maxBoxY = std::max(0, clientH - boxH);
    	const bool boxClamped = boxX < 0 || boxY < 0 || boxX > maxBoxX || boxY > maxBoxY;
    	boxX = std::clamp(boxX, 0, maxBoxX);
    	boxY = std::clamp(boxY, 0, maxBoxY);
    	if (boxClamped && g_PluginCtx != nullptr) {
    		static int loggedBoxX = -1, loggedBoxY = -1, loggedBoxW = -1;
    		if (loggedBoxX != boxX || loggedBoxY != boxY || loggedBoxW != boxW) {
    			loggedBoxX = boxX;
    			loggedBoxY = boxY;
    			loggedBoxW = boxW;
    			char message[224]{};
    			std::snprintf(
    				message,
    				sizeof(message),
    				"Stash grid: search bar pulled inside a %dx%d client to (%d,%d,%dx%d) scale=%.3f.",
    				clientW,
    				clientH,
    				boxX,
    				boxY,
    				boxW,
    				boxH,
    				static_cast<double>(totalScale));
    			g_PluginCtx->LogInfo(message);
    		}
    	}

    	const int minBoxW  = ScaleBorderThickness(MinimumSearchWidth, totalScale);
    	const int textPadX = ScaleBorderThickness(18, totalScale);
    	const int btnW     = boxH;
    	if (boxW < minBoxW || boxW - btnW - textPadX * 2 <= 0) {
    		return bail("Stash grid: anchor box is too narrow for the search field; the search box and page grid stay hidden.");
    	}

    	layout.searchBox           = IntRect{ boxX, boxY, boxW, boxH };
    	layout.pageButtonRect      = IntRect{ boxX + boxW - btnW, boxY, btnW, boxH };
    	layout.searchTextRect      = IntRect{ boxX + textPadX, boxY, boxW - btnW - textPadX * 2, boxH };
    }

    layout.valid = true;
    layout.scale = totalScale;
    layout.dropdownScale = totalScale;
    layout.clampedScrollOffset = scrollOffset;

 // Shared-page rails. One rail engine places every rail: the single-sided
 // layout uses one, the split layout uses two. Each rail owns its own columns,
 // rows, scroll offset and scrollbar. Placement is either snapped to the native
 // storage grid rectangle (default) or taken verbatim from a written origin.
 // A collapsed flyout and an unplaceable rail both look identical on screen
 // (nothing drawn), so record which one it was. Error level is deliberate: the
 // loader writes errors to disk but drops informational lines.
 if(g_PluginCtx!=nullptr){
  static int lastPanelState=-1;
  uint8_t currentTab=255;
  const bool sharedTab=SafeCall_U8FromPtr(g_Native.fnBankPanelGetSelectedTab,bankPanel,&currentTab)&&currentTab==1;
  const int panelState=(pagePickerOpen?1:0)|(sharedTab?2:0);
  if(panelState!=lastPanelState){
   lastPanelState=panelState;
   char message[192]{};
   std::snprintf(message,sizeof(message),
     "Stash grid diag: panelOpen=%d sharedTab=%d (tab=%u) client=%dx%d.",
     pagePickerOpen?1:0,sharedTab?1:0,static_cast<unsigned>(currentTab),clientW,clientH);
   g_PluginCtx->LogError(message);
  }
 }

 // The flyout is available on every stash tab, including Personal, Shared, Runes,
 // Gems and Other. Clicking a page from another tab
 // switches to the shared tab and jumps straight to that page, so the flyout
 // doubles as a page launcher. Visibility is still controlled by
 // g_PagePickerOpen alone: only the arrow right of the search box toggles it.
 if(pagePickerOpen) {
  const int storageLeft=hasStorageBounds?storagePos[0]:0;
  const int storageRight=hasStorageBounds?storagePos[0]+storageWidth:0;
  const int storageTop=hasStorageBounds?storagePos[1]:0;
  const int snapGap=ScaleBorderThickness(6,totalScale);
  const int inventoryLeft=GetVisibleInventoryLeft(clientW);
  const int rightLimit=inventoryLeft>0?inventoryLeft-snapGap:clientW;

  if(prefs.logBounds&&hasStorageBounds&&g_PluginCtx){
   static std::array<int,4> previousBounds{};
   const std::array<int,4> currentBounds{storageLeft,storageTop,storageWidth,storageHeight};
   if(currentBounds!=previousBounds){
    previousBounds=currentBounds;
    char message[224]{};
    std::snprintf(message,sizeof(message),
      "Stash grid bounds: left=%d top=%d width=%d height=%d (client %dx%d scale=%.4f).",
      storageLeft,storageTop,storageWidth,storageHeight,clientW,clientH,static_cast<double>(totalScale));
    g_PluginCtx->LogInfo(message);
   }
  }

  // 0.4 declarative layout. Each enabled side is one seven-slot record; the
  // engine honours every written number verbatim and only derives `auto` slots.
  // Anything that does not fit the window grows a scrollbar instead of being
  // silently shrunk, so what the player writes is what gets drawn.
  const bool snapMode=prefs.snap;
  const bool wantLeft=prefs.left.enabled;
  const bool wantRight=prefs.right.enabled;
  const int snapGapPx=ScaleBorderThickness(6,totalScale);
  const int rightGapW=hasStorageBounds?std::max(0,(inventoryLeft>0?inventoryLeft-snapGapPx:clientW)-(storageRight+snapGapPx)):clientW;
  const int leftGapW=hasStorageBounds?std::max(0,storageLeft-snapGapPx):clientW;

  auto buildRequest=[&](const GridSideSpec& side,bool isLeft,size_t scrollRow,size_t scrollCol,size_t pages){
   StashGrid::RailRequest q{};
   q.clientW=clientW;
   q.clientH=clientH;
   q.columns=side.columns;
   q.rows=side.rows;
   q.cellWidth=side.cellWidth;
   q.cellHeight=side.cellHeight;
   q.pages=pages;
   q.scrollRow=scrollRow;
   q.scrollCol=scrollCol;
   q.anchorRightEdge=isLeft;
   if(side.referencePosition){
    const auto target = referencePosition({side.originX, side.originY});
    q.absolute = true;
    q.exactOrigin = true;
    q.originX = std::clamp(target.x, 0, clientW - 1);
    q.originY = std::clamp(target.y, 0, clientH - 1);
    q.availW = clientW - q.originX;
    q.availH = clientH - q.originY;
   }else if(snapMode&&hasStorageBounds){
    q.absolute=false;
    q.anchorX=isLeft?std::max(0,storageLeft-snapGapPx):std::max(0,storageRight+snapGapPx);
    q.anchorY=std::max(0,storageTop);
    q.availW=isLeft?leftGapW:rightGapW;
    q.availH=storageHeight;
   }else if(snapMode){
    // Snap was requested but the native storage rectangle could not be read:
    // fall back to the client edge so the rail still appears somewhere sane.
    q.absolute=true;
    q.originX=0;
    q.originY=0;
    q.availW=clientW;
    q.availH=clientH;
   }else{
    q.absolute=true;
    // Written origins are raw screen pixels measured at coordBaseHeight (e.g.
    // 1440 for 2560x1440). Scale them by current client height / reference so a
    // single config lands in the same visual spot at 720p / 1080p / 1440p / 4K.
    // cell size / gaps are design units and already scale inside PlanRail, so
    // scaling the origin here keeps origin and rail size in sync. 16:9 clients
    // have clientW proportional to clientH, making left-edge and centre-origin
    // scaling equivalent; non-16:9 is best-effort.
    int ox=side.originX, oy=side.originY;
    if(prefs.coordBaseHeight>0 && clientH>0){
     const double k=static_cast<double>(clientH)/static_cast<double>(prefs.coordBaseHeight);
     ox=static_cast<int>(std::llround(static_cast<double>(side.originX)*k));
     oy=static_cast<int>(std::llround(static_cast<double>(side.originY)*k));
     if(g_PluginCtx!=nullptr){
      static int lastK=0;
      const int kPct=static_cast<int>(std::llround(k*1000.0));
      if(kPct!=lastK){
       lastK=kPct;
       char message[224]{};
       std::snprintf(message,sizeof(message),
         "Stash grid coord scaling: base_h=%d client_h=%d factor=%.4f origin(%d,%d)->(%d,%d).",
         prefs.coordBaseHeight,clientH,k,side.originX,side.originY,ox,oy);
       g_PluginCtx->LogError(message);
      }
     }
    }
    q.originX=ox;
    q.originY=oy;
    q.availW=std::max(0,clientW-ox);
    q.availH=std::max(0,clientH-oy);
   }
   return q;
  };

  StashGrid::Rail leftRail{},rightRail{};
  size_t leftPages=0;
  if(wantLeft&&wantRight){
   // The left rail owns one screenful at most; the right rail continues the
   // numbering from there, so the split never restarts at page 1 on the right.
   const auto probe=StashGrid::PlanRail(totalScale,buildRequest(prefs.left,true,0,0,1));
   const size_t capacity=probe.valid?static_cast<size_t>(probe.columns)*static_cast<size_t>(probe.rows):0;
   leftPages=std::min(sharedPageCount,capacity);
  }else if(wantLeft){
   leftPages=sharedPageCount;
  }

  if(wantLeft&&leftPages){
   leftRail=StashGrid::PlanRail(totalScale,
     buildRequest(prefs.left,true,g_PagePickerScrollRow,g_PagePickerScrollCol,leftPages));
  }
  const size_t rightPages=sharedPageCount-leftPages;
  if(wantRight&&rightPages){
   auto q=buildRequest(prefs.right,false,g_PagePickerRightScrollRow,g_PagePickerRightScrollCol,rightPages);
   if(snapMode&&!hasStorageBounds&&!prefs.right.referencePosition)q.originX=0;
   rightRail=StashGrid::PlanRail(totalScale,q);
   if(snapMode&&!hasStorageBounds&&!prefs.right.referencePosition&&rightRail.valid){
    q.originX=std::max(0,clientW-rightRail.width);
    rightRail=StashGrid::PlanRail(totalScale,q);
   }
  }

  if(leftRail.valid||rightRail.valid){
   layout.pagePickerOpen=true;
   layout.pagePickerSplit=rightRail.valid;
   layout.pagePickerTotalPages=sharedPageCount;
   layout.pagePickerLeftPages=leftPages;
   const auto emitCells=[&](const StashGrid::Rail& rail,size_t firstPage,size_t pageCount){
    for(size_t vr=0;vr<rail.visibleRows;++vr){
     const size_t row=rail.scrollRow+vr;
     if(row>=rail.totalRows)break;
     for(size_t vc=0;vc<rail.visibleColumns;++vc){
      if(layout.pageCellCount>=kMaxPageGridVisibleCells)return;
      const size_t col=rail.scrollCol+vc;
      if(col>=static_cast<size_t>(rail.columns))break;
      const size_t local=row*static_cast<size_t>(rail.columns)+col;
      if(local>=pageCount)continue;
      const auto index=layout.pageCellCount++;
      layout.pageCellIndices[index]=firstPage+local;
      layout.pageCellIsShared[index]=true;
      layout.pageCellRects[index]={rail.CellX(static_cast<int>(col)),rail.CellY(row),
                                   rail.cellWidth,rail.rowHeight-rail.gap};
     }
    }
   };
   if(leftRail.valid){
    layout.pagePickerBox={leftRail.x,leftRail.y,leftRail.width,leftRail.height};
    layout.pagePickerColumns=static_cast<size_t>(leftRail.columns);
    layout.pagePickerTotalRows=leftRail.totalRows;
    layout.pagePickerVisRows=leftRail.visibleRows;
    layout.pagePickerScrollRow=leftRail.scrollRow;
    layout.pagePickerScrollCol=leftRail.scrollCol;
    layout.pagePickerVisColumns=leftRail.visibleColumns;
    layout.pagePickerHasScrollbar=leftRail.scrollbar;
    layout.pagePickerHasScrollbarH=leftRail.scrollbarH;
    if(leftRail.scrollbar){
     const auto scroll=StashGrid::ComputeRailScroll(leftRail);
     layout.pagePickerScrollbarTrack={scroll.x,scroll.y,scroll.width,scroll.height};
     layout.pagePickerScrollbarThumb={scroll.thumbX,scroll.thumbY,scroll.thumbWidth,scroll.thumbHeight};
    }
    if(leftRail.scrollbarH){
     const auto scroll=StashGrid::ComputeRailScrollH(leftRail);
     layout.pagePickerScrollbarTrackH={scroll.x,scroll.y,scroll.width,scroll.height};
     layout.pagePickerScrollbarThumbH={scroll.thumbX,scroll.thumbY,scroll.thumbWidth,scroll.thumbHeight};
    }
    emitCells(leftRail,0,leftPages);
   }
   if(rightRail.valid){
    layout.pagePickerRightBox={rightRail.x,rightRail.y,rightRail.width,rightRail.height};
    layout.pagePickerRightTotalRows=rightRail.totalRows;
    layout.pagePickerRightVisRows=rightRail.visibleRows;
    layout.pagePickerRightScrollRow=rightRail.scrollRow;
    layout.pagePickerRightScrollCol=rightRail.scrollCol;
    layout.pagePickerRightVisColumns=rightRail.visibleColumns;
    layout.pagePickerRightColumns=static_cast<size_t>(rightRail.columns);
    layout.pagePickerRightHasScrollbar=rightRail.scrollbar;
    layout.pagePickerRightHasScrollbarH=rightRail.scrollbarH;
    if(rightRail.scrollbar){
     const auto scroll=StashGrid::ComputeRailScroll(rightRail);
     layout.pagePickerRightScrollbarTrack={scroll.x,scroll.y,scroll.width,scroll.height};
     layout.pagePickerRightScrollbarThumb={scroll.thumbX,scroll.thumbY,scroll.thumbWidth,scroll.thumbHeight};
    }
    if(rightRail.scrollbarH){
     const auto scroll=StashGrid::ComputeRailScrollH(rightRail);
     layout.pagePickerRightScrollbarTrackH={scroll.x,scroll.y,scroll.width,scroll.height};
     layout.pagePickerRightScrollbarThumbH={scroll.thumbX,scroll.thumbY,scroll.thumbWidth,scroll.thumbHeight};
    }
    emitCells(rightRail,leftPages,rightPages);
   }
  }

  // Runs after the cells exist: a rail can measure fine and still emit no cells,
  // and that combination is exactly what looks like "the flyout is empty".
  if(g_PluginCtx!=nullptr){
   static std::string lastRailDiag;
   char message[460]{};
   std::snprintf(message,sizeof(message),
     "Stash grid diag: snap=%d pages=%zu sides=%d%d skin=%s storage=%s(%d,%d,%dx%d) invLeft=%d "
     "left=%s(%dx%d vis %zux%zu row %d) right=%s(%dx%d vis %zux%zu row %d) cells=%zu open=%d "
     "cell=%dx%d gap=%d scale=%.2f firstLeft=(%d,%d) firstRight=(%d,%d)",
     snapMode&&!prefs.left.referencePosition&&!prefs.right.referencePosition?1:0,sharedPageCount,wantLeft?1:0,wantRight?1:0,
     GridSkinName(g_GridPreferences.skin),
     hasStorageBounds?"ok":"missing",storageLeft,storageTop,storageWidth,storageHeight,
     inventoryLeft,
     leftRail.valid?"ok":"none",leftRail.columns,leftRail.rows,leftRail.visibleColumns,leftRail.visibleRows,leftRail.rowHeight,
     rightRail.valid?"ok":"none",rightRail.columns,rightRail.rows,rightRail.visibleColumns,rightRail.visibleRows,rightRail.rowHeight,
     layout.pageCellCount,layout.pagePickerOpen?1:0,
     rightRail.cellWidth,rightRail.rowHeight-rightRail.gap,rightRail.gap,layout.scale,
     leftRail.valid?leftRail.x+leftRail.padding:-1,leftRail.valid?leftRail.y+leftRail.padding:-1,
     rightRail.valid?rightRail.x+rightRail.padding:-1,rightRail.valid?rightRail.y+rightRail.padding:-1);
   if(lastRailDiag!=message){lastRailDiag=message;g_PluginCtx->LogError(message);}
  }
 }

	if (!prefs.searchEnabled || !showDropdown) {
		return layout;
	}

	const int rowTextPadX = ScaleBorderThickness(12, totalScale);

    std::array<int, 5> nominalSizes{};
    constexpr int nominal[] = {4, 12, 6, 14, 28};
    for (size_t i = 0; i < nominalSizes.size(); ++i) {
        if (!ScalePositiveDimension(nominal[i], totalScale, &nominalSizes[i])) return layout;
    }
    const auto [dropdownGapY, bottomMargin, dropdownPad, scrollbarWidth, minThumbHeight] = nominalSizes;

	const int     rowHeight   = boxH;
	const int64_t dropdownY64 = static_cast<int64_t>(boxY) + boxH + dropdownGapY;
	const int64_t maxBottom   = static_cast<int64_t>(clientH) - static_cast<int64_t>(bottomMargin);
	const int64_t availH      = maxBottom - static_cast<int64_t>(dropdownPad) * 2 - dropdownY64;
	if (rowHeight <= 0 || dropdownY64 < 0 || dropdownY64 > 2147483647LL || availH < rowHeight) {
		return layout;
	}

	const int    dropdownY  = static_cast<int>(dropdownY64);
	const int headerHeight=std::max(12,rowHeight*2/3);
    const size_t maxFitRows = std::max<size_t>(1,static_cast<size_t>(availH/(rowHeight+headerHeight)));

    const auto& searchResults = *searchSnapshot;
    const auto matchCount = searchResults.size();
	size_t visibleRows = std::min({ kMaxDropdownVisibleRows, matchCount, maxFitRows });
	if (visibleRows == 0) {
		return layout;
	}


    const auto startsGroup = [&](size_t index) {
        if (index >= searchResults.size() || !searchResults[index].hasTarget) return false;
        if (!index || !searchResults[index - 1].hasTarget) return true;
        const auto& item = searchResults[index];
        const auto& previous = searchResults[index - 1];
        return item.target.isShared != previous.target.isShared ||
               item.target.pageIndex != previous.target.pageIndex || item.setName != previous.setName;
    };
    const auto language = StashUi::CurrentLanguage();
    const auto& strings = StashUi::Text(language);
    const bool ringSockets = StashUi::UsesSocketRing(language);
    const bool original = prefs.searchOriginalNames;
    const int reservedScrollW = visibleRows < matchCount || (original && matchCount > 1) ? scrollbarWidth : 0;
    const int gap = std::max(4, ScaleBorderThickness(9, totalScale));
    const int markerW = std::max(12, ScaleBorderThickness(18, totalScale));
    const auto measure = [&](std::wstring_view text, int height) {
        if (const int width = StashTexture::MeasureSearchLabel(text, height)) return width;
        uint32_t width{}, measuredHeight{};
        const IntRect area{0, 0, clientW, height};
        if (MeasureNativeText(text, area, textStyleBuf, totalScale * .82f, &width, &measuredHeight) && width) {
            return static_cast<int>(std::min(width, static_cast<uint32_t>(clientW)));
        }
        return static_cast<int>(text.size()) * height / 2;
    };
    struct DropdownMetrics {
        std::weak_ptr<const MatchList> matches;
        int rowHeight{};
        int clientWidth{};
        float scale{};
        size_t visibleRows{};
        bool overlayFont{};
        bool previewEnabled{};
        int previewWidth{};
        int contentWidth{};
        int maxHeaders{};
        int64_t availableHeight{};
        std::shared_ptr<const OriginalDropdownPlan> originalPlan;
        std::unordered_map<uint32_t, int> socketWidths;
        std::vector<int> titleWidths;
        std::vector<std::shared_ptr<const std::vector<std::wstring>>> originalLines;
    };
    static DropdownMetrics metrics;
    static auto metricsLanguage = StashUi::Language::English;
    const bool overlayFont = StashTexture::Ready();
    if (metrics.matches.lock() != searchSnapshot || metrics.rowHeight != rowHeight ||
        metrics.clientWidth != clientW || metrics.scale != totalScale ||
        metrics.visibleRows != visibleRows || metrics.availableHeight != availH || metrics.overlayFont != overlayFont ||
        metrics.previewEnabled != prefs.searchPreviewEnabled || metricsLanguage != language) {
        metrics = {};
        metricsLanguage = language;
        metrics.matches = searchSnapshot;
        metrics.rowHeight = rowHeight;
        metrics.clientWidth = clientW;
        metrics.scale = totalScale;
        metrics.visibleRows = visibleRows;
        metrics.availableHeight = availH;
        metrics.overlayFont = overlayFont;
        metrics.previewEnabled = prefs.searchPreviewEnabled;
        if (metrics.previewEnabled)
            metrics.previewWidth = std::max(rowHeight, measure(strings.preview, rowHeight - 4) + gap * 2);
        metrics.contentWidth = 80;
        std::unordered_map<std::wstring_view, int> widths;
        metrics.titleWidths.reserve(matchCount);
        const auto widthOf = [&](std::wstring_view text) {
            auto [entry, fresh] = widths.try_emplace(text);
            if (fresh) entry->second = measure(text, rowHeight);
            return entry->second;
        };
        std::vector<size_t> groupStarts;
        int widestControls = 0;
        for (size_t i = 0; i < matchCount; ++i) {
            const auto& result = searchResults[i];
            int titleW = 0;
            if (original) {
                std::wstring_view lines = result.displayText;
                while (!lines.empty()) {
                    const auto end = lines.find(L'\n');
                    titleW = std::max(titleW, measure(OcStashLookup::PlainLine(lines.substr(0, end)), rowHeight));
                    if (end == std::wstring_view::npos) break;
                    lines.remove_prefix(end + 1);
                }
            } else titleW = widthOf(result.displayText);
            metrics.titleWidths.push_back(titleW);
            const int typeW = result.itemTypeText.empty() ? 0 : widthOf(result.itemTypeText) + gap * 2 + 1;
            int socketW = 0;
            if (result.sockets) {
                auto [sockets, fresh] = metrics.socketWidths.try_emplace(result.sockets);
                if (fresh) {
                    const int ringWidth = ringSockets
                        ? StashUi::SocketRingDiameter(rowHeight) + StashUi::SocketRingGap(rowHeight) : 0;
                    sockets->second = measure(SearchSocketLabel(result.sockets, language), rowHeight) + gap + ringWidth;
                }
                socketW = sockets->second + gap;
            }
            const int controls = result.hasTarget
                ? markerW + SearchPreviewColumnWidth(metrics.previewEnabled, metrics.previewWidth, gap) : 0;
            widestControls = std::max(widestControls, socketW + controls);
            metrics.contentWidth = std::max(metrics.contentWidth, titleW + typeW + gap + socketW + controls);

            if (startsGroup(i)) {
                groupStarts.push_back(i);
                const auto heading = FormatSearchHeading(result.setName, result.target.isShared, result.target.pageIndex, strings);
                metrics.contentWidth = std::max(metrics.contentWidth, measure(heading, headerHeight));
            }
        }
        if (original) {
            const int labelWidth = std::max(1, std::min(metrics.contentWidth,
                clientW - 16 - 2 * (rowTextPadX + dropdownPad) - reservedScrollW) - widestControls);
            std::vector<size_t> lineCounts;
            lineCounts.reserve(matchCount);
            for (const auto& result : searchResults) {
                auto lines = WrapOriginalSearchTitle(result.displayText, labelWidth,
                    [&](std::wstring_view text) { return measure(text, rowHeight); });
                lineCounts.push_back(lines.size());
                metrics.originalLines.push_back(
                    std::make_shared<const std::vector<std::wstring>>(std::move(lines)));
            }
            metrics.originalPlan = std::make_shared<const OriginalDropdownPlan>(
                PlanOriginalDropdown(lineCounts, groupStarts, rowHeight, static_cast<int>(availH), headerHeight));
        } else {
            metrics.maxHeaders = static_cast<int>(MaxDropdownHeadings(groupStarts, matchCount, visibleRows));
        }
    }
    const auto& plan = metrics.originalPlan;
    const size_t maxScroll = plan ? plan->maxScroll : matchCount - visibleRows;
    const size_t clampedScroll = std::min(scrollOffset, maxScroll);
    const bool hasScrollbar = maxScroll != 0;
    const int scrollW = hasScrollbar ? scrollbarWidth : 0;
    if (plan) visibleRows = plan->windows[clampedScroll].count;
    const int actualHeaderHeight = plan ? plan->headerHeight : headerHeight;
    const bool showHeaders = plan ? actualHeaderHeight > 0 :
        static_cast<int64_t>(visibleRows) * rowHeight + metrics.maxHeaders * headerHeight <= availH;
    const int rowsHeight = plan ? plan->windows[clampedScroll].height :
        static_cast<int>(visibleRows) * rowHeight + (showHeaders ? metrics.maxHeaders * headerHeight : 0);
    const int dropdownH = rowsHeight + dropdownPad * 2;
    const int dropdownW = std::clamp(metrics.contentWidth + 2 * (rowTextPadX + dropdownPad) + scrollW,
                                     1, std::max(1, clientW - 16));
    const int dropdownX = std::clamp(boxX, 8, std::max(8, clientW - dropdownW - 8));
	const int innerX    = dropdownX + dropdownPad;
	const int innerY    = dropdownY + dropdownPad;
	const int innerW    = dropdownW - dropdownPad * 2;
	const int innerH    = rowsHeight;
	if (innerW <= 0 || innerH <= 0 || dropdownY + dropdownH > static_cast<int>(maxBottom)) {
		return layout;
	}

	const int rowTextW = innerW - scrollW - rowTextPadX * 2;
	if (rowTextW <= 0) {
		return layout;
	}

	layout.visibleRowCount     = visibleRows;
	layout.dropdownBox         = IntRect{ dropdownX, dropdownY, dropdownW, dropdownH };
	layout.clampedScrollOffset = clampedScroll;
    layout.maxDropdownScroll = maxScroll;
    layout.originalDropdown = plan;
	layout.hasScrollbar        = hasScrollbar;

	if (hasScrollbar) {
		const int trackX = (dropdownX + dropdownW) - scrollbarWidth - dropdownPad;
		const int trackY = innerY;
		const int trackW = scrollbarWidth;
		const int trackH = innerH;
		if (trackX < innerX || trackW <= 0 || trackH <= 0) {
			return layout;
		}
		int thumbH = trackH;
        const int minimumThumb = plan ? std::min(minThumbHeight, std::max(1, trackH - 1)) : minThumbHeight;
		if (minimumThumb < trackH) {
			const double rawThumbH = std::round(
				(static_cast<double>(trackH) * static_cast<double>(visibleRows)) / static_cast<double>(matchCount));
            const int longest = plan ? trackH - 1 : trackH;
			thumbH = std::clamp(static_cast<int>(rawThumbH), minimumThumb, longest);
		}
		int          thumbY    = trackY;
		if (maxScroll > 0 && trackH > thumbH) {
			const double rawOffset = std::round(
				(static_cast<double>(trackH - thumbH) * static_cast<double>(clampedScroll)) / static_cast<double>(maxScroll));
			thumbY += std::clamp(static_cast<int>(rawOffset), 0, trackH - thumbH);
		}
		layout.scrollbarTrack = IntRect{ trackX, trackY, trackW, trackH };
		layout.scrollbarThumb = IntRect{ trackX, thumbY, trackW, thumbH };
	}

    int rowY=innerY;
    for(size_t i=0;i<visibleRows;++i){
        const size_t match=clampedScroll+i;
        const int itemRowHeight = plan ? plan->rowHeights[match] : rowHeight;
        if (showHeaders && searchResults[match].hasTarget && (match == clampedScroll || startsGroup(match))) {
            layout.dropdownHeaders[i]={innerX+rowTextPadX,rowY,rowTextW,actualHeaderHeight};
            rowY+=actualHeaderHeight;
        }
        const bool target=match<searchResults.size()&&searchResults[match].hasTarget;
        const int columnLeft = innerX + rowTextPadX;
        const int columnRight = columnLeft + rowTextW;
        const int buttonW = target ? std::min(metrics.previewWidth, rowTextW / 2) : 0;
        const int textRight = columnRight - SearchPreviewColumnWidth(target && metrics.previewEnabled, buttonW, gap);
        const int textLeft = columnLeft + (target ? markerW : 0);
        const auto sockets = metrics.socketWidths.find(searchResults[match].sockets);
        const int desiredSocketW = sockets == metrics.socketWidths.end() ? 0 : sockets->second;
        const int socketW = std::min(desiredSocketW, std::max(0, textRight - textLeft - gap - 16));
        const int labelRight = textRight - (socketW ? socketW + gap : 0);
        layout.dropdownRows[i] = {innerX, rowY, std::max(1, textRight - innerX), itemRowHeight};
        layout.dropdownTextRects[i] = {textLeft, rowY, std::max(1, labelRight - textLeft), itemRowHeight};
        layout.dropdownTitleWidths[i] = metrics.titleWidths[match];
        if (original) layout.dropdownOriginalLines[i] = metrics.originalLines[match];
        const int controlY = rowY + (itemRowHeight - rowHeight) / 2;
        if (socketW) layout.dropdownSockets[i] = {textRight - socketW, controlY, socketW, rowHeight};
        if (buttonW) layout.dropdownPreviews[i] = {columnRight - buttonW, controlY + 2, buttonW, rowHeight - 4};
        layout.dropdownMatchIndices[i]=match;
        rowY+=itemRowHeight;
    }

	return layout;
}

std::wstring FitNativePageNote(std::wstring_view note, const IntRect& box, const void* style,
                              float scale, bool& clipped) {
    clipped = false;
    if (note.empty() || !box.IsValid()) return {};
    const auto widthOf = [&](std::wstring_view text) -> std::optional<uint32_t> {
        uint32_t w = 0, h = 0;
        if (!MeasureNativeText(text, box, style, scale, &w, &h)) return std::nullopt;
        return w;
    };
    const auto width = widthOf(note);
    if (!width) return {};
    if (*width <= static_cast<uint32_t>(box.width)) return std::wstring(note);
    clipped = true;
    constexpr wchar_t ellipsis = L'\u2026';
    const auto minWidth = widthOf(std::wstring_view(&ellipsis, 1));
    if (!minWidth || *minWidth > static_cast<uint32_t>(box.width)) return {};

    std::vector<size_t> ends{0};
    for (size_t i = 1; i <= note.size(); ++i) {
        if (i < note.size() && note[i - 1] >= 0xD800 && note[i - 1] <= 0xDBFF &&
            note[i] >= 0xDC00 && note[i] <= 0xDFFF) continue;
        ends.push_back(i);
    }
    const auto prefixFits = [&](size_t end) {
        std::wstring candidate(note.substr(0, end));
        candidate += ellipsis;
        const auto extent = widthOf(candidate);
        return extent && *extent <= static_cast<uint32_t>(box.width);
    };
    const auto tooWide = std::partition_point(ends.begin(), ends.end(), prefixFits);
    if (tooWide == ends.begin()) return {};
    return std::wstring(note.substr(0, *std::prev(tooWide))) + ellipsis;
}

void DrawPageNoteTooltip(const IntRect& page, std::wstring_view text, const void* style, float scale) {
    const HWND game = FindGameWindow();
    POINT cursor{};
    RECT client{};
    if (!game || GetForegroundWindow() != game || !GetCursorPos(&cursor) ||
        !ScreenToClient(game, &cursor) || !GetClientRect(game, &client)) return;
    const IntRect clientBounds{0, 0, client.right, client.bottom};
    if (!clientBounds.Contains(cursor.x, cursor.y) || !page.Contains(cursor.x, cursor.y)) return;

    int padX, padY, gap;
    if (!ScalePositiveDimension(10, scale, &padX) || !ScalePositiveDimension(6, scale, &padY) ||
        !ScalePositiveDimension(8, scale, &gap)) return;
    uint32_t textWidth = 0, textHeight = 0;
    if (!MeasureNativeText(text, clientBounds, style, scale, &textWidth, &textHeight)
        || !textWidth || !textHeight) return;
    const auto width = static_cast<int64_t>(textWidth) + padX * 2LL;
    const auto height = static_cast<int64_t>(textHeight) + padY * 2LL;
    if (width + 2LL * gap > clientBounds.width || height + 2LL * gap > clientBounds.height) return;
    const int w = static_cast<int>(width), h = static_cast<int>(height);
    const int x = std::clamp<int>(cursor.x, gap, clientBounds.width - w - gap);
    int y = page.y - gap - h;
    if (y < gap) y = std::clamp(page.y + page.height + gap, gap, clientBounds.height - h - gap);
    const IntRect tooltip{x, y, w, h};
    DrawFilledRect(tooltip, kColorDropdownRowBg);
    DrawRectBorder(tooltip, kColorFocusedBorder, ScaleBorderThickness(2, scale));
    DrawNativeText(text, {x + padX, y + padY, static_cast<int>(textWidth), static_cast<int>(textHeight)}, style, scale);
    StashTexture::RecordNativeTooltip(tooltip, {});
}

// Resolve the game tab labels and the language inherited from the game launcher.
void EnsureLocalizedTabLabels() {
	{
		std::lock_guard<std::mutex> lock(g_StateMutex);
		if (g_PlaceholderResolved) {
			return;
		}
	}
	std::wstring personalLbl  = L"Personal";
	std::wstring gemsLbl      = L"Gems";
	std::wstring materialsLbl = L"Materials";
	std::wstring runesLbl     = L"Runes";
	const bool personalResolved = LookupLocalizedString("personal", 8, personalLbl);
	LookupLocalizedString("gems", 4, gemsLbl);
	LookupLocalizedString("materials", 9, materialsLbl);
	LookupLocalizedString("runes", 5, runesLbl);
    if (!StashUi::ConfiguredLanguage()) {
        const auto native = StashStandalone::RefreshUiLanguage(g_PluginCtx)
            ? std::optional{StashUi::FromCode(StashStandalone::UiLanguageCode(StashStandalone::CurrentUiLanguage()))
                                    .value_or(StashUi::Language::English)}
            : personalResolved ? StashUi::FromPersonalLabel(personalLbl) : std::nullopt;
        if (native && StashUi::nativeLanguage.exchange(*native, std::memory_order_relaxed) != *native)
            g_MatchesDirty.store(true, std::memory_order_release);
    }
    if (!personalResolved) return;

	std::lock_guard<std::mutex> lock(g_StateMutex);
	if (!g_PlaceholderResolved) {
		g_TabLabelPersonal    = std::move(personalLbl);
		g_TabLabelGems        = std::move(gemsLbl);
		g_TabLabelMaterials   = std::move(materialsLbl);
		g_TabLabelRunes       = std::move(runesLbl);
		g_PlaceholderResolved = true;
	}
}

// 0x87A0: Main UI rendering routine for the search box, page-picker button/grid, dropdown rows, scrollbar, and tooltip

struct CellTypography {float number{},caption{};};
auto FitNativeCellText(std::wstring_view sample,const IntRect& rect,const void* style,float maximum) -> float {
 float lo=maximum*.35f,hi=maximum,best=lo;
 for(int i=0;i<12;++i){float test=(lo+hi)*.5f;uint32_t width=0,height=0;
  if(MeasureNativeText(sample,rect,style,test,&width,&height)&&width<=static_cast<uint32_t>(rect.width)&&height<=static_cast<uint32_t>(rect.height)){best=test;lo=test;}else hi=test;}
 return best;
}
auto GridCellTypography(const IntRect& cell,const void* style,float scale) -> CellTypography {
 static unsigned char cachedStyle[0xB0]{};static int w=0,h=0;static float dpi=0;static CellTypography value{};
 if(w!=cell.width||h!=cell.height||dpi!=scale||std::memcmp(cachedStyle,style,sizeof(cachedStyle))!=0){
  const IntRect line{0,0,cell.width-6,std::max(1,(cell.height-6)/2)};
  value.number=FitNativeCellText(L"205",line,style,scale*.60f);value.caption=FitNativeCellText(L"符文",line,style,scale*.60f);
  w=cell.width;h=cell.height;dpi=scale;std::memcpy(cachedStyle,style,sizeof(cachedStyle));
 }
 return value;
}
void DrawCenteredCellText(std::wstring_view text,const IntRect& rect,const void* style,float scale) {
 uint32_t width=0,height=0;if(!MeasureNativeText(text,rect,style,scale,&width,&height))return;
 const IntRect centered{rect.x+std::max(0,(rect.width-static_cast<int>(width))/2),rect.y+std::max(0,(rect.height-static_cast<int>(height))/2),std::min(rect.width,static_cast<int>(width)),std::min(rect.height,static_cast<int>(height))};
 DrawNativeText(text,centered,style,scale);
}

struct EditPaintState {
    std::wstring_view composition;
    size_t start{}, end{}, caret{};
    size_t selectedFrom{}, selectedTo{};
    bool hasComposition{}, showCaret{};
};

std::wstring ComposeEditLabel(std::wstring_view prefix, std::wstring_view text,
                              const EditPaintState& state) {
    std::wstring result(prefix);
    if (state.hasComposition && !state.composition.empty()) {
        const auto first = std::min(state.start, text.size());
        const auto last = std::clamp(state.end, first, text.size());
        result += text.substr(0, first);
        const auto compositionOffset = result.size();
        result += state.composition;
        if (state.showCaret) {
            result.insert(compositionOffset + std::min(state.caret, state.composition.size()), 1, L'|');
        }
        result += text.substr(last);
    } else {
        const auto first = std::min(state.selectedFrom, text.size());
        const auto last = std::clamp(state.selectedTo, first, text.size());
        result += text;
        if (state.showCaret && first == last) result.insert(prefix.size() + last, 1, L'|');
    }
    return result;
}

void DrawNativeEditSelection(std::wstring_view label, size_t from, size_t to,
                             const IntRect& field, const IntRect& textBox, const void* style,
                             float scale, float measuredScale, int verticalInset, const Color4f& fill,
                             bool frame) {
    const auto pixels = [&](size_t units) {
        uint32_t width = 0, height = 0;
        if (units) MeasureNativeText(label.substr(0, units), textBox, style, measuredScale, &width, &height);
        return std::min<int64_t>(width, textBox.width);
    };
    const int extra = ScaleBorderThickness(4, scale);
    const int inset = ScaleBorderThickness(verticalInset, scale);
    const auto left = pixels(from);
    const auto right = std::min<int64_t>(std::max(left, pixels(to)) + extra, textBox.width);
    if (right <= left || field.height <= 2LL * inset) return;
    const IntRect highlight{textBox.x + static_cast<int>(left), field.y + inset,
                            static_cast<int>(right - left), field.height - 2 * inset};
    DrawFilledRect(highlight, fill);
    if (frame) DrawRectBorder(highlight, kColorFocusedBorder, 1);
}

void RenderSearchBarAndDropdown(uintptr_t bankPanel) {
	if (bankPanel == 0) {
		return;
	}
	EnsureLocalizedTabLabels();
	const uint64_t nowTickMs = GetTickCount64();

	uint64_t sharedPageCount  = 0;
	int64_t  activeSharedPage = -1;
	GetSharedStashPageInfo(bankPanel, &sharedPageCount, &activeSharedPage);
	uint8_t  activeParentTab  = 0;
	if (g_Native.fnBankPanelGetSelectedTab != 0) {
		SafeCall_BoolFromPtr(g_Native.fnBankPanelGetSelectedTab, bankPanel, &activeParentTab);
	}

    POINT cursorPt{-1, -1}, rawCursor{};
    bool hasRawCursorY = false;
    if (const HWND game = ForegroundGame()) {
        RECT client{};
        hasRawCursorY = GetCursorPos(&rawCursor) && ScreenToClient(game, &rawCursor) &&
                        GetClientRect(game, &client);
        if (hasRawCursorY && PtInRect(&client, rawCursor)) cursorPt = rawCursor;
    }
    const int rawCursorX = rawCursor.x, rawCursorY = rawCursor.y;

	const auto activeDragMode = static_cast<ScrollbarDragMode>(g_ScrollbarDragMode.load(std::memory_order_acquire));

	std::wstring                                   query;
	std::wstring                                   placeholder;
	std::wstring                                   personalLbl;
	std::wstring                                   gemsLbl;
	std::wstring                                   materialsLbl;
	std::wstring                                   runesLbl;
	std::wstring                                   imeComp;
    SelectedSearchItem clickedItem{};
    bool searchResultsPinned = false;
	std::shared_ptr<const MatchList>               matchesSnapshot;
	bool                                           isFocused            = false;
	bool                                           placeholderSelected  = false;
	bool                                           placeholderCleared   = false;
	bool                                           imeComposing         = false;
	uint32_t                                       imeStart             = 0;
	uint32_t                                       imeEnd               = 0;
	uint32_t                                       imeCursor            = 0;
	uint32_t                                       selStart             = 0;
	uint32_t                                       selEnd               = 0;
	size_t                                         selectedIndex        = 0;
	bool                                           keyboardSelection    = false;
	size_t                                         scrollOffset         = 0;
	bool                                           pagePickerOpen       = false;
	size_t                                         pagePickerScrollRow  = 0;
	size_t                                         pagePickerRightScrollRow = 0;
	size_t                                         pagePickerScrollCol  = 0;
	size_t                                         pagePickerRightScrollCol = 0;
	std::wstring                                   customPersonalName;
	std::vector<std::pair<uint64_t, std::wstring>> customSharedNames;
	bool                                           isRenamingTab        = false;
	bool                                           renamingTabIsShared  = true;
	uint64_t                                       renamingTabPageIndex = 0;
	std::wstring                                   tabRenameText;
	bool                                           saveClosedRename     = false;
	StashSearchConfig                              closedRenameCfg{};
	uint32_t                                       customPersonalColor  = 0;
	std::vector<std::pair<uint64_t, uint32_t>>     customSharedColors;
	bool                                           colorPickerOpen      = false;
	bool                                           colorPickerShared    = true;
	uint64_t                                       colorPickerPage      = 0;
	int                                            colorPickerHover     = -1;
	uint32_t                                       colorPickerCurrent   = 0;
	{
		std::lock_guard<std::mutex> lock(g_StateMutex);
		if (!g_WasPanelActive) {
			if (g_IsRenamingTab && CommitActiveTabRenameLocked()) {
				saveClosedRename = true;
				closedRenameCfg  = SnapshotPersistedConfigLocked();
			}
			g_WasPanelActive      = true;
			g_IsFocused           = false;
			g_IsRenamingTab       = false;
			g_TabRenameText.clear();
			g_PlaceholderSelected = false;
			g_PlaceholderCleared  = false;
			g_TabColorPickerOpen  = false;
			g_TabColorPickerHover = -1;
			g_TabColorPickerGeometry  = {};
		}
		if (activeDragMode != ScrollbarDragMode::None && hasRawCursorY && g_CurrentLayout.valid) {
			if (activeDragMode == ScrollbarDragMode::PagePickerH || activeDragMode == ScrollbarDragMode::PagePickerRightH) {
				ApplyScrollbarDragAtXLocked(activeDragMode, rawCursorX);
			} else {
				ApplyScrollbarDragAtYLocked(activeDragMode, rawCursorY);
			}
		}
		if (g_PendingCenterPagePicker && sharedPageCount > 0) {
			CenterPagePickerOnSharedPageLocked(g_PendingCenterPageIndex, static_cast<size_t>(sharedPageCount));
			g_PendingCenterPagePicker = false;
		}
		query                = g_QueryText;
		placeholder          = StashUi::Text().search;
		personalLbl          = g_TabLabelPersonal;
		gemsLbl              = g_TabLabelGems;
		materialsLbl         = g_TabLabelMaterials;
		runesLbl             = g_TabLabelRunes;
		imeComp              = g_ImeCompositionText;
		matchesSnapshot      = g_Matches;
        clickedItem = g_ClickedSearchItem;
        searchResultsPinned = g_SearchResultsPinned;
		isFocused            = g_IsFocused;
		placeholderSelected  = g_PlaceholderSelected;
		placeholderCleared   = g_PlaceholderCleared;
		imeComposing         = g_ImeComposing;
		imeStart             = g_ImeCursorStart;
		imeEnd               = g_ImeCursorEnd;
		imeCursor            = g_ImeCursorPos;
		selStart             = g_SelStart;
		selEnd               = g_SelEnd;
		selectedIndex        = g_SelectedIndex;
		keyboardSelection    = g_SearchKeyboardSelection;
		scrollOffset         = g_ScrollOffset;
		pagePickerOpen       = g_PagePickerOpen;
		pagePickerScrollRow  = g_PagePickerScrollRow;
		pagePickerRightScrollRow = g_PagePickerRightScrollRow;
		pagePickerScrollCol      = g_PagePickerScrollCol;
		pagePickerRightScrollCol = g_PagePickerRightScrollCol;
		customPersonalName   = g_CustomPersonalTabName;
		customSharedNames    = g_CustomSharedTabNames;
		customPersonalColor  = g_CustomPersonalTabColor;
		customSharedColors   = g_CustomSharedTabColors;
		colorPickerOpen      = g_TabColorPickerOpen;
		colorPickerShared    = g_TabColorPickerShared;
		colorPickerPage      = g_TabColorPickerPage;
		colorPickerHover     = g_TabColorPickerHover;
		colorPickerCurrent   = g_TabColorPickerCurrent;
		isRenamingTab        = g_IsRenamingTab;
		renamingTabIsShared  = g_RenamingTabIsShared;
		renamingTabPageIndex = g_RenamingTabPageIndex;
		tabRenameText        = g_TabRenameText;
	}
	if (saveClosedRename) {
		SavePersistedConfig(g_PluginCtx, closedRenameCfg);
	}

    uintptr_t styleSourceWidget = 0;
    for (const char* candidate : {"gold_amount", "title"}) {
        if (SafeCall_FindChild(g_Native.fnWidgetFindChild, bankPanel, candidate, &styleSourceWidget) &&
            styleSourceWidget) break;
    }
    uint32_t fontIndex = 0;
    constexpr uintptr_t fontOffset = 0xB0;
    if (styleSourceWidget >= UINTPTR_MAX - 0xB4 || !styleSourceWidget ||
        !SafeReadU32(reinterpret_cast<const uint32_t*>(styleSourceWidget + fontOffset), &fontIndex)) {
        ClearCurrentLayout(nowTickMs);
        return;
    }

	alignas(16) uint8_t textStyleBuf[0xB0]{};
	if (!SafeCall_InitTextStyle(
			g_Native.fnInitTextStyle,
			textStyleBuf,
			fontIndex,
			reinterpret_cast<const float*>(styleSourceWidget + 0xB4))) {
		ClearCurrentLayout(nowTickMs);
		return;
	}

    const auto& matches = *matchesSnapshot;
	const bool            hasQuery           = !query.empty();
	const bool            searchBoxFocused   = g_GridPreferences.searchEnabled && isFocused && !isRenamingTab;
	const bool            tabRenameFocused   = isFocused && isRenamingTab;
	const bool            showSearchDropdown = OcStashLookup::ShowResults(searchBoxFocused, hasQuery, searchResultsPinned);
    const auto layout = ComputeSearchBarLayout(bankPanel, showSearchDropdown, matchesSnapshot,
        scrollOffset, pagePickerOpen, static_cast<size_t>(sharedPageCount), pagePickerScrollRow,
        pagePickerRightScrollRow, pagePickerScrollCol, pagePickerRightScrollCol, textStyleBuf);
    if (!layout.valid) {
        if (!g_LoggedFirstStashFrame.exchange(true, std::memory_order_acq_rel) && g_PluginCtx)
            g_PluginCtx->LogWarn("Stash grid: bank is drawing, but no valid control layout was produced.");
        ClearCurrentLayout(nowTickMs);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        const auto publishOffset = [](size_t& current, size_t captured, size_t placed) {
            if (captured == current) current = placed;
        };
        if (layout.visibleRowCount) publishOffset(g_ScrollOffset, scrollOffset, layout.clampedScrollOffset);
        if (layout.pagePickerOpen) {
            publishOffset(g_PagePickerScrollRow, pagePickerScrollRow, layout.pagePickerScrollRow);
            publishOffset(g_PagePickerRightScrollRow, pagePickerRightScrollRow, layout.pagePickerRightScrollRow);
            publishOffset(g_PagePickerScrollCol, pagePickerScrollCol, layout.pagePickerScrollCol);
            publishOffset(g_PagePickerRightScrollCol, pagePickerRightScrollCol, layout.pagePickerRightScrollCol);
        }
    }
    UpdateCurrentLayout(layout, true, nowTickMs);
    if (!g_LoggedFirstStashFrame.exchange(true, std::memory_order_acq_rel) && g_PluginCtx) {
        const auto& box = layout.searchBox;
        char msg[168];
        std::snprintf(msg, sizeof(msg), "Stash grid: first frame, search box %dx%d at %d,%d (scale %.3f, font %u)",
            box.width, box.height, box.x, box.y, static_cast<double>(layout.scale), fontIndex);
        g_PluginCtx->LogInfo(msg);
    }

	const bool caretBlinkOn    = ((nowTickMs / 500ULL) & 1ULL) == 0;


    // Immutable render packet: native interaction/IME remains authoritative.
    StashTexture::Frame skinFrame{};skinFrame.layout=layout;skinFrame.tick=nowTickMs;
    const bool darkSkin = g_GridPreferences.skin != GridSkin::Classic;
    skinFrame.skin = static_cast<int>(g_GridPreferences.skin);
    RECT skinClient{};if(GetClientRect(FindGameWindow(),&skinClient)){skinFrame.clientWidth=skinClient.right;skinFrame.clientHeight=skinClient.bottom;}
    auto skinInput=[&](const std::wstring& text,bool focus){StashTexture::Input i{};i.text=text;i.focused=focus;i.start=selStart;i.end=selEnd;i.composition=imeComp;i.composing=imeComposing;i.compStart=imeStart;i.compEnd=imeEnd;i.compCursor=imeCursor;i.blink=caretBlinkOn;return i;};
    skinFrame.search=skinInput(query,searchBoxFocused);skinFrame.search.placeholder=placeholder;skinFrame.search.placeholderSelected=placeholderSelected;skinFrame.search.placeholderCleared=placeholderCleared;
    skinFrame.buttonHovered=layout.pageButtonRect.Contains(cursorPt.x,cursorPt.y);
    // Click-to-pick-up state is queried on the game UI thread.
    {
        static uint64_t lastHeldQueryMs = 0;
        static bool     heldCached     = false;
        if (nowTickMs - lastHeldQueryMs >= 16 || lastHeldQueryMs == 0) {
            heldCached     = MaterialDepositNative::CursorHoldsItem(g_PluginCtx);
            lastHeldQueryMs = nowTickMs;
        }
        skinFrame.holdingItem = heldCached;
        if (heldCached && cursorPt.x >= 0 && cursorPt.y >= 0) {
            // The SDK exposes possession, but no cursor sprite extent. Centre an
            // estimate on the pointer, scaled in native inventory cells.
            ItemGridGeometry inventory{};
            const bool haveGrid = ReadItemGridGeometry(bankPanel, inventory);
            const double unitX = haveGrid ? inventory.stepX : 90.0 * layout.scale;
            const double unitY = haveGrid ? inventory.stepY : 90.0 * layout.scale;
            const int halfWidth = static_cast<int>(std::lround(std::clamp(unitX * 1.5, 12.0, 1024.0)));
            const int halfHeight = static_cast<int>(std::lround(std::clamp(unitY * 2.5, 16.0, 1536.0)));
            skinFrame.cursorItemArea = {cursorPt.x-halfWidth, cursorPt.y-halfHeight, 2*halfWidth, 2*halfHeight};
        }
    }
    const bool textureReady = StashTexture::Ready();
    constexpr Color4f searchPanel{0.085f, 0.085f, 0.085f, 0.95f};
    constexpr Color4f searchHover{0.38f, 0.38f, 0.38f, 0.60f};
    constexpr Color4f searchInk{1, 1, 1, 1};
    const void* inputStyle = textStyleBuf;
    if (layout.searchBox.IsValid()) {
        const bool hovered = layout.pageButtonRect.Contains(cursorPt.x, cursorPt.y);
        DrawSearchBoxWithRoundedTopRight(layout.searchBox, layout.pageButtonRect,
            hovered || layout.pagePickerOpen, kColorPageBtnHoverBg, kColorUnfocusedBorder,
            layout.pagePickerOpen, 1, layout.scale);
    }
    const auto paintSearchShape = [&](IntRect rect, const Color4f& color, bool border = false) {
        if (!rect.IsValid()) return;
        if (textureReady) skinFrame.searchShapes.push_back({rect, color, border});
        else if (border) DrawRectBorder(rect, color, 1);
        else DrawFilledRect(rect, color);
    };
    const auto paintLabel = [&](std::wstring_view text, IntRect rect, uint32_t rgb, bool centered,
                                bool preview = false) {
        if (text.empty() || !rect.IsValid()) return;
        if (textureReady) {
            auto& labels = preview ? skinFrame.previewLabels : skinFrame.searchLabels;
            labels.push_back({rect, std::wstring(text), rgb, centered});
        } else {
            const auto scale = FitNativeCellText(text, rect, textStyleBuf, layout.scale * .82f);
            if (centered) DrawCenteredCellText(text, rect, textStyleBuf, scale);
            else DrawNativeText(text, rect, textStyleBuf, scale);
        }
    };

    const auto paintItemSpans = [&](const std::vector<OcStashLookup::TooltipSpan>& spans, IntRect rect,
                                    bool centered, bool preview, bool original) {
        struct Part {
            std::wstring_view text;
            uint32_t color;
            int width;
            bool native;
        };
        std::vector<Part> parts;
        int totalWidth = 0;
        const auto add = [&](std::wstring_view text, uint32_t color, bool native) {
            if (text.empty()) return;
            int width = native ? 0 : StashTexture::MeasureSearchLabel(text, rect.height);
            if (width <= 0) {
                uint32_t measured{}, height{};
                if (MeasureNativeText(text, rect, textStyleBuf, layout.scale * .82f, &measured, &height))
                    width = static_cast<int>(measured);
            }
            width = std::max(width, std::max(1, rect.height / 4));
            totalWidth += width;
            parts.push_back({text, color, width, native});
        };
        for (const auto& span : spans) {
            if (!textureReady) {
                add(span.text, span.color, true);
                continue;
            }
            size_t start = 0;
            for (size_t i = 0; i < span.text.size(); ++i) {
                const wchar_t ch = span.text[i];
                if (!OcStashLookup::IsModItemGlyph(ch) || StashTexture::HasSearchGlyph(ch)) continue;
                add(std::wstring_view(span.text).substr(start, i - start), span.color, false);
                // E037 is reserved for the game's item badge sprite. In
                // original mode, ask the game for any other unknown MOD icon.
                if (original || ch == 0xE037)
                    add(std::wstring_view(span.text).substr(i, 1), span.color, true);
                start = i + 1;
            }
            add(std::wstring_view(span.text).substr(start), span.color, false);
        }
        if (parts.empty() || !rect.IsValid()) return;
        if (parts.size() == 1 && !parts.front().native) {
            paintLabel(parts.front().text, rect, parts.front().color, centered, preview);
            return;
        }
        const int available = std::min(totalWidth, rect.width);
        int x = rect.x + (centered ? (rect.width - available) / 2 : 0);
        int usedWidth = 0;
        for (const auto& part : parts) {
            const int next = usedWidth + part.width;
            const int width = static_cast<int>(int64_t(next) * available / totalWidth -
                                               int64_t(usedWidth) * available / totalWidth);
            const IntRect field{x, rect.y, width, rect.height};
            if (field.IsValid()) {
                if (part.native) {
                    const float rgb[]{float((part.color >> 16) & 255) / 255.f,
                        float((part.color >> 8) & 255) / 255.f, float(part.color & 255) / 255.f, 1.f};
                    alignas(16) uint8_t style[0xB0]{};
                    if (SafeCall_InitTextStyle(g_Native.fnInitTextStyle, style, fontIndex, rgb)) {
                        const auto scale = FitNativeCellText(part.text, field, style, layout.scale * .82f);
                        DrawNativeText(part.text, field, style, scale);
                    }
                } else {
                    paintLabel(part.text, field, part.color, false, preview);
                }
            }
            x += width;
            usedWidth = next;
        }
    };
    const auto paintItemText = [&](std::wstring_view text, IntRect rect, uint32_t color, bool centered,
                                   bool preview, bool original) {
        if (!text.empty()) paintItemSpans({{std::wstring(text), color}}, rect, centered, preview, original);
    };

	// Draw PoE-style Side Tab Flyout (docked to the right of the Stash panel)
	if (layout.pagePickerOpen && layout.pageCellCount != 0) {
		DrawFilledRect(layout.pagePickerBox, StashSkin::For(darkSkin).Outer);
        if(layout.pagePickerRightBox.IsValid())DrawFilledRect(layout.pagePickerRightBox, StashSkin::For(darkSkin).Outer);
		if (layout.pagePickerDividerRect.IsValid()) {
			DrawFilledRect(layout.pagePickerDividerRect, kColorFocusedBorder);
		}
		if (layout.pagePickerHasScrollbar) {
			const bool thumbActive = (activeDragMode == ScrollbarDragMode::PagePicker) ||
									 HitTestScrollbarRect(layout.pagePickerScrollbarThumb, layout.scale, cursorPt.x, cursorPt.y);
			DrawFilledRect(layout.pagePickerScrollbarTrack, kColorScrollbarTrack);
			DrawFilledRect(layout.pagePickerScrollbarThumb, thumbActive ? kColorMatchEdgeOuter : kColorScrollbarThumb);
		}
		if (layout.pagePickerRightHasScrollbar) {
			const bool thumbActive = (activeDragMode == ScrollbarDragMode::PagePickerRight) ||
									 HitTestScrollbarRect(layout.pagePickerRightScrollbarThumb, layout.scale, cursorPt.x, cursorPt.y);
			DrawFilledRect(layout.pagePickerRightScrollbarTrack, kColorScrollbarTrack);
			DrawFilledRect(layout.pagePickerRightScrollbarThumb, thumbActive ? kColorMatchEdgeOuter : kColorScrollbarThumb);
		}
		if (layout.pagePickerHasScrollbarH) {
			const bool thumbActive = (activeDragMode == ScrollbarDragMode::PagePickerH) ||
									 HitTestScrollbarRectH(layout.pagePickerScrollbarThumbH, layout.scale, cursorPt.x, cursorPt.y);
			DrawFilledRect(layout.pagePickerScrollbarTrackH, kColorScrollbarTrack);
			DrawFilledRect(layout.pagePickerScrollbarThumbH, thumbActive ? kColorMatchEdgeOuter : kColorScrollbarThumb);
		}
		if (layout.pagePickerRightHasScrollbarH) {
			const bool thumbActive = (activeDragMode == ScrollbarDragMode::PagePickerRightH) ||
									 HitTestScrollbarRectH(layout.pagePickerRightScrollbarThumbH, layout.scale, cursorPt.x, cursorPt.y);
			DrawFilledRect(layout.pagePickerRightScrollbarTrackH, kColorScrollbarTrack);
			DrawFilledRect(layout.pagePickerRightScrollbarThumbH, thumbActive ? kColorMatchEdgeOuter : kColorScrollbarThumb);
		}

		const int    cellPadX  = ScaleBorderThickness(4, layout.scale);
        std::wstring hoveredGridLabel; IntRect hoveredGridRect{};
        const bool textureGrid = textureReady;
        if (skinFrame.holdingItem && colorPickerOpen) {
            std::lock_guard<std::mutex> lock(g_StateMutex);
            g_TabColorPickerOpen = false;
            g_TabColorPickerHover = -1;
            g_TabColorPickerGeometry = {};
        }
		const size_t cellCount = std::min(layout.pageCellCount, kMaxPageGridVisibleCells);
        const size_t hoveredCell = PageGridCellAt(layout, cursorPt.x, cursorPt.y);
		auto tabColorFor = [&](bool shared, uint64_t page) noexcept -> uint32_t {
			if (!shared) {
				return customPersonalColor;
			}
			for (const auto& entry : customSharedColors) {
				if (entry.first == page) {
					return entry.second;
				}
			}
			return 0;
		};
		for (size_t i = 0; i < cellCount; ++i) {
			const IntRect& cellRect = layout.pageCellRects[i];
			const uint64_t pageIdx  = layout.pageCellIndices[i];
			const bool     isShared = layout.pageCellIsShared[i];
			const bool     isActive = isShared
										  ? (activeSharedPage >= 0 && pageIdx == static_cast<uint64_t>(activeSharedPage))
										  : (pageIdx == static_cast<uint64_t>(activeParentTab));
			const bool     isHovered          = i == hoveredCell;
			const bool     isRenamingThisCell = tabRenameFocused &&
												(renamingTabIsShared == isShared) &&
												(renamingTabPageIndex == pageIdx);
            const bool hasMatchOnPage = hasQuery && (isShared || !pageIdx) &&
                std::any_of(matches.begin(), matches.end(), [&](const MatchEntry& row) {
                    return row.hasTarget && row.target.isShared == isShared && row.target.pageIndex == pageIdx;
                });


            StashTexture::Cell skCell{};skCell.rect=cellRect;skCell.number=std::to_wstring(pageIdx+1);skCell.active=isActive;skCell.hovered=isHovered;skCell.editing=isRenamingThisCell;skCell.match=hasMatchOnPage;skCell.color=tabColorFor(isShared,pageIdx);if(isRenamingThisCell)skCell.edit=skinInput(tabRenameText,true);
			if (!skinFrame.holdingItem && colorPickerOpen && colorPickerShared == isShared && colorPickerPage == pageIdx) {
				// Palette floats off the cell's top-right corner, flipping below or to the
				// left when the screen edge is in the way. Same geometry the mouse hook
				// uses for hit testing, so the painted swatches and the clickable ones match.
				TabColorPanel geometry{};
				geometry.Resize(layout.scale, StashUi::IsChinese(StashUi::CurrentLanguage()));
				const int gap = std::max(1, static_cast<int>(std::lround(6.f * layout.scale)));
				const int panelW = geometry.panel.width;
				const int panelH = geometry.panel.height;
				const int   clientW = skinFrame.clientWidth > 0 ? skinFrame.clientWidth : 3840;
				const int   clientH = skinFrame.clientHeight > 0 ? skinFrame.clientHeight : 2160;
				int         panelX  = cellRect.x + cellRect.width + gap;
				int         panelY  = cellRect.y - panelH - gap;
				if (panelY < 4) {
					panelY = cellRect.y + cellRect.height + gap;
				}
				if (panelX + panelW > clientW - 4) {
					panelX = cellRect.x - panelW - gap;
				}
				panelX = std::clamp(panelX, 4, std::max(4, clientW - panelW - 4));
				panelY = std::clamp(panelY, 4, std::max(4, clientH - panelH - 4));
				skinFrame.colorPicker.visible    = true;
				geometry.panel.x = panelX;
				geometry.panel.y = panelY;
				skinFrame.colorPicker.geometry = geometry;
				skinFrame.colorPicker.hoverIndex = colorPickerHover;
				skinFrame.colorPicker.current    = colorPickerCurrent;
				{
					std::lock_guard<std::mutex> lock(g_StateMutex);
					g_TabColorPickerGeometry = geometry;
				}
			}
            if(!textureGrid){
            StashSkin::Paint(cellRect,isActive||isRenamingThisCell,isHovered&&!skinFrame.holdingItem,layout.scale,
                [](const IntRect& rect,const Color4f& color){DrawFilledRect(rect,color);},
                StashSkin::For(darkSkin));
            if(hasMatchOnPage)DrawRectBorder(cellRect,kColorMatchEdgeOuter,ScaleBorderThickness(2,layout.scale));
            if (skinFrame.holdingItem && isHovered && cellRect.width >= 10 && cellRect.height >= 10) {
                const IntRect edge{cellRect.x + 1, cellRect.y + 1, cellRect.width - 2, cellRect.height - 2};
                const IntRect inner{edge.x + 1, edge.y + 1, edge.width - 2, edge.height - 2};
                const IntRect glow{inner.x + 1, inner.y + 1, inner.width - 2, inner.height - 2};
                DrawFilledRect(inner, Color4f{.50f, .59f, .72f, .18f});
                DrawRectBorder(glow, Color4f{.57f, .65f, .77f, .28f}, 1);
                DrawRectBorder(edge, Color4f{.79f, .83f, .91f, .94f}, 1);
            }
            }

			if (cellRect.width > cellPadX * 2) {
				const IntRect lblRect{
					cellRect.x + cellPadX,
					cellRect.y,
					cellRect.width - cellPadX * 2,
					cellRect.height
				};

				std::wstring rowLabel;
				if (isRenamingThisCell) {
					const std::wstring prefix = isShared ? (std::to_wstring(pageIdx + 1) + L" ") : std::wstring{};
                    const EditPaintState state{imeComp, imeStart, imeEnd, imeCursor, selStart, selEnd,
                                               imeComposing, caretBlinkOn};
                    const size_t first = std::min<size_t>(state.selectedFrom, tabRenameText.size());
                    const size_t last = std::clamp<size_t>(state.selectedTo, first, tabRenameText.size());
                    if (!textureGrid && !(imeComposing && !imeComp.empty()) && first < last) {
                        DrawNativeEditSelection(prefix + tabRenameText, prefix.size() + first, prefix.size() + last,
                            cellRect, lblRect, textStyleBuf, layout.scale, layout.scale, 5, kColorTextSelectionBg, true);
                    }
                    rowLabel = ComposeEditLabel(prefix, tabRenameText, state);
				} else if (isShared) {
					std::wstring customName;
					for (const auto& [idx, name] : customSharedNames) {
						if (idx == pageIdx) {
							customName = name;
							break;
						}
					}
					rowLabel = customName.empty()
								   ? std::to_wstring(pageIdx + 1)
								   : (std::to_wstring(pageIdx + 1) + L" " + customName);
				} else if (pageIdx == 0) {
					rowLabel = customPersonalName.empty() ? personalLbl : customPersonalName;
				} else if (pageIdx == 2) {
					rowLabel = gemsLbl;
				} else if (pageIdx == 3) {
					rowLabel = materialsLbl;
				} else if (pageIdx == 4) {
					rowLabel = runesLbl;
				}

				if (!rowLabel.empty()) {


                    const auto number=std::to_wstring(pageIdx+1);std::wstring caption;
                    if(rowLabel.size()>number.size())caption=rowLabel.substr(number.size()+1);
                    auto font=GridCellTypography(cellRect,textStyleBuf,layout.scale);
                    if (g_GridPreferences.note.pixelSize > 0) {
                        const float ratio = g_GridPreferences.note.pixelSize / 18.f;
                        const IntRect sample{0,0,cellRect.width-6,std::max(1,(cellRect.height-6)/2)};
                        font.caption = FitNativeCellText(L"符文",sample,textStyleBuf,font.caption*ratio);
                    }
                    const int pad=std::max(2,ScaleBorderThickness(3,layout.scale));
                    const int half=(cellRect.height-pad*2)/2;
                    const IntRect numberRect{cellRect.x+pad,cellRect.y+pad,cellRect.width-pad*2,caption.empty()?cellRect.height-pad*2:half};
                    const IntRect captionRect{cellRect.x+pad,cellRect.y+pad+half,cellRect.width-pad*2,cellRect.height-pad*2-half};
                    alignas(16) uint8_t coloredStyle[0xB0]{};
                    const void* cellStyle = textStyleBuf;
                    if (!textureGrid && skCell.color) {
                        const float color[]{float((skCell.color >> 16) & 255) / 255.f, float((skCell.color >> 8) & 255) / 255.f,
                                            float(skCell.color & 255) / 255.f, 1.f};
                        if (SafeCall_InitTextStyle(g_Native.fnInitTextStyle, coloredStyle, fontIndex, color)) cellStyle = coloredStyle;
                    }
                    if(!textureGrid)DrawCenteredCellText(number,numberRect,cellStyle,font.number);
                    if(!caption.empty()){
                      if(isRenamingThisCell&&caption.size()>256){size_t first=caption.size()-256;if(first<caption.size()&&caption[first]>=0xDC00&&caption[first]<=0xDFFF)++first;caption=caption.substr(first);}
                      bool clipped=false;auto displayed=FitNativePageNote(caption,captionRect,textStyleBuf,font.caption,clipped);
                      skCell.name=caption; // Final renderer owns font metrics and ellipsis; never pass native-pretruncated text.
                      if(!textureGrid)DrawCenteredCellText(displayed,captionRect,cellStyle,font.caption);
                      if(isHovered&&(clipped||isRenamingThisCell)){hoveredGridLabel=rowLabel;hoveredGridRect=cellRect;}
                    }

				}
			}
            if (textureGrid) skinFrame.cells.push_back(std::move(skCell));
		}
        if(!textureGrid&&!skinFrame.holdingItem&&!tabRenameFocused&&!hoveredGridLabel.empty()) {
            DrawPageNoteTooltip(hoveredGridRect, hoveredGridLabel, textStyleBuf, layout.scale * 0.72f);
        }

	}

    if (hasQuery && g_GridPreferences.searchEnabled) {
        DrawMatchedStashItems(bankPanel, activeParentTab, activeSharedPage, matches, clickedItem, skinFrame.selection);
        if (showSearchDropdown && layout.visibleRowCount) skinFrame.selection.dropdown = layout.dropdownBox;
    }

	// Draw Search Results Dropdown (when query is active and search box is focused)
	if (showSearchDropdown && layout.visibleRowCount != 0) {
		paintSearchShape(layout.dropdownBox, searchPanel);

        static std::array<float,kMaxDropdownVisibleRows> hoverAlpha{};
        static uint64_t lastFrame{};
        const float speed=lastFrame && nowTickMs>=lastFrame && nowTickMs-lastFrame<160?
            std::min(1.f,static_cast<float>(nowTickMs-lastFrame)/95.f):1.f;
        lastFrame=nowTickMs;
        for(size_t i=0;i<layout.visibleRowCount;++i){
            const auto rect=layout.dropdownRows[i];
            const auto idx=layout.dropdownMatchIndices[i];
            const bool target=idx<matches.size()&&matches[idx].hasTarget;
            const bool hovered=target&&rect.Contains(cursorPt.x,cursorPt.y);
            hoverAlpha[i]+=(static_cast<float>(hovered)-hoverAlpha[i])*speed;
            const bool picked = target && (searchBoxFocused && keyboardSelection
                ? idx == selectedIndex
                : clickedItem.id && clickedItem.id == matches[idx].itemId);
            if(picked||hoverAlpha[i]>.01f) {
                const float strength=picked?.56f:hoverAlpha[i]*.29f;
                for(int band=0;band<12;++band){
                    const int x0=rect.x+rect.width*band/12;
                    const int x1=rect.x+rect.width*(band+1)/12;
                    paintSearchShape({x0,rect.y,x1-x0,rect.height},{.25f,.36f,.51f,strength*(1.f-band/13.f)});
                }
                if(picked)paintLabel(L"›",{rect.x+1,rect.y,14,rect.height},0xD7E9FF,true);
            }
        }
		if (layout.hasScrollbar) {
			const bool thumbActive = (activeDragMode == ScrollbarDragMode::SearchDropdown) ||
									 HitTestScrollbarRect(layout.scrollbarThumb, layout.scale, cursorPt.x, cursorPt.y);
            paintSearchShape(layout.scrollbarTrack, kColorScrollbarTrack);
            paintSearchShape(layout.scrollbarThumb, thumbActive ? searchInk : searchHover);
		}
	}

    std::wstring displayQuery;
    float inputScale = layout.scale;
    const EditPaintState state{imeComp, imeStart, imeEnd, imeCursor, selStart, selEnd,
                               searchBoxFocused && imeComposing, searchBoxFocused && caretBlinkOn};
    const bool composing = state.hasComposition && !state.composition.empty();
    if (hasQuery || composing) {
        if (searchBoxFocused && !composing) {
            const auto first = std::min<size_t>(selStart, query.size());
            const auto last = std::clamp<size_t>(selEnd, first, query.size());
            if (first < last) {
                DrawNativeEditSelection(query, first, last, layout.searchBox, layout.searchTextRect, inputStyle,
                    layout.scale, inputScale, 6, searchHover, false);
            }
        }
        displayQuery = ComposeEditLabel({}, query, state);
    } else if (!searchBoxFocused || !placeholderCleared || placeholderSelected) {
        displayQuery = placeholder;
        if ((!searchBoxFocused || !placeholderCleared) &&
            StashUi::CurrentLanguage() == StashUi::Language::Japanese) {
            const float expanded = layout.scale * 1.18f;
            uint32_t width = 0, height = 0;
            if (MeasureNativeText(placeholder, layout.searchTextRect, inputStyle, expanded, &width, &height) &&
                width <= static_cast<uint32_t>(layout.searchTextRect.width) &&
                height <= static_cast<uint32_t>(layout.searchTextRect.height)) inputScale = expanded;
        }
        if (searchBoxFocused && placeholderSelected) {
            DrawNativeEditSelection(placeholder, 0, placeholder.size(), layout.searchBox, layout.searchTextRect,
                inputStyle, layout.scale, inputScale, 5, searchHover, false);
        }
    } else if (caretBlinkOn) {
        displayQuery = L"|";
    }

    if (layout.searchTextRect.IsValid() && !displayQuery.empty() &&
        !DrawNativeText(displayQuery, layout.searchTextRect, inputStyle, inputScale)) {
        ClearCurrentLayout(nowTickMs);
        return;
    }

    const auto language = StashUi::CurrentLanguage();
    const auto& strings = StashUi::Text(language);
    const bool ringSockets = StashUi::UsesSocketRing(language);
    // Search labels and hover previews share the published dropdown geometry.
    const MatchEntry* hoveredPreview = nullptr;
    for (size_t i = 0; showSearchDropdown && i < layout.visibleRowCount; ++i) {
        const auto idx = layout.dropdownMatchIndices[i];
        if (idx >= matches.size()) {
            continue;
        }
        const auto& result = matches[idx];
        IntRect label = layout.dropdownTextRects[i];
        const auto header=layout.dropdownHeaders[i];
        if(header.IsValid()){
            const auto group = FormatSearchHeading(result.setName, result.target.isShared, result.target.pageIndex,
                                                   strings);
            paintSearchShape({header.x,header.y+header.height-1,header.width,1},{.54f,.56f,.59f,.32f});
            paintLabel(group, header, result.setName.empty() ? 0xCAC1AE : 0xA6DDA3, false);
        }
        if (layout.dropdownPreviews[i].IsValid()) {
            const IntRect button = layout.dropdownPreviews[i];
            const bool over = button.Contains(cursorPt.x, cursorPt.y);
            paintSearchShape(button, over ? searchHover : searchPanel);
            paintSearchShape(button, searchHover, true);
            paintLabel(strings.preview, button, 0xFFFFFF, true);
            if (over) {
                hoveredPreview = &result;
            }
        }

        if (const auto column = layout.dropdownSockets[i]; column.IsValid()) {
            constexpr uint32_t socketRgb = 0xAEB0B4;
            auto text = SearchSocketLabel(result.sockets, language);
            if (!ringSockets) {
                paintLabel(text, column, socketRgb, true);
            } else {
                const int diameter = StashUi::SocketRingDiameter(column.height);
                const int gap = StashUi::SocketRingGap(column.height);
                const IntRect ring{column.x + column.width - diameter - gap,
                                   column.y + (column.height - diameter) / 2, diameter, diameter};
                const IntRect number{column.x, column.y, ring.x - gap - column.x, column.height};
                if (textureReady) {
                    skinFrame.searchLabels.push_back({number, std::move(text), socketRgb, true, false, ring});
                } else {
                    paintLabel(text, number, socketRgb, true);
                    constexpr Color4f color{174.f/255.f, 176.f/255.f, 180.f/255.f, 1.f};
                    const float radius = diameter * .5f;
                    const float inner = std::max(0.f, radius - std::max(1.f, radius * .22f));
                    for (int y = 0; y < diameter; ++y) {
                        const float dy = y + .5f - radius;
                        const int left = static_cast<int>(std::ceil(radius - std::sqrt(radius * radius - dy * dy) - .5f));
                        const int right = diameter - left;
                        if (std::abs(dy) >= inner) {
                            DrawFilledRect({ring.x + left, ring.y + y, right - left, 1}, color);
                        } else {
                            const int edge = static_cast<int>(std::ceil(radius - std::sqrt(inner * inner - dy * dy) - .5f));
                            if (edge > left) {
                                DrawFilledRect({ring.x + left, ring.y + y, edge - left, 1}, color);
                                DrawFilledRect({ring.x + diameter - edge, ring.y + y, edge - left, 1}, color);
                            }
                        }
                    }
                }
            }
        }
        if (const auto& lines = layout.dropdownOriginalLines[i]) {
            const int base = std::min(layout.searchBox.height, label.height);
            const int extraLines = std::max(1, static_cast<int>(lines->size()) - 1);
            const int pitch = std::max(1, std::min(base * 2 / 3, (label.height - base) / extraLines));
            const int lineHeight = std::clamp(label.height - pitch * (static_cast<int>(lines->size()) - 1), 1, base);
            const int bottom = label.y + label.height;
            uint32_t color = result.itemColor;
            for (const auto& line : *lines) {
                if (label.y >= bottom) break;
                const auto spans = OcStashLookup::ReadColorSpans(line, color);
                paintItemSpans(spans, {label.x, label.y, label.width, std::min(lineHeight, bottom - label.y)},
                               false, false, true);
                label.y += pitch;
            }
            continue;
        }
        if (!result.itemTypeText.empty() && label.IsValid()) {
            const int titleWidth = layout.dropdownTitleWidths[i];
            const int gap = std::max(4, ScaleBorderThickness(9, layout.scale));
            const int typeLeft = titleWidth + gap * 2 + 1;
            if (typeLeft < label.width) {
                const int height = std::max(8, label.height * 2 / 5);
                paintSearchShape({label.x + titleWidth + gap, label.y + (label.height - height) / 2, 1, height},
                               {.68f, .68f, .70f, .85f});
                paintItemText(result.itemTypeText, {label.x + typeLeft, label.y, label.width - typeLeft, label.height},
                              result.itemColor, false, false, false);
                label.width = titleWidth + gap;
            }
        }
        paintItemText(result.displayText, label, result.itemColor, false, false, false);
    }

    if (hoveredPreview && skinFrame.clientWidth > 0 && skinFrame.clientHeight > 0) {
        std::vector<std::vector<OcStashLookup::TooltipSpan>> lines;
        static std::weak_ptr<const MatchList> previewSnapshot;
        static uint32_t previewItem{};
        static uint64_t readAt{};
        static OcStashLookup::PreviewStats nativePreview;
        if (!hoveredPreview->itemPreview &&
            (previewSnapshot.lock() != matchesSnapshot || hoveredPreview->itemId != previewItem || nowTickMs - readAt >= 500)) {
            previewSnapshot = matchesSnapshot;
            previewItem = hoveredPreview->itemId;
            readAt = nowTickMs;
            nativePreview = OcStashLookup::ReadClientPreviewStats(previewItem, hoveredPreview->basicItem);
        }
        const std::wstring_view tooltip = hoveredPreview->itemPreview
            ? std::wstring_view(*hoveredPreview->itemPreview) : std::wstring_view{};
        const auto display = OcStashLookup::PreviewDisplay(hoveredPreview->hoverText, tooltip, nativePreview,
            hoveredPreview->ethereal, strings);
        std::wstring_view text = display;
        uint32_t color = hoveredPreview->itemColor;
        while (!text.empty()) {
            const size_t end = text.find(L'\n');
            lines.push_back(OcStashLookup::ReadColorSpans(text.substr(0, end), color));
            if (end == std::wstring_view::npos) {
                break;
            }
            text.remove_prefix(end + 1);
        }
        const int w = std::min(skinFrame.clientWidth - 16, std::max(layout.dropdownBox.width, 450));
        const auto lineCount = static_cast<int>(lines.size());
        const int lineH = std::min(std::max(16, layout.searchBox.height * 4 / 5),
                                  (skinFrame.clientHeight - 24) / std::max(1, lineCount));
        if (w > 20 && lineH > 0) {
            const int h = lineH * lineCount + 16;
            const int x = std::clamp(layout.dropdownBox.x + layout.dropdownBox.width + 8,
                                     8, skinFrame.clientWidth - w - 8);
            const int y = std::clamp(static_cast<int>(cursorPt.y) + 8, 8, skinFrame.clientHeight - h - 8);
            const IntRect previewBox{x, y, w, h};
            if (textureReady) skinFrame.previewBox = previewBox;
            else DrawFilledRect(previewBox, {.085f, .085f, .085f, 1.f});
            for (int i = 0; i < lineCount; ++i) {
                IntRect line{x + 8, y + 8 + i * lineH, w - 16, lineH};
                const auto& spans = lines[static_cast<size_t>(i)];
                paintItemSpans(spans, line, true, true, g_GridPreferences.searchOriginalNames);
            }
        }
    }

	StashTexture::Publish(std::move(skinFrame));
	UpdateCurrentLayout(layout, true, nowTickMs);
}

void __fastcall Detour_BankPanelDraw(void* panel) {
    const auto bank = reinterpret_cast<uintptr_t>(panel);
    const auto tick = GetTickCount64();
    if (bank && !g_ShuttingDown.load(std::memory_order_acquire)) {
        ProcessPendingTabAndPageSwitch(bank, tick);
        ProcessPendingWheelPageStep(bank, tick);
    }

    const auto nativeDraw = reinterpret_cast<uintptr_t>(g_Native.originalBankPanelDraw);
    if (SafeCall_VoidFromPtr(nativeDraw, panel) && !g_ShuttingDown.load(std::memory_order_acquire)) {
        if (g_GridPreferences.searchEnabled) RefreshMatchesIfNeeded(tick);
        RenderSearchBarAndDropdown(bank);
    }
}

// This detour is on the tooltip painter itself, not the shared rectangle API.
// Its original code still renders the background, text and comparison footer.
constexpr uintptr_t kTooltipPaintRva = 0x8DA7E0;
constexpr uintptr_t kTooltipHdEnabledRva = 0x846210;
constexpr uint8_t kTooltipPaintEntry[]{
    0x40,0x56,0x48,0x81,0xec,0x10,0x01,0x00,0x00,
    0x48,0x8b,0x05,0xd8,0x0a,0x0f,0x02,0x48,0x33,0xc4
};
constexpr uint8_t kTooltipHdEnabledEntry[]{
    0x48,0x8b,0x05,0x59,0x9f,0xbf,0x02,0x48,0x85,0xc0,0x74,0x08,
    0x0f,0xb6,0x80,0xb9,0x00,0x00,0x00,0xc3
};
constexpr uint8_t kTooltipHdBranch[]{
    0xe8,0xbd,0xb9,0xf6,0xff,0x84,0xc0,0x0f,0x84,0xed,0x01,0,0,
    0x48,0x83,0x7e,0x08,0x00,0x0f,0x86,0xe2,0x01,0,0
};
constexpr uint8_t kTooltipMainRect[]{
    0x44,0x8b,0x4e,0x6c,0x44,0x8b,0x46,0x68,0x8b,0x56,0x64,0x44,
    0x03,0xca,0x8b,0x4e,0x60,0x44,0x03,0xc1
};
constexpr uint8_t kTooltipFooterRect[]{
    0x44,0x8b,0x4e,0x7c,0x48,0x8d,0x4c,0x24,0x50,0x0f,0x10,0x4d,0x10,
    0x44,0x8b,0x46,0x78,0x8b,0x56,0x74,0x44,0x03,0xca
};
using TooltipPaintFn = void(__fastcall*)(uintptr_t);
using TooltipHdEnabledFn = bool(__fastcall*)();
TooltipPaintFn g_OriginalTooltipPaint{};
TooltipHdEnabledFn g_TooltipHdEnabled{};

auto TooltipBytesMatch(uintptr_t address, const uint8_t* bytes, size_t size) noexcept -> bool {
    __try { return std::memcmp(reinterpret_cast<const void*>(address), bytes, size) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

auto ReadPaintedTooltipRects(uintptr_t tooltip, IntRect& main, IntRect& footer) noexcept -> bool {
    __try {
        if (!tooltip || !g_TooltipHdEnabled || !g_TooltipHdEnabled() ||
            !*reinterpret_cast<const uint64_t*>(tooltip + 0x08)) return false;
        std::memcpy(&main, reinterpret_cast<const void*>(tooltip + 0x60), sizeof(main));
        if (!*reinterpret_cast<const int32_t*>(tooltip + 0x154) &&
            *reinterpret_cast<const uint64_t*>(tooltip + 0x30)) {
            std::memcpy(&footer, reinterpret_cast<const void*>(tooltip + 0x70), sizeof(footer));
        }
        return main.IsValid();
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SearchDropdownCoversPointer() {
    const auto now = GetTickCount64();
    IntRect dropdown{};
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!g_CurrentLayout.valid || !g_CurrentLayout.visibleRowCount || !g_LastRenderTickMs ||
            now < g_LastRenderTickMs || now - g_LastRenderTickMs >= kLayoutActiveTimeoutMs ||
            !OcStashLookup::ShowResults(g_IsFocused && !g_IsRenamingTab, !g_QueryText.empty(),
                                       g_SearchResultsPinned)) return false;
        dropdown = g_CurrentLayout.dropdownBox;
    }
    const HWND game = FindGameWindow();
    POINT cursor{};
    return game && GetCursorPos(&cursor) && ScreenToClient(game, &cursor) &&
           dropdown.Contains(cursor.x, cursor.y);
}

void __fastcall Detour_TooltipPaint(uintptr_t tooltip) {
    if (!g_ShuttingDown.load(std::memory_order_acquire) && SearchDropdownCoversPointer()) return;
    IntRect main{}, footer{};
    const bool capture = !g_ShuttingDown.load(std::memory_order_acquire) && StashTexture::Ready() &&
                         ReadPaintedTooltipRects(tooltip, main, footer);
    g_OriginalTooltipPaint(tooltip);
    if (capture) StashTexture::RecordNativeTooltip(main, footer);
}

void TryInstallTooltipLayer(const D2RL::PluginContext* ctx) {
    const auto base = ctx->exeBase;
    if (TooltipBytesMatch(base + kTooltipPaintRva, kTooltipPaintEntry, sizeof(kTooltipPaintEntry)) &&
        TooltipBytesMatch(base + kTooltipHdEnabledRva, kTooltipHdEnabledEntry, sizeof(kTooltipHdEnabledEntry)) &&
        TooltipBytesMatch(base + 0x8DA84E, kTooltipHdBranch, sizeof(kTooltipHdBranch)) &&
        TooltipBytesMatch(base + 0x8DA9D2, kTooltipMainRect, sizeof(kTooltipMainRect)) &&
        TooltipBytesMatch(base + 0x8DA92C, kTooltipFooterRect, sizeof(kTooltipFooterRect))) {
        g_TooltipHdEnabled = reinterpret_cast<TooltipHdEnabledFn>(base + kTooltipHdEnabledRva);
        if (ctx->InstallInlineHook(kTooltipPaintRva, kTooltipPaintEntry, sizeof(kTooltipPaintEntry),
                                   &Detour_TooltipPaint, &g_OriginalTooltipPaint)) {
            ctx->LogInfo("Stash grid: native HD tooltip paint hook installed.");
            return;
        }
    }
    ctx->LogWarn("Stash grid: native tooltip layering unavailable; keeping the grid visible.");
}

bool InitializePlugin(const D2RL::PluginContext* context) {
    if (!D2RL::HasContext(context)) return false;
    g_PluginCtx = context;
    ResetSearchState();
    g_LoggedFirstStashFrame.store(false, std::memory_order_release);
    g_ShuttingDown.store(false, std::memory_order_release);
    g_Native.originalBankPanelDraw = nullptr;
    LoadPersistedConfig(context);

    if (!ResolveNativePointers(context->exeBase, GetModuleHandleW(L"D2RCore.dll"))) {
        context->LogError("Stash grid: native compatibility verification failed.");
        context->LogError(NativeCompatibilityFailureReason());
        ClearResolvedPointers();
        return false;
    }
    if (!InitializeDirectPaging()) {
        context->LogError(DirectPagingReason());
        ClearResolvedPointers();
        return false;
    }
    context->LogInfo(DirectPagingReason());
    const bool legacyDescription = g_Native.fnBuildItemFullDescription == context->exeBase + 0x3E2B560;
    context->LogInfo(legacyDescription ? "Stash grid: verified legacy-1.10.8 description bridge."
                                       : "Stash grid: verified current description bridge.");
    char capabilities[160];
    std::snprintf(capabilities, sizeof(capabilities),
                  "Stash preview capability: SDK tooltip=%d client stats=%d socketable stats=%d",
        OcStashLookup::FindTooltipReader(context) != nullptr, g_Native.fnBuildItemStatsString != 0,
        g_Native.fnBuildSocketableStatsString != 0);
    context->LogInfo(capabilities);

    if (StartInputWorkerThread()) {
        if (context->InstallInlineHook(Rva::BankPanelDraw, kBytes_BankPanelDraw_23AA60,
                sizeof(kBytes_BankPanelDraw_23AA60), &Detour_BankPanelDraw, &g_Native.originalBankPanelDraw)) {
            TryInstallTooltipLayer(context);
            EnsureLocalizedTabLabels();
            StashTexture::Start(context, g_GridPreferences.note, g_GridPreferences.searchExtraSymbols);
            MaterialDeposit::Start(context, g_GridPreferences);
            context->LogInfo("OC Stash Page Grid initialized and BankPanel::Draw hook installed.");
            if (!g_GridPreferences.searchEnabled)
                context->LogInfo("Stash grid: search disabled by config; enabled page grids remain expanded.");
            return true;
        }
        context->LogError("OC Stash Page Grid: failed to install BankPanel::Draw inline hook.");
        StopInputWorkerThread();
    } else {
        context->LogError("OC Stash Page Grid: input worker thread failed to initialize.");
    }
    ResetSearchState();
    ClearResolvedPointers();
    return false;
}

// Static PluginInfo descriptor
const D2RL::PluginInfo kPluginInfo = {
	.infoSize    = D2RL::PluginInfoSize,
	.apiVersion  = D2RL_PLUGIN_API_VERSION,
	.id          = "stash-page-grid",
	.name        = "OC Stash Page Grid",
	.version     = "0.5.39",
	.author      = "Unique OC",
	.description = StashUi::translations[0].description,
	.flags       = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
	.reserved    = { 0, 0, 0, 0 },
};

} // namespace
} // namespace StashSearch

extern "C" __declspec(dllexport) auto __cdecl D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
    static const auto descriptors = [] {
        std::array<D2RL::PluginInfo, StashUi::translations.size()> variants{};
        for (size_t i = 0; i < variants.size(); ++i) {
            variants[i] = StashSearch::kPluginInfo;
            variants[i].description = StashUi::translations[i].description;
        }
        return variants;
    }();
    return &descriptors[static_cast<size_t>(StashUi::CurrentLanguage())];
}

extern "C" __declspec(dllexport) auto __cdecl D2RLoaderLoadPlugin(const D2RL::PluginContext* ctx) noexcept -> bool {
	return StashSearch::InitializePlugin(ctx);
}

extern "C" __declspec(dllexport) void __cdecl D2RLoaderUnloadPlugin() noexcept {
	if (StashSearch::g_PluginCtx != nullptr) {
		StashSearch::g_PluginCtx->LogInfo("OC Stash Page Grid unloading.");
	}
	StashSearch::g_ShuttingDown.store(true, std::memory_order_release);
	StashSearch::StopInputWorkerThread();
    MaterialDeposit::Stop();
    StashTexture::Stop();
	StashSearch::ResetSearchState();
	StashSearch::ClearResolvedPointers();
	StashSearch::g_PluginCtx = nullptr;
}

