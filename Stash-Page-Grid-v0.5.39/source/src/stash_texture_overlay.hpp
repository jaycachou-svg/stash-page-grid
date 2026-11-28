#pragma once
#include "stash_search.h"
#include <D2RLPlugin/api.h>
namespace StashTexture {
struct Input {std::wstring text,composition,placeholder;uint32_t start{},end{},compStart{},compEnd{},compCursor{};bool focused{},composing{},blink{},placeholderSelected{},placeholderCleared{};};
struct Cell {StashSearch::IntRect rect{};std::wstring number,name;Input edit{};bool active{},hovered{},editing{},match{};uint32_t color{};}; // color: 0xRRGGBB, 0 = default parchment
// Page-colour palette floating next to the cell being renamed.
struct ColorPicker {bool visible{};StashSearch::TabColorPanel geometry{};int hoverIndex{-1};uint32_t current{};};
struct SearchLabel { StashSearch::IntRect rect{}; std::wstring text; uint32_t color{0xFFFFFF}; bool centered{}; bool itemIcon{}; StashSearch::IntRect socketRing{}; };
struct SelectionEffect {
    StashSearch::IntRect item{}, grid{}, dropdown{};
    uint64_t elapsed{};
    int cycleMs{};
    StashSearch::SearchSelectionSkin skin{};
};
struct SearchShape {
    StashSearch::IntRect rect;
    StashSearch::Color4f color;
    bool border{};
};
struct Frame {StashSearch::SearchBarLayout layout{};std::vector<Cell> cells;Input search{};uint64_t tick{};int clientWidth{},clientHeight{};bool buttonHovered{};int skin{};bool holdingItem{};StashSearch::IntRect cursorItemArea{};ColorPicker colorPicker{};std::vector<SearchLabel> searchLabels;SelectionEffect selection;
    std::vector<SearchShape> searchShapes;
    StashSearch::IntRect previewBox{};
    std::vector<SearchLabel> previewLabels;
};
#ifdef STASH_TEXTURE_STUB_TEST
inline void Start(const D2RL::PluginContext*,const StashSearch::NoteOptions& = {}, std::wstring_view = {}){} inline void Poll(){} inline void Stop(){} inline bool Ready(){return false;} inline bool CanDrawSearchIcon(wchar_t) noexcept {return false;} inline bool HasSearchGlyph(wchar_t) noexcept {return false;} inline int MeasureSearchLabel(std::wstring_view,int) noexcept {return 0;} inline void Publish(Frame&&){} inline void RecordNativeTooltip(StashSearch::IntRect, StashSearch::IntRect) noexcept {} inline void Invalidate() noexcept {} inline bool FrameVisible() noexcept {return true;}
#else
void Start(const D2RL::PluginContext*,const StashSearch::NoteOptions& = {}, std::wstring_view = {}) noexcept;
void Poll() noexcept;
void Stop() noexcept;
bool Ready() noexcept;
bool CanDrawSearchIcon(wchar_t glyph) noexcept;
bool HasSearchGlyph(wchar_t glyph) noexcept;
int MeasureSearchLabel(std::wstring_view text, int rowHeight) noexcept;
void Publish(Frame&&);
void RecordNativeTooltip(StashSearch::IntRect main, StashSearch::IntRect footer) noexcept;
void Invalidate() noexcept;
bool FrameVisible() noexcept;
#ifdef STASH_TEXTURE_TEST
void TestCreate(void* context);
void TestRender(void* context);
void TestSetNotes(const StashSearch::NoteOptions& note);
void TestSetSearchIconFile(const wchar_t* path);
int TestNoteFace(std::wstring_view text, int* atlasSize);
bool TestAtlasRect(int* x,int* y);
bool TestMaterialValid();
bool TestAtlasPacked();
#endif
#endif
}
