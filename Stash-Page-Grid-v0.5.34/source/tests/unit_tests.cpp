#include "oc_stash_lookup.hpp"
#include <cstring>
#include "native.h"
#include "stash_search.h"
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

void Check(bool condition, const char* message) {
	if (!condition) {
		std::fprintf(stderr, "FAIL: %s\n", message);
		std::exit(1);
	}
}

void TestRunewordDisplayNames() {
    using OcStashLookup::ReadRunewordDisplayNames;
    using StashUi::Language;
    // The live NewWang tooltip renderer receives the lines bottom to top.
    const auto reverseInsight = L"\uE07E0双手伤害：\uE07E3201 - 423 点\n"
        L"\uE07E4'拉尔Ral\uE07E2(#8)\uE07E4特尔Tir\uE07E2(#3)\uE07E4塔尔Tal\uE07E2(#7)\uE07E4索尔Sol\uE07E2(#12)\uE07E4'\n"
        L"\uE07E5ㅾ² 阔头枪\n\uE07E4Insight\n灵光\n"
        L"\uE07EU[MAX:17冥想/260ED/250AR/6CS]\n\uE07E5续航神器，好的底材加6CS输出很高\uE07E4 (85)";
    const auto shortTitle = L"\uE07E5ㅾ² 阔头枪\n\uE07E4Insight\n灵光";
    Check(ReadRunewordDisplayNames(shortTitle, L"阔头枪", 4, Language::SimplifiedChinese, L"Insight").primary == L"灵光",
          "Known native alias corroborates a shortened runeword name block");
    Check(ReadRunewordDisplayNames(shortTitle, L"阔头枪", 4, Language::SimplifiedChinese, L"Spirit").primary.empty(),
          "An unrelated native alias cannot establish a shortened runeword name block");
    // Captured from the actual search source, rather than the tooltip renderer.
    const auto nativeInsight = L"ㅾ² 阔头枪\n\uE07E4Insight\n灵光\n"
        L"\uE07EU[MAX:17冥想/260ED/250AR/6CS]\n\uE07E5续航神器，好的底材加6CS输出很高\uE07E4 (85)";
    const auto selected = ReadRunewordDisplayNames(nativeInsight, L"ㅾ² 阔头枪", 4,
                                                   Language::SimplifiedChinese, L"Insight");
    Check(selected.primary == L"灵光" && selected.alternate == L"Insight",
          "Live Insight search name includes annotations but no rune sequence");
    const auto nativePledge = L"ㅶ¹ 鸢盾\n\uE07E4Ancients' Pledge\n先祖之契\n"
        L"\uE07E5开荒常用抗性盾，A5任务给符文\uE07E4 (78)";
    Check(ReadRunewordDisplayNames(nativePledge, L"鸢盾", 3, Language::SimplifiedChinese,
           L"Ancients' Pledge").primary == L"先祖之契",
          "Scored advice also terminates a short name block");
    const auto noChineseName = L"ㅾ² 阔头枪\n\uE07E4Insight\n\uE07EU[MAX:17]\n续航神器";
    Check(ReadRunewordDisplayNames(noChineseName, L"阔头枪", 4, Language::SimplifiedChinese,
           L"Insight").primary.empty(), "Short block cannot promote advice into the second name");
    const auto liveChinese = ReadRunewordDisplayNames(reverseInsight, L"阔头枪", 4, Language::SimplifiedChinese);
    Check(liveChinese.primary == L"灵光" && liveChinese.alternate == L"Insight",
          "Live NewWang bottom-up Insight tooltip keeps the Chinese display title");
    const auto reversePledge = L"\uE07E0防御：\uE07E334\n"
        L"\uE07E4'拉尔Ral\uE07E2(#8)\uE07E4欧特Ort\uE07E2(#9)\uE07E4塔尔Tal\uE07E2(#7)\uE07E4'\n"
        L"\uE07E5ㅶ¹ 鸢盾\n\uE07E4Ancients' Pledge\n先祖之契\n\uE07E5开荒常用抗性盾，A5任务给符文\uE07E4 (78)";
    const auto livePledge = ReadRunewordDisplayNames(reversePledge, L"鸢盾", 3, Language::SimplifiedChinese);
    Check(livePledge.primary == L"先祖之契" && livePledge.alternate == L"Ancients' Pledge",
          "Live bottom-up names also work without a MAX line");
    const struct Example {
        std::wstring_view chinese, english, base, runes;
    } examples[] = {
        {L"灵光", L"Insight", L"阔头枪", L"拉尔Ral(#8)特尔Tir(#3)塔尔Tal(#7)索尔Sol(#12)"},
        {L"先祖之契", L"Ancients' Pledge", L"鸢盾", L"拉尔Ral(#8)欧特Ort(#9)塔尔Tal(#7)"},
        {L"精神", L"Spirit", L"君主盾", L"塔尔Tal(#7)书尔Thul(#10)欧特Ort(#9)安姆Amn(#11)"},
        {L"治愈", L"Cure", L"王冠", L"夏Shael(#13)埃欧Io(#16)塔尔Tal(#7)"},
        {L"风暴回响", L"Storm Echo", L"新王试炼盾", L"艾尔El(#1)艾德Eld(#2)"}
    };
    for (const auto& example : examples) {
        const auto count = static_cast<uint32_t>(std::count(example.runes.begin(), example.runes.end(), L'#'));
        auto tooltip = std::wstring(L"\uE07E5开荒常用抗性盾 (78)\n\uE07EU[MAX:100DEF]\n");
        tooltip.append(example.chinese).append(L"\n").append(example.english).append(L"\n\uE07E5\uE101¹ ");
        tooltip.append(example.base).append(L"★★\n'").append(example.runes).append(L"'\n防御：34");
        const auto chinese = ReadRunewordDisplayNames(tooltip, example.base, count, Language::SimplifiedChinese);
        const auto english = ReadRunewordDisplayNames(tooltip, example.base, count, Language::English);
        Check(chinese.primary == example.chinese && chinese.alternate == example.english,
              "Localized runeword name wins over its Latin alias");
        Check(english.primary == example.english && english.alternate == example.chinese,
              "English client uses the Latin alias");
    }
    Check(ReadRunewordDisplayNames(L"\uE07E5续航神器\n\uE07E4Insight\n阔头枪\n'Ral(#8)Tir(#3)'",
           L"阔头枪", 2, Language::SimplifiedChinese).primary == L"Insight",
          "Chinese advice does not become the localized alias");
    Check(ReadRunewordDisplayNames(L"[MAX:100]\n灵光\nInsight\n阔头枪\n'Ral(#8)Tir(#3)'",
           L"阔头枪", 3, Language::SimplifiedChinese).primary.empty(), "Unconfirmed rune count retains existing title");
    Check(ReadRunewordDisplayNames(L"续航神器\nInsight\n阔头枪\n'Ral(#8)Tir(#3)'",
           L"阔头枪", 2, Language::SimplifiedChinese).primary.empty(),
          "Ambiguous unformatted text does not displace the known name");
    Check(ReadRunewordDisplayNames(L"\uE07E4Spirit\n君主盾\n'TalThulOrtAmn'",
           L"君主盾", 4, Language::English).primary == L"Spirit", "Stock single-name runeword remains readable");
}

void TestSearchTargetPageVisibility() {
    StashSearch::SearchBarLayout grid{};
    grid.valid = grid.pagePickerOpen = true;
    grid.pagePickerBox = {10, 20, 150, 520};
    grid.pageCellCount = 39;
    const auto showSharedRows = [&](size_t scrollRow) {
        for (size_t i = 0; i < grid.pageCellCount; ++i) {
            grid.pageCellIndices[i] = StashGrid::PageAt(i / 3, i % 3, scrollRow);
            grid.pageCellIsShared[i] = true;
            grid.pageCellRects[i] = {10 + static_cast<int>(i % 3) * 50,
                                    20 + static_cast<int>(i / 3) * 40, 50, 40};
        }
    };

    const size_t initialScroll = 3;
    showSharedRows(initialScroll);
    Check(grid.IsSharedPageCellFullyVisible(38 - 1), "page 38 is already fully visible");
    Check(grid.IsSharedPageCellFullyVisible(48 - 1), "cell flush with viewport edges is fully visible");
    Check(!grid.IsSharedPageCellFullyVisible(62 - 1), "page 62 is outside the starting viewport");

    const auto centeredScroll = StashGrid::CenterScroll(62 - 1, 69, 13, 3);
    Check(centeredScroll == 14, "page 62 is centered by row");
    showSharedRows(centeredScroll);
    Check(grid.IsSharedPageCellFullyVisible(62 - 1), "page 62 visible after centering");
    Check(grid.IsSharedPageCellFullyVisible(65 - 1), "page 65 already visible after centering on 62");
    --grid.pagePickerBox.width;
    Check(!grid.IsSharedPageCellFullyVisible(69 - 1), "cell clipped horizontally is outside the viewport");
    --grid.pagePickerBox.height;
    Check(!grid.IsSharedPageCellFullyVisible(79 - 1), "cell clipped vertically is outside the viewport");

    grid.pagePickerSplit = true;
    grid.pagePickerLeftPages = 78;
    grid.pagePickerRightTotalRows = 1;
    grid.pagePickerRightBox = {300, 20, 50, 40};
    grid.pageCellCount = 1;
    grid.pageCellIndices[0] = 79 - 1;
    grid.pageCellIsShared[0] = true;
    grid.pageCellRects[0] = grid.pagePickerRightBox;
    Check(grid.IsSharedPageCellFullyVisible(79 - 1), "right rail uses its own viewport");
    grid.pageCellIsShared[0] = false;
    Check(!grid.IsSharedPageCellFullyVisible(79 - 1), "parent tab is never a shared search target");
    grid.pageCellIsShared[0] = true;
    grid.pagePickerOpen = false;
    Check(!grid.IsSharedPageCellFullyVisible(79 - 1), "collapsed grid has no visible cells");
}

void TestTooltipNormalization() {
    const struct {
        std::wstring_view source;
        std::wstring_view readable;
    } cases[] = {
        {L"\u00ffc4Shako\u00ffc0\r\n  +2 To All Skills *sock", L"Shako +2 To All Skills"},
        {L"\u00c3\u00bfc2  Enigma  \n +1 To Teleport ", L"Enigma +1 To Teleport"},
        {L"  A\t\r\nB ", L"A B"},
        {L" \t *ignore", L""},
    };
    for (const auto& example : cases) {
        Check(StashSearch::NormalizeWideTooltipLine(example.source) == example.readable,
              "wide tooltip display preserves plain content and drops markers");
    }
}

void TestSlashPageCommands() {
    using StashSearch::SlashCommandState;
    const struct {
        std::wstring_view query;
        SlashCommandState state;
        uint64_t page;
        std::wstring_view prompt;
    } cases[] = {
        {L"cloak", SlashCommandState::None, 0, L""},
        {L"  /  ", SlashCommandState::MissingNumber, 0, L"Enter shared page number"},
        {L"/0", SlashCommandState::InvalidNumber, 0, L"Invalid page number"},
        {L"/12a", SlashCommandState::InvalidNumber, 0, L"Invalid page number"},
        {L" /14 ", SlashCommandState::ValidPage, 14, L"Press Enter to jump to shared page 14"},
        {L"/18446744073709551615", SlashCommandState::ValidPage, UINT64_MAX,
            L"Press Enter to jump to shared page 18446744073709551615"},
        {L"/18446744073709551616", SlashCommandState::InvalidNumber, 0, L"Invalid page number"}
    };
    for (const auto& example : cases) {
        const auto command = StashSearch::ParseSlashPageCommand(example.query);
        Check(command.state == example.state && command.pageNumber == example.page &&
              StashSearch::FormatSlashPagePrompt(command) == example.prompt,
              "slash page request classification, bounds and prompt");
    }
}

void TestDropdownScrollMath() {
    const struct {
        size_t matches, rows, requested, prior, selected, first;
    } cases[] = {
        {10, 4, 5, 0, 5, 2}, {10, 4, 1, 2, 1, 1}, {10, 4, 99, 1, 9, 6},
        {0, 4, 3, 6, 0, 0}, {10, 0, 9, 0, 9, 2}, {4, 2, 2, 100, 2, 2}
    };
    for (const auto& example : cases) {
        size_t selected = 0;
        size_t first = example.prior;
        StashSearch::AdjustDropdownSelectionAndScroll(example.matches, example.rows, example.requested,
                                                       selected, first);
        Check(selected == example.selected && first == example.first,
              "only scroll as far as needed to reveal the selected row");
    }
}

void TestScaleHelpers() {
    using namespace StashSearch;
    int result = 0;
    Check(ScalePositiveDimension(280, 1.5f, &result) && result == 420,
          "scaled width uses nearest-pixel rounding");
    Check(!ScalePositiveDimension(0, 1.f, &result) &&
          !ScalePositiveDimension(3, 0.1f, &result),
          "subpixel and zero dimensions are rejected");
    for (auto scale : {0.2f, 1.f}) {
        Check(ScaleBorderThickness(2, scale) == (scale < 1.f ? 1 : 2),
              "border width retains at least one pixel");
    }
    Check(Rva::GetLocalizedStringByKey == 0x05F4B90 && Rva::DrawFilledRect == 0x0657B90 &&
          Rva::BuildItemStatsString == 0x02DA0E0 && Rva::BuildSocketableStatsString == 0x02DA310,
          "native layout and item bridge RVAs");
}

uintptr_t __fastcall FixtureAddress(uint32_t table, uint32_t index) {
    return (static_cast<uintptr_t>(table) << 32) | index;
}

uint64_t __fastcall FixtureLabelSize(const char*, const void*, float, const StashSearch::IntRect*) {
    return (uint64_t{19} << 32) | 41;
}

void TestGuardedNativeCalls() {
    using namespace StashSearch;
    uint32_t scalar = 19, observed = 0;
    Check(SafeReadU32(&scalar, &observed) && observed == 19 &&
          SafeWriteU32(&scalar, 31) && scalar == 31,
          "guarded scalar transfer roundtrip");
    Check(!SafeReadU32(reinterpret_cast<const uint32_t*>(1), &observed) &&
          !SafeWriteU32(nullptr, 31),
          "unmapped and missing addresses fail without unwinding the caller");
    char buffer[4]{};
    size_t length = 0;
    Check(SafeCopyCStringBounded("orb", buffer, sizeof(buffer), &length) &&
          length == 3 && std::strcmp(buffer, "orb") == 0 &&
          !SafeCopyCStringBounded("wand", buffer, sizeof(buffer), &length) && length == 0,
          "bounded strings require a terminator and report the copied byte count");
    uintptr_t target = 0;
    Check(!SafeCall_PtrFromU32U32(0, 7, 17, &target) &&
          SafeCall_PtrFromU32U32(reinterpret_cast<uintptr_t>(&FixtureAddress), 7, 17, &target) &&
          target == (uintptr_t{7} << 32 | 17),
          "typed native bridge preserves both arguments and the full return value");
    const IntRect bounds{0, 0, 80, 40};
    uint32_t width = 0, height = 0;
    int style = 1;
    Check(SafeCall_MeasureStyledText(reinterpret_cast<uintptr_t>(&FixtureLabelSize), "orb", &style,
                                    1.f, &bounds, &width, &height) && width == 41 && height == 19 &&
          !SafeCall_MeasureStyledText(reinterpret_cast<uintptr_t>(&FixtureLabelSize), "orb", &style,
                                      0.f, &bounds, &width, &height),
          "native measurement decodes the packed dimensions and rejects invalid scales");
}

void TestConfigPersistence() {
	Check(!StashSearch::ParseTabFlyoutExpandedConfig("", false), "empty config defaults to false");
	Check(StashSearch::ParseTabFlyoutExpandedConfig("", true), "empty config honors caller default");

	const std::string createdTrue = StashSearch::UpdateTabFlyoutExpandedConfig("", true);
	Check(StashSearch::ParseTabFlyoutExpandedConfig(createdTrue, false), "created config parses as true");

	const std::string updatedFalse = StashSearch::UpdateTabFlyoutExpandedConfig(createdTrue, false);
	Check(!StashSearch::ParseTabFlyoutExpandedConfig(updatedFalse, true), "updated config parses as false");

	const std::string customDoc =
		"# Custom comment\r\n"
		"[stash_search]\r\n"
		"tab_flyout_expanded = false # inline comment\r\n";
	const std::string updatedCustom = StashSearch::UpdateTabFlyoutExpandedConfig(customDoc, true);
	Check(StashSearch::ParseTabFlyoutExpandedConfig(updatedCustom, false), "updated custom doc parses as true");
	Check(updatedCustom.find("# inline comment") != std::string::npos, "inline comment preserved");

	StashSearch::StashSearchConfig cfg{};
	cfg.tabFlyoutExpanded = true;
	cfg.personalTabName   = L"  Main Gear  ";
	cfg.sharedTabNames    = {
		{ 4, L"Runeword Bases" },
		{ 0, L"Uniques & Sets" },
	};
	const std::string serialized = StashSearch::SerializeStashSearchConfig(updatedCustom, cfg);
	const StashSearch::StashSearchConfig parsed = StashSearch::ParseStashSearchConfig(serialized, false);
	Check(parsed.tabFlyoutExpanded, "tabFlyoutExpanded preserved with custom tab names");
	Check(parsed.personalTabName == L"Main Gear", "personalTabName trimmed and roundtripped");
	Check(parsed.sharedTabNames.size() == 2, "two shared tab names roundtripped");
	Check(parsed.sharedTabNames[0].first == 0 && parsed.sharedTabNames[0].second == L"Uniques & Sets", "tab_1 roundtripped and sorted");
	Check(parsed.sharedTabNames[1].first == 4 && parsed.sharedTabNames[1].second == L"Runeword Bases", "tab_5 roundtripped and sorted");

	// Clearing a tab name removes it cleanly on re-serialization
	StashSearch::StashSearchConfig clearedCfg = parsed;
	clearedCfg.personalTabName.clear();
	clearedCfg.sharedTabNames.erase(clearedCfg.sharedTabNames.begin());
	const std::string reserialized = StashSearch::SerializeStashSearchConfig(serialized, clearedCfg);
	const StashSearch::StashSearchConfig reparsed = StashSearch::ParseStashSearchConfig(reserialized, false);
	Check(reparsed.personalTabName.empty(), "cleared personalTabName removed from TOML");
	Check(reparsed.sharedTabNames.size() == 1 && reparsed.sharedTabNames[0].first == 4, "cleared tab_1 removed while tab_5 preserved");

	// Page colours: round-trip, survive name clearing, and may exist without a name
	StashSearch::StashSearchConfig colorCfg = parsed;
	colorCfg.personalTabColor               = 0xFF5A5A;
	colorCfg.sharedTabColors                = { { 0, 0x4CD964 }, { 6, 0x9B7BFF } }; // tab_1 has a name, tab_7 does not
	const std::string                    colorSerialized = StashSearch::SerializeStashSearchConfig(serialized, colorCfg);
	const StashSearch::StashSearchConfig colorParsed     = StashSearch::ParseStashSearchConfig(colorSerialized, false);
	Check(colorParsed.personalTabColor == 0xFF5A5A, "tab_personal_color roundtripped");
	Check(colorParsed.sharedTabColors.size() == 2, "two shared tab colours roundtripped");
	Check(
		colorParsed.sharedTabColors[0].first == 0 && colorParsed.sharedTabColors[0].second == 0x4CD964,
		"tab_1_color roundtripped alongside its name");
	Check(
		colorParsed.sharedTabColors[1].first == 6 && colorParsed.sharedTabColors[1].second == 0x9B7BFF,
		"tab_7_color roundtripped without a custom name");
	Check(colorSerialized.find("tab_1_color = \"#4CD964\"") != std::string::npos, "colour serialized as #RRGGBB");
	Check(colorParsed.sharedTabNames.size() == 2, "names preserved while colours added");

	// Clearing colours removes the lines instead of writing 000000
	StashSearch::StashSearchConfig noColorCfg = colorParsed;
	noColorCfg.personalTabColor               = 0;
	noColorCfg.sharedTabColors.clear();
	const std::string noColorSerialized = StashSearch::SerializeStashSearchConfig(colorSerialized, noColorCfg);
	Check(noColorSerialized.find("_color =") == std::string::npos && noColorSerialized.find("[stash_colors]") != std::string::npos, "cleared colours removed from TOML");
	Check(
		StashSearch::ParseStashSearchConfig(noColorSerialized, false).sharedTabNames.size() == 2,
		"names survive colour clearing");

	// Hand-edited forms are accepted: bare hex and single quotes
	const std::string placed =
		"[stash-page-grid]\r\n"
		"tab_flyout_expanded = true\r\n"
		"grid_skin = \"classic\"\r\n"
		"[stash_notes] # metadata\r\n"
		"  tab_1 = 'Keep spelling' # keep this line\r\n"
		"\r\n"
		"[stash_colors]\r\n"
		"tab_1_color = '#ab3456'  # colour note\r\n"
		"[other]\r\n"
		"enabled = true\r\n";
	auto placedCfg = StashSearch::ParseStashSearchConfig(placed, false);
	placedCfg.sharedTabColors = {{0, 0xFFCA90}};
	const auto changedColor = StashSearch::SerializeStashSearchConfig(placed, placedCfg);
	auto expected = placed;
	expected.replace(expected.find("'#ab3456'"), 9, "\"#FFCA90\"");
	Check(changedColor == expected, "editing a colour keeps name, line positions, comments and CRLF");
	placedCfg.sharedTabColors.clear();
	Check(StashSearch::SerializeStashSearchConfig(placed, placedCfg).find("# colour note\r\n") != std::string::npos,
		"clearing a colour preserves its comment");
	const std::string mixed =
		"\xef\xbb\xbf# extra comment before all settings\r\n"
		"tab_flyout_expanded = true\r\n"
		"grid_skin = \"darkred-ultra\"\r\n"
		"tab_010 = \"Legacy ten\" # legacy annotation\r\n"
		"tab_49_color = \"#C9B57B\" # migrated color\r\n"
		"tab_2 = \"Two\" # migrated note\r\n"
		"[stash_notes] # section annotation\r\n"
		"tab_10 = \"Ten\" # grouped annotation\r\n"
		"# independent note comment\r\n"
		"tab_40 = \"Forty\"\r\n"
		"[other]\r\n"
		"enabled = true\r\n"
		"tab_10 = \"Late legacy ten\"\r\n";
	auto migratedCfg = StashSearch::ParseStashSearchConfig(mixed, false);
	Check(migratedCfg.sharedTabNames[1].second == L"Ten", "grouped value takes precedence over legacy");
	migratedCfg.sharedTabNames.emplace_back(8, L"Nine");
	const auto groupedDoc = StashSearch::SerializeStashSearchConfig(mixed, migratedCfg);
	const auto notes = groupedDoc.find("[stash_notes]");
	const auto lastNote = groupedDoc.find("tab_40 =");
	const auto colors = groupedDoc.find("[stash_colors]");
	Check(notes < groupedDoc.find("tab_2 =") && groupedDoc.find("tab_2 =") < groupedDoc.find("tab_9 =") &&
		groupedDoc.find("tab_9 =") < groupedDoc.find("tab_10 =") && groupedDoc.find("tab_10 =") < lastNote &&
		lastNote < groupedDoc.find("[other]") && groupedDoc.find("[other]") < colors &&
		colors < groupedDoc.find("tab_49_color ="), "metadata sorts numerically in its own table");
	for (const std::string_view token : {"\xef\xbb\xbf# extra comment", "# independent note comment",
		"# grouped annotation", "# legacy annotation", "# migrated note", "# migrated color",
		"[other]\r\nenabled = true\r\n", "grid_skin = \"darkred-ultra\"\r\n"}) {
		Check(groupedDoc.find(token) != std::string::npos, "migration retains settings, BOM and comments");
	}
	const auto groupedCfg = StashSearch::ParseStashSearchConfig(groupedDoc, false);
	Check(groupedCfg.sharedTabNames.size() == 4 && groupedCfg.sharedTabColors.size() == 1,
		"legacy, grouped and newly added values survive migration");
	Check(StashSearch::SerializeStashSearchConfig(groupedDoc, groupedCfg) == groupedDoc,
		"grouped config save is idempotent");
	const auto bareHex = StashSearch::ParseStashSearchConfig("tab_3_color = 34B8F0\n", false);
	Check(bareHex.sharedTabColors.size() == 1 && bareHex.sharedTabColors[0].second == 0x34B8F0, "bare hex colour accepted");
	const auto quotedHex = StashSearch::ParseStashSearchConfig("tab_personal_color = '#FF6FA8'\n", false);
	Check(quotedHex.personalTabColor == 0xFF6FA8, "single-quoted personal colour accepted");
	const auto junkHex = StashSearch::ParseStashSearchConfig("tab_2_color = \"not-a-colour\"\n", false);
	Check(junkHex.sharedTabColors.empty(), "unparsable colour ignored");
}

} // namespace

static D2RL::Localization::Result __cdecl TestStashName(
    const D2RL::PluginContext*, const char* key, char* output, uint32_t size, uint32_t* required) noexcept {
    const char* text = nullptr;
    if (std::strcmp(key, "d2r:hax") == 0) text = "手斧";
    if (std::strcmp(key, "d2r:uui") == 0) text = "ㅲ³ 龙皮甲";
    if (std::strcmp(key, "d2r:xui") == 0) text = "ㅲ² 海蛇皮甲";
    if (std::strcmp(key, "d2r:Skin of the Vipermagi") == 0) text = "Skin of the Vipermagi\n蛇魔法师之皮";
    if (std::strcmp(key, "d2r:K01") == 0) text = "技能石";
    if (std::strcmp(key, "d2r:Skilljew HGZ") == 0) text = "近战\nÿc9「弧光斩」";
    if (std::strcmp(key, "d2r:dog_pet") == 0) text = "旺财";
    if (std::strcmp(key, "d2r:chongwuka") == 0)
        text = "三件暗金放进魔盒\nÿcO☆宠物卡☆\n+1召唤旺财";
    if (std::strcmp(key, "d2r:Angelic Sickle") == 0) text = "天使的镰刀";
    if (std::strcmp(key, "d2r:Orphan's Call") == 0) text = "孤儿的号令";
    if (std::strcmp(key, "d2r:Wihtstan's Guard") == 0) text = "威斯顿之御";
    if (std::strcmp(key, "d2r:Guillaume's Face") == 0) text = "威廉的威容";
    if (std::strcmp(key, "d2r:Magnus' Skin") == 0) text = "雄主的皮手套";
    if (std::strcmp(key, "d2r:Wilhelm's Pride") == 0) text = "威廉的骄傲";
    if (std::strcmp(key, "d2r:jew") == 0) text = "\u2528珠宝";
    if (std::strcmp(key, "d2r:of Daring") == 0) text = "胆识之";
    if (std::strcmp(key, "d2r:of Strength") == 0) text = "of Strength";
    if (std::strcmp(key, "d2r:of Dexterity") == 0) text = "敏捷之";
    if (std::strcmp(key, "d2r:Prefix_Tensor") == 0) text = "洞察之";
    if (std::strcmp(key, "d2r:Prefix_Fervor") == 0) text = "热烈";
    if (std::strcmp(key, "d2r:of Venom") == 0) text = "剧毒之";
    if (std::strcmp(key, "d2r:cm1") == 0) text = "小型神符";
    if (std::strcmp(key, "d2r:cm2") == 0) text = "-----★★★-----\n㆕ 大型咒符\n-----★★★-----";
    if (std::strcmp(key, "d2r:bsd") == 0) text = "ㅼ¹ 阔剑";
    if (std::strcmp(key, "d2r:cm3") == 0) text = "巨型神符";
    if (std::strcmp(key, "d2r:Crafted Bone Break") == 0) text = "焕新的白骨裂纹";
    if (std::strcmp(key, "d2r:Rainbow Facet") == 0) text = "彩虹魔石";
    if (std::strcmp(key, "d2r:xlg") == 0) text = "恶魔皮手套";
    if (std::strcmp(key, "d2r:Venom Grip") == 0) text = "剧毒之握";
    if (std::strcmp(key, "d2r:7pa") == 0) text = "秘文斧";
    if (std::strcmp(key, "d2r:Protector's Frost") == 0) text = "保卫者之霜";
    if (std::strcmp(key, "d2r:Defender's Fire") == 0) text = "防御者之火";
    if (std::strcmp(key, "d2r:Defender's Bile") == 0) text = "防御者之怒";
    if (std::strcmp(key, "d2r:Guardian's Light") == 0) text = "守护者之光";
    if (std::strcmp(key, "d2r:Protector's Stone") == 0) text = "保卫者之石";
    if (std::strcmp(key, "d2r:Guardian's Thunder") == 0) text = "守护者之雷";
    if (std::strcmp(key, "d2r:Skilljew LYZ") == 0)
        text = "ÿc5仅限镶嵌一颗\nÿc2近战技能说明\r\nÿc2「ÿcV烈焰斩ÿc2」";
    if (std::strcmp(key, "d2r:Hycandra") == 0)
        text = "ÿcO赞助人：烟雨平生\nÿc;☆史诗装备☆\nÿc;烟雨平生的冰美式ÿc;";
    if (std::strcmp(key, "d2r:Snake Mother") == 0)
        text = "ÿcO赞助人说明\nÿc8☆☆☆神话装备☆☆☆\n\uE07E8蛇母冥御·毒蚀";
    if (!text) return D2RL::Localization::Result::NotFound;
    *required = static_cast<uint32_t>(std::strlen(text) + 1);
    if (size < *required) {
        return D2RL::Localization::Result::BufferTooSmall;
    }
    std::memcpy(output, text, *required);
    return D2RL::Localization::Result::Success;
}

static D2RL::Localization::Result __cdecl TestStashNameById(
    const D2RL::PluginContext* context, uint32_t id, char* output, uint32_t size, uint32_t* required) noexcept {
    if (id != 21730) return D2RL::Localization::Result::NotFound;
    return TestStashName(context, "d2r:Orphan's Call", output, size, required);
}

static D2RL::DataTables::Result __cdecl TestRuntimeSets(
    const D2RL::PluginContext*, D2RL::DataTables::Bank bank, D2RL::DataTables::TableId id,
    D2RL::DataTables::TableView* view) noexcept {
    using namespace D2RL::DataTables;
    if (bank != Bank::Rotw || id != TableId::Sets || !view) return Result::Unsupported;
    constexpr uint32_t runtimeStride = 352;
    static const auto rows = [] {
        std::array<uint8_t, 26 * runtimeStride> table{};
        for (uint16_t i = 0; i < 26; ++i) {
            const uint16_t stringId = i == 25 ? 21730 : 2480 + i;
            std::memcpy(table.data() + i * runtimeStride, &i, sizeof(i));
            std::memcpy(table.data() + i * runtimeStride + 2, &stringId, sizeof(stringId));
        }
        return table;
    }();
    view->rows = rows.data();
    view->rowCount = 26;
    view->rowSize = runtimeStride;
    return Result::Success;
}

static D2RL::Localization::Result __cdecl TestItemTextById(
    const D2RL::PluginContext* context, uint32_t id, char* out, uint32_t size, uint32_t* needed) noexcept {
    if (id == 61527) return TestStashName(context, "d2r:K01", out, size, needed);
    if (id == 60717) return TestStashName(context, "d2r:chongwuka", out, size, needed);
    return D2RL::Localization::Result::NotFound;
}

static uint32_t __cdecl TestUpgradedViperTooltip(const D2RL::PluginContext*, D2RL::ItemHandle,
                                                     char* output, uint32_t size, uint32_t* required) noexcept {
    constexpr char text[] = "\uE07E4ㅲ³ 龙皮甲\nSkin of the Vipermagi\n蛇魔法师之皮\n"
                            "\uE07EU[MAX:防1034(UP)/35RES/13MDR]\n\uE07E5法系日用，35RES满防值得升级";
    *required = sizeof(text);
    if (size < sizeof(text)) return 13;
    std::memcpy(output, text, sizeof(text));
    return 0;
}

static uint32_t __cdecl TestItemTooltip(const D2RL::PluginContext*, D2RL::ItemHandle,
    char* output, uint32_t size, uint32_t* required) noexcept {
    constexpr char text[] = "ÿc2天使的镰刀\n军刀\n单手伤害：3 - 8";
    *required = static_cast<uint32_t>(sizeof(text));
    if (size < *required) {
        return 13;
    }
    std::memcpy(output, text, sizeof(text));
    return 0;
}

static void TestIndependentStashLookup() {
    using namespace D2RL;
    using OcStashLookup::ContainsName;
    const auto gloves=OcStashLookup::SplitSearchDisplayName(L"\uE07E8\u2551厚皮手套|普②");
    Check(gloves.glyph==L"\u2551" && gloves.text==L"厚皮手套|普",
          "OC results split the ChaosEraEpoch box-drawing icon from the name and ignore the maximum-socket badge");
    const auto normal=OcStashLookup::SplitSearchDisplayName(L"军刀");
    Check(normal.glyph.empty() && normal.text==L"军刀","OC results leave plain names intact");
    Check(OcStashLookup::ShowResults(false, true, true) &&
          !OcStashLookup::ShowResults(false, true, false) &&
          OcStashLookup::ShowResults(true, true, false) &&
          !OcStashLookup::ShowResults(true, false, true),
          "Result click keeps the dropdown open after input loses focus, until dismissal");
    uint32_t color = 0xFFFFFF;
    const auto spans = OcStashLookup::ReadColorSpans(L"ÿc2天使ÿc3+75", color);
    Check(spans.size() == 2 && spans[0].text == L"天使" && spans[0].color == 0x36FF55 &&
          spans[1].text == L"+75" && color == 0x8585FF, "OC tooltip preserves color changes");
    Check(ContainsName(L"Double Axe", L"AXE"), "OC search matches English without casing");
    Check(ContainsName(L"完美的黄宝石", L"黄宝石"), "OC search matches Chinese characters");
    Check(!ContainsName(L"Double Axe", L"damage"), "OC search looks at names");
    OcStashLookup::Collection found{{TestStashName, true}, L"手斧", {}, {}, nullptr, false};
    Items::ItemInfo item{};
    item.code = Items::MakeItemCode("hax");
    item.container = Items::ItemContainer::SharedStash;
    item.sharedStashPage = 37;
    OcStashLookup::CollectItem(nullptr, &item, &found);
    OcStashLookup::CollectItem(nullptr, &item, &found);
    item.sharedStashPage = UINT32_MAX;
    OcStashLookup::CollectItem(nullptr, &item, &found);
    item.container = Items::ItemContainer::Inventory;
    OcStashLookup::CollectItem(nullptr, &item, &found);
    Check(!found.failed && found.matches.size() == 1 && found.matches.begin()->second.count == 2,
          "OC search groups the same name on a known stash page and ignores other containers");
    Check(std::get<1>(found.matches.begin()->first) == 37, "OC search keeps the SDK page index");
    item.handle = D2RL::ItemHandle{1};
    item.container = Items::ItemContainer::SharedStash;
    item.sharedStashPage = 54;
    item.quality = Items::Quality::Set;
    OcStashLookup::Collection byTitle{{TestStashName, true}, L"天使", {}, {}, TestItemTooltip, false};
    OcStashLookup::CollectItem(nullptr, &item, &byTitle);
    Check(byTitle.matches.size() == 1 &&
          OcStashLookup::SplitSearchDisplayName(byTitle.matches.begin()->second.name).text == L"天使的镰刀" &&
          byTitle.matches.begin()->second.color == 0x36FF55 &&
          byTitle.matches.begin()->second.preview.find(L"单手伤害") != std::wstring::npos,
          "OC search returns a set title with quality color and full preview");
    OcStashLookup::Collection byBase{{TestStashName, true}, L"手斧", {}, {}, TestItemTooltip, false};
    OcStashLookup::CollectItem(nullptr, &item, &byBase);
    Check(byBase.matches.size() == 1 && OcStashLookup::SplitSearchDisplayName(byBase.matches.begin()->second.name).text == L"天使的镰刀" &&
          byBase.matches.begin()->second.typeName == L"手斧",
          "OC search retains the set title and base when only the base name matches"); 
    auto named = std::make_shared<OcStashLookup::NameCatalog>();
    named->sets.push_back({Items::MakeItemCode("sbr"), "Angelic Sickle"});
    named->sets.push_back({Items::MakeItemCode("xml"), "Wihtstan's Guard", 25});
    named->sets.push_back({Items::MakeItemCode("xhm"), "Guillaume's Face", 25});
    named->sets.push_back({Items::MakeItemCode("xvg"), "Magnus' Skin", 25});
    named->sets.push_back({Items::MakeItemCode("ztb"), "Wilhelm's Pride", 25});
    D2RL::DataTableServiceV1 tables{};
    tables.getTable = TestRuntimeSets;
    named->setStringIds = OcStashLookup::ReadSetStringIds(nullptr, tables);
    Check(named->setStringIds.size() == 26 && named->setStringIds[25] == 21730,
          "Actual 352-byte runtime Set records retain the localized parent name ID");
    named->uniques.push_back({Items::MakeItemCode("K03"), "Skilljew LYZ"});
    named->uniques.push_back({Items::MakeItemCode("1zc"), "Hycandra"});
    named->uniques.push_back({Items::MakeItemCode("dld"), "Snake Mother"});
    named->uniques.push_back({Items::MakeItemCode("cs2"), "Crafted Bone Break"});
    named->uniques.push_back({Items::MakeItemCode("jew"), "Rainbow Facet"});
    named->uniques.push_back({Items::MakeItemCode("xlg"), "Venom Grip"});
    named->uniques.push_back({Items::MakeItemCode("cjw"), "Protector's Frost"});
    named->uniques.push_back({Items::MakeItemCode("cjw"), "Defender's Fire"});
    named->uniques.push_back({Items::MakeItemCode("cjw"), "Defender's Bile"});
    named->uniques.push_back({Items::MakeItemCode("cjw"), "Guardian's Light"});
    named->uniques.push_back({Items::MakeItemCode("cjw"), "Protector's Stone"});
    named->uniques.push_back({Items::MakeItemCode("cjw"), "Guardian's Thunder"});
    named->affixes.resize(261);
    named->affixes[10] = "Prefix_Tensor";
    named->affixes[12] = "Prefix_Fervor";
    named->affixes[13] = "of Venom";
    named->affixes[59] = "of Dexterity";
    named->affixes[259] = "of Strength";
    named->affixes[260] = "of Daring";
    OcStashLookup::catalog.store(named);
    item.code = Items::MakeItemCode("sbr");
    item.qualityRecordId = 0;
    item.runtimeId = 45;
    item.socketCount = 7;
    item.x = 6;
    item.y = 3;
    OcStashLookup::Collection byRecord{{TestStashName, true}, L"镰刀", {}, {}, nullptr, false};
    OcStashLookup::CollectItem(nullptr, &item, &byRecord);
    Check(byRecord.matches.size() == 1 && byRecord.matches.begin()->second.name == L"天使的镰刀" &&
          byRecord.matches.begin()->second.color == 0x36FF55 &&
          byRecord.matches.begin()->second.runtimeId == 45 && byRecord.matches.begin()->second.x == 6 &&
          byRecord.matches.begin()->second.sockets == 7,
          "OC search resolves a named set record when tooltip service is absent and retains item identity");
    item.code = Items::MakeItemCode("hax");
    Check(OcStashLookup::FindNamedRow(named.get(), item) == nullptr,
          "OC search rejects a named record tied to a different base item code");
    {
        auto upgraded = item;
        upgraded.quality = Items::Quality::Unique;
        upgraded.code = Items::MakeItemCode("uui");
        upgraded.qualityRecordId = static_cast<int32_t>(named->uniques.size());
        upgraded.socketCount = 4;
        named->uniques.push_back({Items::MakeItemCode("xui"), "Skin of the Vipermagi"});
        OcStashLookup::Collection result{{TestStashName, true}, L"蛇魔法师"};
        result.tooltipReader = TestUpgradedViperTooltip;
        OcStashLookup::CollectItem(nullptr, &upgraded, &result);
        Check(result.matches.size() == 1 && result.matches.begin()->second.name == L"蛇魔法师之皮" &&
              OcStashLookup::TitleKey(result.matches.begin()->second.typeName) == L"龙皮甲" &&
              result.matches.begin()->second.sockets == 4,
              "Upgraded unique retains its confirmed record name, upgraded base and sockets");
    }
    {
        auto piece = item;
        OcStashLookup::Collection bySet{{TestStashName, true, TestStashNameById}, L"孤儿"};
        piece.code = Items::MakeItemCode("sbr");
        piece.qualityRecordId = 0;
        OcStashLookup::CollectItem(nullptr, &piece, &bySet);
        for (int i = 1; i <= 4; ++i) {
            piece.qualityRecordId = i;
            piece.code = named->sets[i].code;
            piece.runtimeId = 100u + i;
            piece.container = i == 1 ? Items::ItemContainer::PersonalStash : Items::ItemContainer::SharedStash;
            piece.sharedStashPage = i == 4 ? 43 : 37;
            OcStashLookup::CollectItem(nullptr, &piece, &bySet);
        }
        Check(bySet.matches.size() == 4, "A localized parent set query includes every stocked piece on personal and shared pages");
        if (bySet.matches.size() == 4) {
            Check(!bySet.matches.begin()->second.shared && bySet.matches.rbegin()->second.page == 43 &&
                  std::all_of(bySet.matches.begin(), bySet.matches.end(), [](const auto& match) {
                      return match.second.setName == L"孤儿的号令";
                  }), "Set matches retain their own stash location and parent set name");
        }
    }
    item.quality = Items::Quality::Unique;
    const auto verifyModTitle = [&](const char (&code)[4], int record, std::wstring_view query,
                                    std::wstring_view expected, uint32_t expectedColor) {
        item.code = Items::MakeItemCode(code);
        item.qualityRecordId = record;
        OcStashLookup::Collection sample{{TestStashName, true}, query};
        OcStashLookup::CollectItem(nullptr, &item, &sample);
        Check(sample.matches.size() == 1, "An MOD title or its description can find the item");
        const auto& row = sample.matches.begin()->second;
        Check(OcStashLookup::SplitSearchDisplayName(row.name).text == expected &&
              row.color == expectedColor, "MOD search shows the real title with its own color");
    };
    verifyModTitle("K03", 0, L"烈焰", L"烈焰斩", 0xFF0101);
    verifyModTitle("K03", 0, L"近战", L"烈焰斩", 0xFF0101);
    verifyModTitle("1zc", 1, L"冰美式", L"烟雨平生的冰美式", 0xB001FF);
    verifyModTitle("dld", 2, L"蛇母", L"蛇母冥御·毒蚀", 0xFFAA01);
    const auto verifyNamedItem = [&](uint32_t code, int record, std::wstring_view title, std::wstring_view base,
                                     std::initializer_list<std::wstring_view> terms) {
        item.code = code;
        item.qualityRecordId = record;
        for (const auto term : terms) {
            OcStashLookup::Collection sample{{TestStashName, true}, term};
            OcStashLookup::CollectItem(nullptr, &item, &sample);
            Check(sample.matches.size() == 1, "Original unique item matches its title and localized base");
            if (sample.matches.empty()) continue;
            const auto& row = sample.matches.begin()->second;
            Check(OcStashLookup::SplitSearchDisplayName(row.name).text == title && row.typeName == base &&
                  row.color == OcStashLookup::QualityColor(Items::Quality::Unique),
                  "Original unique item always presents title and type with its quality color");
        }
    };
    verifyNamedItem(Items::MakeItemCode("cs2"), 3, L"焕新的白骨裂纹", L"巨型神符", {L"神符", L"白骨", L"白骨 神符"});
    verifyNamedItem(Items::MakeItemCode("jew"), 4, L"彩虹魔石", L"珠宝", {L"珠宝", L"彩虹"});
    verifyNamedItem(Items::MakeItemCode("xlg"), 5, L"剧毒之握", L"恶魔皮手套",
                    {L"剧毒", L"恶魔", L"手套", L"剧毒 恶魔"});
    verifyNamedItem(Items::MakeItemCode("cjw"), 6, L"保卫者之霜", L"珠宝", {L"珠宝", L"保卫者"});
    verifyNamedItem(Items::MakeItemCode("cjw"), 7, L"防御者之火", L"珠宝", {L"珠宝", L"防御者"});
    verifyNamedItem(Items::MakeItemCode("cjw"), 8, L"防御者之怒", L"珠宝", {L"珠宝", L"防御者"});
    verifyNamedItem(Items::MakeItemCode("cjw"), 9, L"守护者之光", L"珠宝", {L"珠宝", L"守护者"});
    verifyNamedItem(Items::MakeItemCode("cjw"), 10, L"保卫者之石", L"珠宝", {L"珠宝", L"保卫者"});
    verifyNamedItem(Items::MakeItemCode("cjw"), 11, L"守护者之雷", L"珠宝", {L"珠宝", L"守护者"});
    Check(OcStashLookup::SplitSearchDisplayName(L"☆☆星之眼☆☆").text == L"星之眼",
          "MOD title stars don't become placeholder question marks");
    item.structSize = sizeof(item);
    item.quality = Items::Quality::Magic;
    item.code = Items::MakeItemCode("jew");
    item.suffixIds[0] = 261; // 320 MagicSuffix row 260, converted from a one-based item ID.
    for (const auto query : {L"珠宝", L"胆识"}) {
        OcStashLookup::Collection sample{{TestStashName, true}, query};
        OcStashLookup::CollectItem(nullptr, &item, &sample);
        Check(sample.matches.size() == 1, "Magic items match both their base and rolled affix name");
        const auto& row = sample.matches.begin()->second;
        const auto title = OcStashLookup::SplitSearchDisplayName(row.name);
        Check(title.text == L"胆识之 珠宝" && title.glyph == L"\u2528" &&
              row.color == 0x8585FF, "Magic jewel result retains the Chinese suffix, icon and quality color");
    }
    item.suffixIds[0] = 262;
    OcStashLookup::Collection unknownAffix{{TestStashName, true}, L"胆识"};
    OcStashLookup::CollectItem(nullptr, &item, &unknownAffix);
    Check(unknownAffix.matches.empty(), "An unknown affix ID does not create a false match");
    item.prefixIds[0] = 0;
    item.prefixIds[2] = 11;
    item.suffixIds[0] = 0;
    item.suffixIds[1] = 261;
    item.suffixIds[2] = 261;
    for (const auto quality : {Items::Quality::Rare, Items::Quality::Crafted, Items::Quality::Set}) {
        item.quality = quality;
        const auto verifyAffix = [&](std::wstring_view query, std::wstring_view expected) {
            OcStashLookup::Collection sample{{TestStashName, true}, query};
            OcStashLookup::CollectItem(nullptr, &item, &sample);
            Check(sample.matches.size() == 1, "Hidden affixes in later slots are searchable at any quality");
            const auto& row = sample.matches.begin()->second;
            Check(OcStashLookup::SplitSearchDisplayName(row.name).text == expected &&
                  row.color == OcStashLookup::QualityColor(quality),
                  "The matching affix is shown once and the item's quality color is preserved");
        };
        verifyAffix(L"胆识", L"珠宝 · 胆识之");
        verifyAffix(L"洞察", L"珠宝 · 洞察之");
        verifyAffix(L"珠宝", L"珠宝");
    }

    item.quality = Items::Quality::Magic;
    item.code = Items::MakeItemCode("cm1");
    item.suffixIds[0] = 60;
    item.suffixIds[1] = 0;
    item.suffixIds[2] = 0;
    item.prefixIds[1] = 0;
    item.prefixIds[2] = 0;
    OcStashLookup::Collection charm{{TestStashName, true}, L"敏捷"};
    OcStashLookup::CollectItem(nullptr, &item, &charm);
    Check(charm.matches.size() == 1 &&
          OcStashLookup::SplitSearchDisplayName(charm.matches.begin()->second.name).text == L"敏捷之 小型神符",
          "A magic charm is found by its affix and retains its full title");

    OcStashLookup::Collection numericStat{{TestStashName, true}, L"+4 敏捷"};
    OcStashLookup::CollectItem(nullptr, &item, &numericStat);
    Check(numericStat.matches.empty(), "Rolled stat values are outside affix-name search");
    item.structSize = offsetof(Items::ItemInfo, suffixIds);
    OcStashLookup::Collection shortItem{{TestStashName, true}, L"敏捷"};
    OcStashLookup::CollectItem(nullptr, &item, &shortItem);
    Check(shortItem.matches.empty(), "An item interface without affix fields is safe");
    item.structSize = sizeof(item);
    item.quality = Items::Quality::Rare;
    item.prefixIds[2] = 13;
    item.suffixIds[0] = 0;
    item.suffixIds[2] = 14;
    for (const auto query : {L"剧毒 热烈", L"热烈 剧毒", L"剧毒　热烈", L"剧毒之热烈"}) {
        OcStashLookup::Collection multi{{TestStashName, true}, query};
        OcStashLookup::CollectItem(nullptr, &item, &multi);
        Check(multi.matches.size() == 1 &&
              OcStashLookup::SplitSearchDisplayName(multi.matches.begin()->second.name).text ==
                  L"小型神符 · 热烈 · 剧毒之",
              "Independent affixes can be queried together by words or a continuous Chinese phrase");
    }
    const auto assertNoMatch = [&](std::wstring_view query) {
        OcStashLookup::Collection split{{TestStashName, true}, query};
        item.prefixIds[2] = 0;
        item.suffixIds[2] = 14;
        OcStashLookup::CollectItem(nullptr, &item, &split);
        item.prefixIds[2] = 13;
        item.suffixIds[2] = 0;
        ++item.runtimeId;
        OcStashLookup::CollectItem(nullptr, &item, &split);
        Check(split.matches.empty(), "Affixes on different items do not satisfy a combined query");
    };
    assertNoMatch(L"剧毒 热烈");
    assertNoMatch(L"剧毒之热烈");

    Check(OcStashLookup::ParseGeneratedTitle(L"\u2528珠宝\n蝮蛇环盘 (28)", L"珠宝", 28) == L"蝮蛇环盘" &&
          OcStashLookup::ParseGeneratedTitle(L"\uE07E9蝮蛇环盘（28）\r\n\u2528珠宝", L"珠宝", 28) == L"蝮蛇环盘" &&
          OcStashLookup::ParseGeneratedTitle(L"珠宝\n珠宝", L"珠宝", 28).empty(),
          "Actual generated titles are separated from the base label and item level");
    item.quality = Items::Quality::Rare;
    item.code = Items::MakeItemCode("jew");
    item.stateFlags = Items::ItemStateIdentified;
    item.itemLevel = 28;
    OcStashLookup::GeneratedTitleMap titles{{item.handle, {item, L"蝮蛇环盘"}}};
    for (const auto query : {L"珠宝", L"蝮蛇", L"蝮蛇 热烈"}) {
        OcStashLookup::Collection generated{{TestStashName, true}, query};
        generated.generated = &titles;
        OcStashLookup::CollectItem(nullptr, &item, &generated);
        Check(generated.matches.size() == 1, "Rare jewel matches by base name, generated name or both name and affix");
        const auto title = OcStashLookup::SplitSearchDisplayName(generated.matches.begin()->second.name);
        Check(title.text.starts_with(L"蝮蛇环盘") && title.glyph == L"\u2528",
              "The rare jewel's generated name and base icon appear together");
    }
    ++item.itemSeed;
    OcStashLookup::Collection staleTitle{{TestStashName, true}, L"蝮蛇"};
    staleTitle.generated = &titles;
    OcStashLookup::CollectItem(nullptr, &item, &staleTitle);
    Check(staleTitle.matches.empty(), "A reused handle cannot inherit another item's title");
    item.code = Items::MakeItemCode("7pa");
    item.quality = Items::Quality::Normal;
    item.qualityRecordId = -1;
    item.socketCount = 4;
    item.socketedItemCount = 4;
    item.suffixIds[2] = 0;
    const auto runewordTitle = OcStashLookup::ParseGeneratedTitle(
        L"秘文斧\n\uE07E4眼光\n'拉尔提尔塔尔索尔'", L"秘文斧", 85, true);
    Check(runewordTitle == L"眼光", "Runeword title excludes the base and rune sequence");
    OcStashLookup::GeneratedTitleMap runeTitles{{item.handle, {item, runewordTitle, true}}};
    for (const auto term : {L"眼光", L"秘文斧", L"眼光 秘文斧"}) {
        OcStashLookup::Collection sample{{TestStashName, true}, term};
        sample.generated = &runeTitles;
        OcStashLookup::CollectItem(nullptr, &item, &sample);
        Check(sample.matches.size() == 1, "An actual runeword matches by title and base");
        if (sample.matches.empty()) continue;
        const auto& row = sample.matches.begin()->second;
        Check(row.name == L"眼光" && row.typeName == L"秘文斧" && row.sockets == 4 &&
              row.color == OcStashLookup::QualityColor(Items::Quality::Unique),
              "A runeword preserves true socket count and receives gold title formatting");
    }
    OcStashLookup::Collection plainSocketed{{TestStashName, true}, L"秘文斧"};
    OcStashLookup::CollectItem(nullptr, &item, &plainSocketed);
    Check(plainSocketed.matches.size() == 1 && plainSocketed.matches.begin()->second.color == 0xFFFFFF &&
          plainSocketed.matches.begin()->second.typeName.empty(), "Sockets alone do not imply a runeword");
    const auto rawStealth = L"\uE07E5各职业开荒必备 (83)\n\uE07E4隐密\nStealth\n胸铠";
    Check(OcStashLookup::ParseGeneratedTitle(rawStealth, L"胸铠", 83, true) == L"隐密",
          "A NewWang item level beside advice does not promote that advice to a runeword title");
    Check(OcStashLookup::TitleKey(OcStashLookup::ItemTitleLine(
              L"Tal Rasha's Adjudication\n塔拉夏的判决\n\uE07E5好出又难出的项链，可以单搭\uE07E2", true))
          == L"塔拉夏的判决", "The localized set piece name survives its colored NewWang advice");
    const auto runeWithRaw = OcStashLookup::GeneratedTitleMap{
        {item.handle, {item, L"眼光", true, 0, L"\uE07E5续航神器\n眼光\nInsight\n秘文斧"}}};
    OcStashLookup::Collection byRaw{{TestStashName, true}, L"续航 秘文斧"};
    byRaw.generated = &runeWithRaw;
    OcStashLookup::CollectItem(nullptr, &item, &byRaw);
    Check(byRaw.matches.size() == 1 && byRaw.matches.begin()->second.name == L"眼光" &&
          byRaw.matches.begin()->second.originalName.find(L"续航神器") != std::wstring::npos,
          "The two display modes share raw title matches while adaptive rows display the item name");
    const auto oldLanguage = StashUi::nativeLanguage.exchange(StashUi::Language::SimplifiedChinese);
    {
        OcStashLookup::NativeTitleBuffer captured{item};
        captured.runeword = true;
        constexpr char native[] = "Insight";
        constexpr char described[] = "双手伤害：201 - 423 点\n"
            "\uE07E4'Ral(#8)Tir(#3)Tal(#7)Sol(#12)'\n\uE07E5秘文斧\n\uE07E4Insight\n灵光\n"
            "\uE07EU[MAX:17冥想]\n\uE07E5续航神器";
        std::memcpy(captured.bytes.data(), native, sizeof(native));
        std::memcpy(captured.description.data(), described, sizeof(described));
        const OcStashLookup::NameReader strings{TestStashName, true};
        const auto titleBlock = OcStashLookup::ReadRawGeneratedTitle(nullptr, strings, captured);
        Check(titleBlock.find(L"双手伤害") == std::wstring::npos &&
              OcStashLookup::ResolveGeneratedTitle(nullptr, strings, captured, titleBlock) == L"灵光",
              "Complete native description supplements a short English title without indexing attributes");
        captured.description.front() = '\0';
        Check(OcStashLookup::ReadRawGeneratedTitle(nullptr, strings, captured) == L"Insight",
              "Failed supplemental capture retains the valid short title");
    }
    const auto bilingualRuneword = OcStashLookup::GeneratedTitleMap{
        {item.handle, {item, L"Insight", true, 0,
          L"\uE07E5续航神器\n\uE07EU[MAX:17]\n灵光\nInsight\n秘文斧★★\n'Ral(#8)Tir(#3)Tal(#7)Sol(#12)'"}}};
    for (const auto term : {L"灵光", L"Insight", L"秘文斧"}) {
        OcStashLookup::Collection row{{TestStashName, true}, term};
        row.generated = &bilingualRuneword;
        OcStashLookup::CollectItem(nullptr, &item, &row);
        Check(row.matches.size() == 1, "Both runeword titles and the base remain searchable");
        const auto& result = row.matches.begin()->second;
        Check(result.name == L"灵光" && result.typeName == L"秘文斧" && result.sockets == 4,
              "The localized display name is independent of the query");
    }
    StashUi::nativeLanguage.store(oldLanguage);
    item.code = Items::MakeItemCode("cm2");
    item.socketCount = 0;
    item.stateFlags = Items::ItemStateEthereal;
    OcStashLookup::Collection newWang{{TestStashName, true}, L"大型咒符"};
    OcStashLookup::CollectItem(nullptr, &item, &newWang);
    Check(newWang.matches.size() == 1 && newWang.matches.begin()->second.name == L"㆕ 大型咒符" &&
          newWang.matches.begin()->second.originalName.starts_with(L"-----★★★-----") &&
          newWang.matches.begin()->second.ethereal,
          "Search keeps NewWang's real glyph and preserves stars in original mode");
    Check(OcStashLookup::TitleKey(L"ㅼ¹ 阔剑") == L"阔剑" &&
          OcStashLookup::AdaptiveTitle(L"ㅼ¹ 阔剑") == L"ㅼ¹ 阔剑" &&
          OcStashLookup::AdaptiveTitle(L"☆的确是名字☆", L"☆") == L"☆的确是名字☆",
          "Glyph membership and display are independent of semantic title matching");
    OcStashLookup::ItemAffixNames russian{};
    russian.prefixes[0] = L"[ms]зверский[fs]зверская[ns]зверское[pl]зверские";
    russian.suffixes[0] = L"кровавой бойни";
    Check(OcStashLookup::MagicItemTitle(russian, L"[ms]метательный топорик") ==
              L"зверский метательный топорик кровавой бойни" &&
          OcStashLookup::MagicItemTitle(russian, L"[fs]секира") ==
              L"зверская секира кровавой бойни" &&
          OcStashLookup::MagicItemTitle(russian, L"[pl]сапоги") ==
              L"зверские сапоги кровавой бойни" &&
          OcStashLookup::TitleKey(L"[ns]кольцо") == L"кольцо" &&
          OcStashLookup::SelectNameForm(L"[set]literal") == L"[set]literal",
          "Russian affixes use the item grammatical form without leaking alternate tags");
    Check(OcStashLookup::PreviewDisplay(L"手斧", {}, {true, {}}, true, StashUi::Text(StashUi::Language::SimplifiedChinese))
              == L"手斧\n\uE07E3仅有基础属性\n\uE07E3无形（无法修复）" &&
          OcStashLookup::PreviewDisplay({}, {}, {}, false, StashUi::Text(StashUi::Language::SimplifiedChinese)) == L"无法读取装备属性" &&
          OcStashLookup::PreviewDisplay({}, L"Ethereal (Cannot Be Repaired)", {}, true, StashUi::Text(StashUi::Language::English))
              == L"Ethereal (Cannot Be Repaired)",
          "Preview distinguishes basic items from failed reads and does not duplicate ethereal text");
    constexpr size_t stride = 448;
    std::array<unsigned char, stride * 4> itemRecords{};
    const auto row = [&](size_t index, uint32_t code, uint16_t nameId, uint16_t description) {
        auto* bytes = itemRecords.data() + index * stride;
        std::memcpy(bytes + 0x80, &code, sizeof(code));
        std::memcpy(bytes + 0xfc, &nameId, sizeof(nameId));
        std::memcpy(bytes + 0xb6, &description, sizeof(description));
    };
    using D2RL::DataTables::MakeFourCC;
    row(0, MakeFourCC('h','p','1',' '), 100, 0);
    row(1, MakeFourCC('c','m','1',' '), 200, 0);
    row(2, MakeFourCC('K','0','2',' '), 61527, 0);
    row(3, MakeFourCC('e','0','1',' '), 61423, 60717);
    D2RL::DataTables::TableView itemTable{};
    itemTable.rows = itemRecords.data();
    itemTable.rowSize = stride;
    itemTable.rowCount = 4;
    auto mapped = std::make_shared<OcStashLookup::NameCatalog>();
    mapped->itemTextIds = OcStashLookup::ReadItemTextIds(itemTable);
    mapped->uniques = {{Items::MakeItemCode("K02"), "Skilljew HGZ"}, {Items::MakeItemCode("e01"), "dog_pet"}};
    Check(mapped->itemTextIds.size() == 4, "The active Items layout supplies namestr and description fields");
    OcStashLookup::catalog.store(mapped);
    item.quality = Items::Quality::Unique;
    item.qualityRecordId = 0;
    item.code = Items::MakeItemCode("K02");
    for (const auto term : {L"近战", L"技能石", L"弧光斩", L"近战 技能石"}) {
        OcStashLookup::Collection result{{TestStashName, true, TestItemTextById}, term};
        OcStashLookup::CollectItem(nullptr, &item, &result);
        Check(result.matches.size() == 1 && result.matches.begin()->second.name == L"弧光斩" &&
              result.matches.begin()->second.typeName == L"技能石",
              "Skill stones resolve and display their shared name key regardless of the keyword");
    }
    item.qualityRecordId = 1;
    item.code = Items::MakeItemCode("e01");
    for (const auto term : {L"宠物", L"宠物卡", L"旺财 宠物卡", L"旺财"}) {
        OcStashLookup::Collection result{{TestStashName, true, TestItemTextById}, term};
        OcStashLookup::CollectItem(nullptr, &item, &result);
        Check(result.matches.size() == 1 && result.matches.begin()->second.name == L"旺财" &&
              result.matches.begin()->second.typeName.empty(),
              "A pet's explicit category is searchable without substituting the type display");
    }
    for (const auto term : {L"魔盒", L"暗金", L"召唤", L"+1"}) {
        OcStashLookup::Collection result{{TestStashName, true, TestItemTextById}, term};
        OcStashLookup::CollectItem(nullptr, &item, &result);
        Check(result.matches.empty(), "Recipe words and numeric item modifiers are not indexed as pet categories");
    }
    Check(OcStashLookup::ItemDescriptionCategory(L"☆开荒必备☆").empty(),
          "Decorated author advice does not become a new search label");

    const auto mixed = StashSearch::PlanOriginalDropdown({1, 4, 1, 2, 1}, {0, 4}, 36, 168, 24);
    Check(mixed.rowHeights == std::vector<int>{36,108,36,60,36} &&
          mixed.windows[0].count == 2 && mixed.windows[0].height == 168 &&
          mixed.windows[2].height == 120 && mixed.maxScroll == 3 &&
          mixed.Reveal(0,4) == mixed.maxScroll, "Individual row heights keep short titles compact and the last item reachable");
    const auto tight = StashSearch::PlanOriginalDropdown({1, 100, 1}, {0, 1}, 36, 70, 24);
    Check(tight.windows[0].count == 1 && tight.windows[1].count == 1 && tight.maxScroll == 2 &&
          tight.Reveal(0,2) == 2 && tight.Reveal(2,0) == 0,
          "A very long title does not prevent wheel or keyboard navigation to the remaining items");
    const auto shortRows = StashSearch::PlanOriginalDropdown(std::vector<size_t>(12, 1), {0}, 36, 560, 24);
    Check(shortRows.windows[0].count == 8 && shortRows.maxScroll == 4 &&
          shortRows.windows[4].count == 8, "Original mode still shows eight rows when there is room");
    OcStashLookup::catalog.store({});
}

int main() {
	for (float scale : {0.55f, 0.65f, 1.f, 1.5f}) {
		StashSearch::TabColorPanel existing{}, palette{};
		existing.Resize(scale);
		palette.Resize(scale, true);
		const int defaultIndex = StashSearch::kTabColorDefaultIndex;
		const int delta = palette.Bounds(defaultIndex).height - existing.Bounds(defaultIndex).height;
		Check(delta == std::lround(24 * scale) - std::lround(22 * scale) && delta > 0 &&
		      palette.panel.height == existing.panel.height + delta &&
		      palette.Bounds(0).y == existing.Bounds(0).y + delta &&
		      palette.Bounds(0).height == existing.Bounds(0).height &&
		      palette.panel.width == existing.panel.width, "Chinese default row grows, swatches follow at the same size");
		palette.panel.x = 199;
		palette.panel.y = 90;
		for (int i = 0; i <= StashSearch::kTabColorDefaultIndex; ++i) {
			const auto tile = palette.Bounds(i);
			Check(palette.Hit(tile.x, tile.y) == i, "painted swatch top-left selects exact color");
			Check(palette.Hit(tile.x + tile.width - 1, tile.y + tile.height - 1) == i, "swatch inside palette backdrop");
			Check(palette.Hit(tile.x + tile.width, tile.y) == -1, "swatch gap is not selectable");
			Check(tile.x + tile.width < palette.panel.x + palette.panel.width &&
			      tile.y + tile.height < palette.panel.y + palette.panel.height, "backdrop covers every swatch");
		}
	}

	TestRunewordDisplayNames();
	TestSearchTargetPageVisibility();
	TestIndependentStashLookup();
	TestTooltipNormalization();
	TestSlashPageCommands();
	TestDropdownScrollMath();
    Check(StashSearch::kMaxDropdownVisibleRows == 8, "The dropdown fits up to eight item rows");
    Check(StashSearch::MaxDropdownHeadings({0, 9, 10, 12}, 16, 8) == 4 &&
          StashSearch::MaxDropdownHeadings({0}, 8, 8) == 1 &&
          StashSearch::MaxDropdownHeadings({}, 1, 1) == 0,
          "Scrollbar travel reserves the maximum heading count across result windows");
	TestScaleHelpers();
    TestGuardedNativeCalls();
	TestConfigPersistence();
	std::puts("PASS: Stash Search unit tests (wide tooltip normalization, slash commands, scroll math, scaling, config persistence).");
	return 0;
}

