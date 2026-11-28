#pragma once

#include <D2RLPlugin/api.h>
#include "RuffnecKk/localization.hpp"
#include "native.h"
#include "stash_localization.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <map>
#include <memory>
#include <atomic>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace OcStashLookup {

// Localization uses the file token ÿcX or the runtime escape E07E + X.
inline size_t ColorTokenLength(std::wstring_view text, size_t pos) noexcept {
    if (text[pos] == L'\uE07E' && text.size() - pos >= 2) return 2;
    if (text[pos] == L'\u00FF' && text.size() - pos >= 3 && text[pos + 1] == L'c') return 3;
    return 0;
}

struct SearchDisplayName {
    std::wstring text, glyph;
};

inline SearchDisplayName SplitSearchDisplayName(std::wstring_view name) {
    SearchDisplayName out;
    for(size_t i=0;i<name.size();++i){
        const wchar_t ch=name[i];
        if (const auto length = ColorTokenLength(name, i)) {
            i += length - 1;
            continue;
        }
        const bool modGlyph=ch>=0x2500&&ch<=0x257F;
        const bool privateGlyph=ch>=0xE000&&ch<=0xF8FF;
        if((modGlyph||privateGlyph)&&out.text.find_first_not_of(L" \t")==std::wstring::npos){
            if(out.glyph.empty())out.glyph.assign(1,ch);
            continue;
        }
        if(privateGlyph||(ch>=0x2460&&ch<=0x2473)||ch==0x24EA||(ch>=0x2776&&ch<=0x2793))continue;
        out.text.push_back(ch);
    }
    // Decorative brackets or rarity stars belong to the tooltip title.
    constexpr auto decorations = L" \t\r\n☆★「」";
    const auto first = out.text.find_first_not_of(decorations);
    const auto last = out.text.find_last_not_of(decorations);
    if (first == std::wstring::npos) out.text.clear();
    else out.text = out.text.substr(first, last - first + 1);
    return out;
}

inline constexpr bool ShowResults(bool focused, bool hasQuery, bool pinned) noexcept {
    return hasQuery && (focused || pinned);
}

struct Row {
    bool shared;
    uint32_t page;
    std::wstring name;
    size_t count;
    uint32_t color;
    std::wstring preview;
    int x{}, y{};
    uint32_t runtimeId{};
    uint32_t sockets{};
    std::wstring typeName;
    std::wstring setName;
    std::wstring originalName;
    bool basicItem{};
    bool ethereal{};
};

enum class SearchStatus { Ready, InventoryService, LocalizationService, LocalPlayer, Enumeration };

struct Response {
    SearchStatus status;
    std::vector<Row> rows;
};

inline bool ContainsName(std::wstring_view text, std::wstring_view query) {
    return !query.empty() && !text.empty() &&
        FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE,
            text.data(), static_cast<int>(text.size()), query.data(),
            static_cast<int>(query.size()), nullptr, nullptr, nullptr, 0) >= 0;
}

struct NameReader {
    D2RL::Localization::GetStringByKeyFn read = nullptr;
    bool namespaced = false;
    D2RL::Localization::GetStringByIdFn readId = nullptr;
};

inline NameReader FindNameReader(const D2RL::PluginContext* ctx) noexcept {
    using namespace D2RL;
    const RuffnecKk::Localization::ServiceV2* current = nullptr;
    if (ctx->QueryService(ServiceId::Localization, 2, &current) == ServiceQueryResult::Success &&
        current && current->serviceVersion == 2 && current->serviceSize >= sizeof(*current) &&
        current->getStringByKey) {
        return {current->getStringByKey, true, current->getStringById};
    }
    const LocalizationServiceV1* legacy = nullptr;
    if (ctx->QueryService(ServiceId::Localization, LocalizationServiceV1Version, &legacy) == ServiceQueryResult::Success &&
        HasLocalizationServiceV1Field(legacy, LocalizationServiceV1RequiredSize)) {
        return {legacy->getStringByKey, false, legacy->getStringById};
    }
    return {};
}

template<class Read>
inline std::wstring ReadLocalizedString(Read read) {
    uint32_t required = 0;
    std::array<char, 512> initial{};
    std::vector<char> larger;
    char* text = initial.data();
    uint32_t capacity = static_cast<uint32_t>(initial.size());
    auto result = read(text, capacity, &required);
    if (required > capacity && required <= 16384) {
        larger.resize(required);
        text = larger.data();
        capacity = required;
        result = read(text, capacity, &required);
    }
    if (result != D2RL::Localization::Result::Success || required < 2 || required > capacity) return {};

    const int bytes = static_cast<int>(required - 1);
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, bytes, nullptr, 0);
    if (!chars) {
        return {};
    }
    std::wstring name(static_cast<size_t>(chars), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, bytes, name.data(), chars);
    return name;
}

inline std::wstring LocalizeKey(const D2RL::PluginContext* context, NameReader strings, const char* key) {
    const std::string lookupKey = strings.namespaced ? std::string("d2r:") + key : key;
    return ReadLocalizedString([&](char* text, uint32_t capacity, uint32_t* required) {
        return strings.read(context, lookupKey.c_str(), text, capacity, required);
    });
}

inline std::wstring LookupName(const D2RL::PluginContext* context,
                              NameReader strings, uint32_t code) {
    std::array<char, 5> key{};
    for (size_t i = 0; i < key.size() - 1; ++i) {
        const char letter = static_cast<char>((code >> (i * 8)) & 0xff);
        if (letter == '\0' || letter == ' ') {
            break;
        }
        key[i] = letter;
    }
    if (!key[0]) {
        return {};
    }

    auto localized = LocalizeKey(context, strings, key.data());
    // These original misc.txt records point their namestr at a different item key.
    const std::string_view itemKey(key.data());
    if (localized.empty() || localized == std::wstring(itemKey.begin(), itemKey.end())) {
        if (itemKey == "cs2") localized = LocalizeKey(context, strings, "cm3");
        else if (itemKey == "cjw") localized = LocalizeKey(context, strings, "jew");
    }
    return localized.empty() ? std::wstring(itemKey.begin(), itemKey.end()) : localized;
}

// PluginSDK 0.4.0, ItemService ABI 1 appends getItemTooltip at byte 96.
using ReadTooltip = uint32_t(__cdecl*)(const D2RL::PluginContext*, D2RL::ItemHandle,
                                     char*, uint32_t, uint32_t*) noexcept;

inline ReadTooltip FindTooltipReader(const D2RL::PluginContext* context) noexcept {
    const D2RL::ItemServiceV1* service = nullptr;
    if (context->QueryService(D2RL::ServiceId::Item, 1, &service) != D2RL::ServiceQueryResult::Success ||
        !D2RL::HasItemServiceV1Field(service, 104)) {
        return nullptr;
    }
    ReadTooltip read{};
    std::memcpy(&read, reinterpret_cast<const unsigned char*>(service) + 96, sizeof(read));
    return read;
}

inline uint32_t QualityColor(D2RL::Items::Quality q) {
    switch (q) {
    case D2RL::Items::Quality::Set: return 0x36FF55;
    case D2RL::Items::Quality::Unique: return 0xCFB77B;
    case D2RL::Items::Quality::Magic: return 0x8585FF;
    case D2RL::Items::Quality::Rare: return 0xFFFF65;
    case D2RL::Items::Quality::Crafted: return 0xFF9D35;
    default: return 0xFFFFFF;
    }
}

inline std::wstring ReadItemText(const D2RL::PluginContext* context, ReadTooltip read,
                                 D2RL::ItemHandle item) {
    if (!read || !item) {
        return {};
    }
    std::string buffer(4096, '\0');
    uint32_t needed = 0;
    auto result = read(context, item, buffer.data(), static_cast<uint32_t>(buffer.size()), &needed);
    if (result == 13 && needed > buffer.size() && needed <= 65536) {
        buffer.resize(needed);
        result = read(context, item, buffer.data(), static_cast<uint32_t>(buffer.size()), &needed);
    }
    if (result != 0 || needed < 2 || needed > buffer.size()) {
        return {};
    }
    const int size = static_cast<int>(needed - 1);
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, buffer.data(), size, nullptr, 0);
    if (!count) {
        return {};
    }
    std::wstring text(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, buffer.data(), size, text.data(), count);
    return text;
}

inline uint32_t TooltipColor(wchar_t code, uint32_t fallback) noexcept {
    constexpr uint32_t colors[]{
        0xFFFFFF, 0xFF5555, 0x36FF55, 0x8585FF, 0xCFB77B,
        0xA5A5A5, 0x111111, 0xE1CC93, 0xFFAA01, 0xFFFF65
    };
    if (code >= L'0' && code <= L'9') return colors[code - L'0'];
    switch (code) {
    case L';': return 0xB001FF;
    case L':': case L'A': return 0x018301;
    case L'<': case L'C': return colors[2];
    case L'>': case L'D': return colors[4];
    case L'?': case L'S': return 0xFFFF79;
    case L'@': case L'J': case L'L': return 0xFFAA01;
    case L'B': return colors[3];
    case L'I': case L'K': return 0x6D6D6D;
    case L'M': return 0x9F4FFC;
    case L'O': return 0x08A8DE;
    case L'P': return 0xFF83FF;
    case L'Q': return 0xACACFF;
    case L'T': return 0xD14242;
    case L'U': return 0x85C7FF;
    case L'V': return 0xFF0101;
    default: return fallback;
    }
}

struct TooltipSpan {
    std::wstring text;
    uint32_t color;
};

inline std::vector<TooltipSpan> ReadColorSpans(std::wstring_view line, uint32_t& color) {
    std::vector<TooltipSpan> spans;
    for (size_t i = 0; i < line.size(); ++i) {
        if (const auto length = ColorTokenLength(line, i)) {
            color = TooltipColor(line[i + length - 1], color);
            i += length - 1;
        } else if (line[i] != L'\r') {
            if (spans.empty() || spans.back().color != color) {
                spans.push_back({{}, color});
            }
            spans.back().text.push_back(line[i]);
        }
    }
    return spans;
}

inline std::wstring PlainLine(std::wstring_view line) {
    std::wstring text;
    for (size_t pos = 0; pos < line.size(); ++pos) {
        if (const auto length = ColorTokenLength(line, pos)) {
            pos += length - 1;
        } else {
            text.push_back(line[pos]);
        }
    }
    return text;
}

// NewWang uses Hangul compatibility letters and Kanbun code points for
// equipment icons. Keep these separate from the letters of the actual name.
inline constexpr bool IsModItemGlyph(wchar_t ch) noexcept {
    return (ch >= 0x2500 && ch <= 0x257F) || (ch >= 0x3131 && ch <= 0x319C) ||
           (ch >= 0xE000 && ch <= 0xF8FF);
}

inline std::wstring_view TrimTitle(std::wstring_view text) noexcept {
    constexpr std::wstring_view space = L" \t\r\n";
    const auto first = text.find_first_not_of(space);
    return first == std::wstring_view::npos ? std::wstring_view{} :
        text.substr(first, text.find_last_not_of(space) - first + 1);
}

inline bool HasTitleText(std::wstring_view text) {
    return std::any_of(text.begin(), text.end(), [](wchar_t ch) {
        return !IsModItemGlyph(ch) && IsCharAlphaNumericW(ch);
    });
}

inline bool IsTitleAnnotation(std::wstring_view line) {
    if (line.starts_with(L"[MAX:") || line.starts_with(L"[BRSS:") ||
        line.starts_with(L"[BDSS:") || line.starts_with(L"[PVG:")) return true;
    return line.size() >= 2 && ((line.front() == L'\'' && line.back() == L'\'') ||
           (line.front() == L'‘' && line.back() == L'’') ||
           (line.front() == L'"' && line.back() == L'"') ||
           (line.front() == L'“' && line.back() == L'”'));
}

// Russian localization strings store separate forms for gender and number.
struct NameFormMarker {
    size_t at = std::wstring_view::npos;
    std::wstring_view form;
};

inline NameFormMarker FindNameForm(std::wstring_view text, size_t start = 0) noexcept {
    for (size_t at = text.find(L'[', start); at != std::wstring_view::npos; at = text.find(L'[', at + 1)) {
        const auto form = text.substr(at, 4);
        if (form == L"[ms]" || form == L"[fs]" || form == L"[ns]" || form == L"[pl]") return {at, form};
    }
    return {};
}

inline std::wstring_view SelectNameForm(std::wstring_view text, std::wstring_view form = {}) noexcept {
    auto marker = FindNameForm(text);
    if (marker.at == std::wstring_view::npos) return text;
    std::wstring_view first;
    while (marker.at != std::wstring_view::npos) {
        const auto next = FindNameForm(text, marker.at + marker.form.size());
        const auto start = marker.at + marker.form.size();
        const auto value = TrimTitle(text.substr(start, next.at == std::wstring_view::npos ? next.at : next.at - start));
        if (first.empty()) first = value;
        if (!value.empty() && (form.empty() || marker.form == form)) return value;
        marker = next;
    }
    return first;
}

inline std::wstring TitleKey(std::wstring_view title) {
    auto plain = PlainLine(title);
    auto text = TrimTitle(SelectNameForm(plain));
    if (!text.empty() && IsModItemGlyph(text.front())) {
        text.remove_prefix(1);
        const auto tier = text.find_first_not_of(L"¹²³");
        if (tier != std::wstring_view::npos) text.remove_prefix(tier);
    }
    auto key = SplitSearchDisplayName(text).text;
    return std::wstring(TrimTitle(key));
}

inline std::wstring AdaptiveTitle(std::wstring_view title, std::wstring_view extraSymbols = {}) {
    auto plain = PlainLine(title);
    auto trimmed = TrimTitle(SelectNameForm(plain));
    if (!HasTitleText(trimmed)) return {};
    constexpr std::wstring_view decorations = L"☆★「」";
    while (!trimmed.empty() && decorations.find(trimmed.front()) != std::wstring_view::npos &&
           extraSymbols.find(trimmed.front()) == std::wstring_view::npos)
        trimmed.remove_prefix(1);
    while (!trimmed.empty() && decorations.find(trimmed.back()) != std::wstring_view::npos &&
           extraSymbols.find(trimmed.back()) == std::wstring_view::npos)
        trimmed.remove_suffix(1);
    if (trimmed.size() >= 3 && trimmed[trimmed.size() - 3] == L'|' &&
        std::wstring_view(L"普扩擴精").find(trimmed[trimmed.size() - 2]) != std::wstring_view::npos &&
        trimmed.back() >= L'①' && trimmed.back() <= L'⑳' &&
        extraSymbols.find(trimmed.back()) == std::wstring_view::npos) trimmed.remove_suffix(1);
    return std::wstring(TrimTitle(trimmed));
}

inline std::wstring_view ItemTitleLine(std::wstring_view source, bool localizationOrder) {
    std::wstring_view title;
    while (!source.empty()) {
        const auto end = source.find_first_of(L"\r\n");
        const auto line = source.substr(0, end);
        const auto storage = PlainLine(line);
        const auto plain = TrimTitle(storage);
        if (HasTitleText(plain) && !IsTitleAnnotation(plain)) {
            // Grey localized lines are commonly player advice. Keep a grey
            // line as a fallback when it is the only readable line.
            const bool advice = line.starts_with(L"\u00FFc5") || line.starts_with(L"\uE07E5") ||
                                line.starts_with(L"\u00FFcK") || line.starts_with(L"\uE07EK");
            if (!advice || title.empty()) title = line;
            if (!localizationOrder && !advice) break;
        }
        if (end == std::wstring_view::npos) break;
        source.remove_prefix(end + 1);
    }
    return title;
}

inline uint32_t ItemTitleColor(std::wstring_view line, uint32_t fallback) {
    uint32_t current = fallback;
    uint32_t bestColor = fallback;
    size_t bestLength = 0;
    for (const auto& span : ReadColorSpans(line, current)) {
        const auto length = static_cast<size_t>(std::count_if(span.text.begin(), span.text.end(),
            [](wchar_t ch) { return IsCharAlphaNumericW(ch) != 0; }));
        if (length > bestLength) {
            bestLength = length;
            bestColor = span.color;
        }
    }
    return bestColor;
}

struct NamedRow {
    uint32_t code{};
    std::string key;
    uint16_t setIndex{UINT16_MAX};
};
struct ItemTextIds {
    uint16_t name{};
    uint16_t description{};
    uint16_t secondaryDescription{};
};

inline uint32_t NormalizeItemCode(uint32_t code) noexcept {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const auto byte = (code >> shift) & 0xff;
        if (byte == ' ' || byte == 0) {
            if (!shift) return 0;
            const auto prefixMask = (uint32_t{1} << shift) - 1;
            return (code & prefixMask) | (0x20202020u & ~prefixMask);
        }
    }
    return code;
}

inline std::unordered_map<uint32_t, ItemTextIds> ReadItemTextIds(const D2RL::DataTables::TableView& table) {
    // Active compiled Items layout. These are the resolved string-ID fields
    // for namestr and the two attached descriptions, not the text-file keys.
    constexpr uint32_t rowSize = 448;
    constexpr size_t codeOffset = 0x80, nameOffset = 0xfc;
    constexpr size_t descriptionOffset = 0xb6, secondDescriptionOffset = 0xb8;
    if (!table.rows || table.rowSize != rowSize || table.rowCount > 65536) return {};
    std::unordered_map<uint32_t, ItemTextIds> texts;
    texts.reserve(table.rowCount);
    const auto* rows = static_cast<const unsigned char*>(table.rows);
    for (size_t i = 0; i < table.rowCount; ++i) {
        const auto* row = rows + i * rowSize;
        uint32_t code{};
        std::memcpy(&code, row + codeOffset, sizeof(code));
        code = NormalizeItemCode(code);
        if (!code) continue;
        ItemTextIds fields;
        std::memcpy(&fields.name, row + nameOffset, sizeof(fields.name));
        std::memcpy(&fields.description, row + descriptionOffset, sizeof(fields.description));
        std::memcpy(&fields.secondaryDescription, row + secondDescriptionOffset,
                    sizeof(fields.secondaryDescription));
        texts.try_emplace(code, fields);
    }
    // Validate the code column with ordinary items before using this layout.
    if (!texts.contains(D2RL::Items::MakeItemCode("hp1")) ||
        !texts.contains(D2RL::Items::MakeItemCode("cm1"))) return {};
    return texts;
}

struct NameCatalog {
    std::vector<NamedRow> sets, uniques;
    std::vector<uint16_t> setStringIds;
    std::vector<std::string> affixes;
    std::unordered_map<uint32_t, ItemTextIds> itemTextIds;
};
inline std::atomic<std::shared_ptr<const NameCatalog>> catalog;
inline std::atomic_bool catalogQueued{};

inline std::vector<NamedRow> ReadNamedRows(const D2RL::PluginContext* context,
                                          const D2RL::DataTableServiceV1& tables,
                                          D2RL::DataTables::TableId id, uint32_t expectedSize) {
    using namespace D2RL::DataTables;
    TableView table{};
    table.structSize = TableViewSize;
    if (tables.getTable(context, Bank::Rotw, id, &table) != Result::Success ||
        !table.rows || table.rowCount > 65536 || table.rowSize != expectedSize) return {};
    std::vector<NamedRow> names(table.rowCount);
    const auto* bytes = static_cast<const char*>(table.rows);
    for (uint32_t i = 0; i < table.rowCount; ++i) {
        const char* row = bytes + static_cast<size_t>(i) * table.rowSize;
        // D2R 3.3.93847 compiled SetItems and UniqueItems reserved bytes precede the key.
        const char* name = row + 2;
        const auto end = std::find(name, name + 38, '\0');
        if (end == name || end == name + 38 ||
            std::any_of(name, end, [](char c) { return static_cast<unsigned char>(c) < 32; })) continue;
        std::memcpy(&names[i].code, row + 40, sizeof(uint32_t));
        names[i].key.assign(name, end);
        if (id == TableId::SetItems) std::memcpy(&names[i].setIndex, row + 48, sizeof(uint16_t));
    }
    return names;
}

inline std::vector<uint16_t> ReadSetStringIds(const D2RL::PluginContext* context,
                                             const D2RL::DataTableServiceV1& tables) {
    using namespace D2RL::DataTables;
    constexpr uint32_t runtimeRowSize = 0x160;
    constexpr uint32_t compiledRowSize = 300;
    TableView table{};
    table.structSize = TableViewSize;
    if (tables.getTable(context, Bank::Rotw, TableId::Sets, &table) != Result::Success ||
        !table.rows || table.rowCount > UINT16_MAX ||
        (table.rowSize != runtimeRowSize && table.rowSize != compiledRowSize)) return {};
    std::vector<uint16_t> ids(table.rowCount, UINT16_MAX);
    const auto* rows = static_cast<const char*>(table.rows);
    for (size_t i = 0; i < ids.size(); ++i) {
        // The live SDK rows are wider than the serialized records. Both
        // begin with the set index and its localized-string ID.
        const auto* row = rows + i * table.rowSize;
        uint16_t index{};
        std::memcpy(&index, row, sizeof(index));
        if (i == index) std::memcpy(&ids[i], row + 2, sizeof(uint16_t));
    }
    return ids;
}

inline std::vector<std::string> ReadMagicAffixKeys(const D2RL::PluginContext* context,
                                                   const D2RL::DataTableServiceV1& tables) {
    using namespace D2RL::DataTables;
    TableView table{};
    table.structSize = TableViewSize;
    // Native affix IDs are one-based indexes in this combined table.
    constexpr uint32_t rowSize = 140;
    constexpr size_t keyCapacity = 32;
    if (tables.getTable(context, Bank::Rotw, TableId::MagicAffixes, &table) != Result::Success ||
        !table.rows || table.rowCount > 65536 || table.rowSize != rowSize) return {};
    std::vector<std::string> keys(table.rowCount);
    const auto* bytes = static_cast<const char*>(table.rows);
    for (size_t i = 0; i < keys.size(); ++i) {
        const char* key = bytes + i * rowSize;
        const char* end = std::find(key, key + keyCapacity, '\0');
        if (end == key + keyCapacity ||
            std::any_of(key, end, [](char ch) { return static_cast<unsigned char>(ch) < 32; })) continue;
        keys[i].assign(key, end);
    }
    return keys;
}

inline void __cdecl PopulateNameCatalog(const D2RL::PluginContext* context, void*) noexcept {
    try {
        using namespace D2RL;
        const DataTableServiceV1* tables{};
        if (context->QueryService(ServiceId::DataTable, 1, &tables) == ServiceQueryResult::Success &&
            tables && tables->serviceSize >= DataTableServiceV1RequiredSize && tables->getTable) {
            auto names = std::make_shared<NameCatalog>();
            names->sets = ReadNamedRows(context,*tables,DataTables::TableId::SetItems,460);
            names->setStringIds = ReadSetStringIds(context, *tables);
            const auto validSetIds = std::count_if(names->setStringIds.begin(), names->setStringIds.end(),
                [](uint16_t id) { return id != UINT16_MAX && id != 0; });
            const auto linkedParts = std::count_if(names->sets.begin(), names->sets.end(), [&](const NamedRow& row) {
                return row.setIndex < names->setStringIds.size() &&
                    names->setStringIds[row.setIndex] != UINT16_MAX && names->setStringIds[row.setIndex] != 0;
            });
            if (!names->sets.empty()) {
                char status[148]{};
                std::snprintf(status, sizeof(status), "Stash search sets: loaded=%td linked parts=%td/%zu",
                    validSetIds, linkedParts, names->sets.size());
                context->LogInfo(status);
            }
            names->uniques = ReadNamedRows(context,*tables,DataTables::TableId::UniqueItems,348);
            names->affixes = ReadMagicAffixKeys(context, *tables);
            DataTables::TableView items{};
            items.structSize = DataTables::TableViewSize;
            if (tables->getTable(context, DataTables::Bank::Rotw, DataTables::TableId::Items, &items) ==
                DataTables::Result::Success) names->itemTextIds = ReadItemTextIds(items);
            if (!names->itemTextIds.empty()) {
                // Verify the namestr column as well as the code column before
                // trusting a row from a different game build.
                const auto strings = FindNameReader(context);
                bool namestrVerified = strings.read && strings.readId;
                for (const auto* key : {"hp1", "cm1"}) {
                    if (!namestrVerified) break;
                    const auto code = D2RL::Items::MakeItemCode(key[0], key[1], key[2]);
                    const auto id = names->itemTextIds.at(code).name;
                    const auto byId = ReadLocalizedString([&](char* out, uint32_t cap, uint32_t* need) {
                        return strings.readId(context, id, out, cap, need);
                    });
                    namestrVerified = !byId.empty() && byId == LocalizeKey(context, strings, key);
                }
                if (!namestrVerified) names->itemTextIds.clear();
            }
            if (!names->sets.empty() || !names->uniques.empty() || !names->affixes.empty() ||
                !names->itemTextIds.empty())
                catalog.store(std::move(names));
        }
    } catch (...) {}
    catalogQueued = false;
}

inline void QueueNameCatalog(const D2RL::PluginContext* context) noexcept {
    if (catalog.load() || catalogQueued.exchange(true)) return;
    const D2RL::ThreadServiceV1* threads{};
    if (context->QueryService(D2RL::ServiceId::Thread,1,&threads) != D2RL::ServiceQueryResult::Success ||
        !threads || threads->serviceSize < D2RL::ThreadServiceV1Size || !threads->runOnGameThread ||
        threads->runOnGameThread(context,PopulateNameCatalog,nullptr) != D2RL::Threads::Result::Success)
        catalogQueued = false;
}

inline const NamedRow* FindNamedRecord(const NameCatalog* data, const D2RL::Items::ItemInfo& item) {
    if (!data || item.qualityRecordId < 0) return nullptr;
    using D2RL::Items::Quality;
    const auto* names = item.quality == Quality::Set ? &data->sets :
                        item.quality == Quality::Unique ? &data->uniques : nullptr;
    const auto index = static_cast<size_t>(item.qualityRecordId);
    if (!names || index >= names->size()) return nullptr;
    const auto& row = (*names)[index];
    return row.key.empty() ? nullptr : &row;
}

inline const NamedRow* FindNamedRow(const NameCatalog* data, const D2RL::Items::ItemInfo& item) {
    const auto* row = FindNamedRecord(data, item);
    return row && NormalizeItemCode(row->code) == NormalizeItemCode(item.code) ? row : nullptr;
}

inline bool HasExactItemTitle(std::wstring_view raw, std::wstring_view localized) {
    const auto expected = TitleKey(localized);
    if (expected.empty()) return false;
    while (!raw.empty()) {
        const auto end = raw.find(L'\n');
        if (TitleKey(raw.substr(0, end)) == expected) return true;
        if (end == std::wstring_view::npos) break;
        raw.remove_prefix(end + 1);
    }
    return false;
}

inline constexpr std::wstring_view queryWhitespace = L" \t\r\n\u3000";

inline std::vector<std::wstring_view> SearchWords(std::wstring_view query) {
    std::vector<std::wstring_view> words;
    auto start = query.find_first_not_of(queryWhitespace);
    while (start != std::wstring_view::npos) {
        const auto end = query.find_first_of(queryWhitespace, start);
        words.push_back(query.substr(start, end - start));
        if (end == std::wstring_view::npos) break;
        start = query.find_first_not_of(queryWhitespace, end);
    }
    return words;
}

inline bool HasChinese(std::wstring_view text) {
    return std::any_of(text.begin(), text.end(), [](wchar_t ch) { return ch >= 0x3400 && ch <= 0x9FFF; });
}

inline std::wstring CompactName(std::wstring_view text) {
    std::wstring compact(text);
    std::erase_if(compact, [](wchar_t ch) { return queryWhitespace.find(ch) != std::wstring_view::npos; });
    return compact;
}

inline bool HasGeneratedTitle(const D2RL::Items::ItemInfo& item) noexcept {
    using namespace D2RL::Items;
    return item.structSize >= offsetof(ItemInfo, stateFlags) + sizeof(item.stateFlags) &&
           item.handle && item.runtimeId && (item.stateFlags & ItemStateIdentified) &&
           (item.quality == Quality::Rare || item.quality == Quality::Crafted);
}

inline bool MayBeRuneword(const D2RL::Items::ItemInfo& item) noexcept {
    using D2RL::Items::Quality;
    return item.structSize >= offsetof(D2RL::Items::ItemInfo, prefixIds) && item.handle && item.runtimeId &&
        item.socketCount &&
        (item.quality == Quality::Normal || item.quality == Quality::Superior);
}

// getItemTooltip can append attributes and the other members of a set.
// The base line identifies the end of the current item's name block.
inline std::wstring_view TooltipHeader(std::wstring_view text, std::wstring_view base) {
    const auto baseKey = TitleKey(base);
    size_t offset = 0, lastHeader = 0;
    bool sawBase = false;
    while (offset < text.size()) {
        const auto end = text.find(L'\n', offset);
        const auto line = text.substr(offset, end == std::wstring_view::npos ? end : end - offset);
        const auto key = TitleKey(line);
        if (sawBase && !key.empty() && HasTitleText(key)) break;
        if (!baseKey.empty() && key == baseKey) sawBase = true;
        lastHeader = end == std::wstring_view::npos ? text.size() : end;
        if (end == std::wstring_view::npos) break;
        offset = end + 1;
    }
    if (sawBase) return text.substr(0, lastHeader);
    // Without the base as an anchor, use only the first display title.
    return ItemTitleLine(text, false);
}

struct RunewordDisplayNames {
    std::wstring primary;
    std::wstring alternate;
    std::wstring_view block;
};

inline bool IsLatinRunewordName(std::wstring_view text) {
    bool hasLetter = false;
    for (const auto ch : text) {
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z') ||
            (ch >= 0x00C0 && ch <= 0x024F && IsCharAlphaW(ch))) {
            hasLetter = true;
        } else if (IsCharAlphaW(ch)) {
            return false;
        }
    }
    return hasLetter;
}

inline bool MatchesRunewordLanguage(std::wstring_view name, StashUi::Language language) {
    using StashUi::Language;
    if (language == Language::English) return IsLatinRunewordName(name);
    if (language == Language::SimplifiedChinese || language == Language::TraditionalChinese)
        return HasChinese(name) &&
            std::none_of(name.begin(), name.end(), [](wchar_t ch) { return ch >= 0x3040 && ch <= 0x30FF; });
    return std::any_of(name.begin(), name.end(), [language](wchar_t ch) {
        switch (language) {
        case Language::Japanese: return (ch >= 0x3040 && ch <= 0x30FF) || (ch >= 0x3400 && ch <= 0x9FFF);
        case Language::Korean: return ch >= 0xAC00 && ch <= 0xD7A3;
        case Language::Russian: return ch >= 0x0400 && ch <= 0x052F;
        default: return false;
        }
    });
}

inline RunewordDisplayNames ReadRunewordDisplayNames(std::wstring_view tooltip, std::wstring_view base,
                                                     uint32_t socketCount, StashUi::Language language,
                                                     std::wstring_view knownTitle = {}) {
    const auto baseName = TitleKey(AdaptiveTitle(base));
    if (baseName.empty() || socketCount < 2) return {};

    struct Line {
        std::wstring text;
        uint32_t color{};
        size_t offset{}, length{};
    };
    std::vector<Line> lines;
    uint32_t color = 0xFFFFFF;
    for (size_t offset = 0; offset < tooltip.size();) {
        const auto end = tooltip.find(L'\n', offset);
        const auto source = tooltip.substr(offset, end == std::wstring_view::npos ? end : end - offset);
        auto plain = PlainLine(source);
        const auto text = TrimTitle(plain);
        if (!text.empty())
            lines.push_back({std::wstring(text), ItemTitleColor(source, color), offset, source.size()});
        for (size_t i = 0; i < source.size(); ++i) {
            if (const auto token = ColorTokenLength(source, i)) {
                color = TooltipColor(source[i + token - 1], color);
                i += token - 1;
            }
        }
        if (end == std::wstring_view::npos) break;
        offset = end + 1;
    }

    const auto isBoundary = [](const Line& line) {
        const std::wstring_view text = line.text;
        return line.color == TooltipColor(L'5', 0) || line.color == TooltipColor(L'K', 0) ||
            IsTitleAnnotation(text) || text.starts_with(L"[") ||
            text.find_first_of(L":：，。!?！？") != std::wstring_view::npos ||
            text.ends_with(L")") || text.ends_with(L"）");
    };
    const auto isGold = [](const Line& line) { return line.color == TooltipColor(L'4', 0); };
    const auto known = TitleKey(knownTitle);
    for (size_t i = 0; i < lines.size(); ++i) {
        if (TitleKey(AdaptiveTitle(lines[i].text)) != baseName) continue;

        // Native tooltips can be supplied in the reverse of the visual draw
        // order. The rune sequence identifies which side contains the names.
        for (const int direction : {-1, 1}) {
            const auto at = [&](int distance) -> const Line* {
                const auto index = static_cast<ptrdiff_t>(i) + direction * distance;
                return index >= 0 && static_cast<size_t>(index) < lines.size()
                    ? &lines[static_cast<size_t>(index)] : nullptr;
            };
            const auto* sequence = at(-1);
            const std::wstring_view runes = sequence ? std::wstring_view(sequence->text) : std::wstring_view{};
            const bool quoted = runes.size() > 2 &&
                ((runes.front() == L'\'' && runes.back() == L'\'') ||
                 (runes.front() == L'‘' && runes.back() == L'’') ||
                 (runes.front() == L'"' && runes.back() == L'"'));
            const auto* first = at(1);
            if (!first || isBoundary(*first)) continue;
            const auto& nearest = *first;
            const auto* next = at(2);
            const auto* boundary = at(3);
            // The native name can omit the rune sequence yet append item advice.
            // Keep the names next to the base and stop at the first annotation.
            const bool shortNameBlock = !sequence && !known.empty() && next &&
                (!boundary || isBoundary(*boundary));
            if (!quoted && !shortNameBlock) continue;

            uint32_t numbered = 0;
            for (size_t token = runes.find(L"(#"); token != std::wstring_view::npos;
                 token = runes.find(L"(#", token + 2)) {
                const auto digit = token + 2;
                const auto close = runes.find_first_not_of(L"0123456789", digit);
                if (close != std::wstring_view::npos && close > digit && runes[close] == L')') ++numbered;
            }
            if (!shortNameBlock && (numbered ? numbered != socketCount : !isGold(nearest))) continue;

            auto name = TitleKey(AdaptiveTitle(nearest.text));
            if (!HasTitleText(name)) continue;
            auto alternate = next && !isBoundary(*next) ? TitleKey(AdaptiveTitle(next->text)) : std::wstring{};
            if (!HasTitleText(alternate)) alternate.clear();
            if (shortNameBlock && (alternate.empty() || (known != name && known != alternate))) continue;
            if (!alternate.empty() && (alternate == name ||
                IsLatinRunewordName(alternate) == IsLatinRunewordName(name) ||
                !(shortNameBlock || (isGold(*next) && isGold(nearest)) ||
                  (numbered && boundary && isBoundary(*boundary))))) continue;

            const auto* last = alternate.empty() ? &nearest : next;
            const auto* outside = alternate.empty() ? next : boundary;
            if (outside && isBoundary(*outside)) last = outside;
            const auto& anchor = sequence ? *sequence : lines[i];
            const auto start = std::min(anchor.offset, last->offset);
            const auto end = std::max(anchor.offset + anchor.length, last->offset + last->length);
            if (MatchesRunewordLanguage(alternate, language) && !MatchesRunewordLanguage(name, language))
                std::swap(name, alternate);
            return {std::move(name), std::move(alternate), tooltip.substr(start, end - start)};
        }
    }
    return {};
}

inline std::wstring ParseGeneratedTitle(std::wstring_view raw, std::wstring_view base, uint32_t level,
                                        bool runeword = false) {
    const auto baseName = TitleKey(base);
    const auto levelSuffix = L"(" + std::to_wstring(level) + L")";
    const auto wideLevelSuffix = L"（" + std::to_wstring(level) + L"）";
    std::wstring best;
    int bestScore = 0;
    bool tied = false;
    while (!raw.empty()) {
        const auto end = raw.find_first_of(L"\r\n");
        const auto source = raw.substr(0, end);
        auto line = TitleKey(source);
        const bool hasLevel = level && (line.ends_with(levelSuffix) || line.ends_with(wideLevelSuffix));
        if (hasLevel) {
            line.resize(line.size() - levelSuffix.size());
            line = std::wstring(TrimTitle(line));
        }
        if (HasTitleText(line) && !IsTitleAnnotation(line) && line != baseName) {
            if (!baseName.empty() && line.starts_with(baseName) && line.size() > baseName.size() &&
                line[baseName.size()] == L' ') {
                line = std::wstring(TrimTitle(std::wstring_view(line).substr(baseName.size())));
                if (line.starts_with(L"[")) {
                    const auto close = line.find(L']');
                    if (close != std::wstring::npos && close <= 5)
                        line = std::wstring(TrimTitle(std::wstring_view(line).substr(close + 1)));
                }
            }
            if (!line.empty()) {
                const auto color = ItemTitleColor(source, 0xFFFFFF);
                const bool advice = color == TooltipColor(L'5', 0) || color == TooltipColor(L'K', 0);
                const bool gold = color == TooltipColor(L'4', 0);
                const int score = (advice ? 1 : 4) + (runeword && gold ? 4 : 0) +
                    static_cast<int>(HasChinese(baseName) == HasChinese(line)) + (hasLevel && !advice && !runeword ? 2 : 0);
                if (score > bestScore) {
                    best = std::move(line);
                    bestScore = score;
                    tied = false;
                } else if (score == bestScore && best != line) {
                    tied = true;
                }
            }
        }
        if (end == std::wstring_view::npos) break;
        raw.remove_prefix(end + 1);
    }
    return tied || bestScore < 4 ? std::wstring{} : best;
}

inline std::wstring OriginalTitle(std::wstring_view generated, std::wstring_view named,
                                 std::wstring_view tooltip, std::wstring_view base, std::wstring_view title) {
    if (!generated.empty()) return std::wstring(generated);
    std::wstring text;
    if (!named.empty()) text = named;
    else if (!tooltip.empty() && TitleKey(tooltip) != TitleKey(base)) text = tooltip;
    else if (!title.empty() && TitleKey(title) != TitleKey(ItemTitleLine(base, true))) text = title;
    if (text.empty()) return std::wstring(base);
    const auto key = TitleKey(ItemTitleLine(base, true));
    if (!key.empty()) {
        const auto plain = PlainLine(text);
        if (!ContainsName(plain, key)) text.append(L"\n").append(base);
    }
    return text;
}

struct GeneratedTitle {
    D2RL::Items::ItemInfo item{};
    std::wstring name;
    bool runeword{};
    uint64_t checkedAt{};
    std::wstring raw;

    bool Matches(const D2RL::Items::ItemInfo& other) const noexcept {
        return item.runtimeId == other.runtimeId && item.classId == other.classId &&
               item.itemSeed == other.itemSeed && item.generationSeed == other.generationSeed &&
               item.itemLevel == other.itemLevel && item.quality == other.quality &&
               item.stateFlags == other.stateFlags && item.socketCount == other.socketCount &&
               item.socketedItemCount == other.socketedItemCount;
    }
};

using GeneratedTitleMap = std::unordered_map<D2RL::ItemHandle, GeneratedTitle>;

struct GeneratedTitles {
    D2RL::PlayerHandle player{};
    GeneratedTitleMap entries;
};

inline std::atomic<std::shared_ptr<const GeneratedTitles>> generatedTitles;
inline std::atomic_uint64_t generatedTitleRevision{};

struct Collection {
    NameReader strings;
    std::wstring_view query;
    std::unordered_map<uint32_t, std::wstring> names;
    std::map<std::tuple<bool, uint32_t, std::wstring, std::wstring, uint64_t>, Row> matches;
    ReadTooltip tooltipReader = nullptr;
    bool failed = false;
    std::unordered_map<uint32_t, std::wstring> affixNames;
    std::vector<std::wstring_view> words = SearchWords(query);
    const GeneratedTitleMap* generated = nullptr;
    std::unordered_map<uint16_t, std::wstring> setNames;
    std::wstring_view extraSymbols;
    std::unordered_map<uint16_t, std::wstring> itemStrings;
    std::unordered_map<uint32_t, std::wstring> itemCategories;
};

inline std::wstring_view ResolveItemString(const D2RL::PluginContext* context, Collection& collection,
                                           uint16_t id) {
    if (!collection.strings.readId || id == 0 || id == UINT16_MAX) return {};
    auto [found, inserted] = collection.itemStrings.try_emplace(id);
    if (inserted) {
        found->second = ReadLocalizedString([&](char* out, uint32_t capacity, uint32_t* required) {
            return collection.strings.readId(context, id, out, capacity, required);
        });
    }
    return found->second;
}

// A single short phrase enclosed in stars is a category marker in the
// attached description. Full sentences, recipes and numeric modifiers stay
// outside this search path. Ambiguous descriptions contribute no category.
inline std::wstring ItemDescriptionCategory(std::wstring_view description) {
    while (!description.empty()) {
        const auto end = description.find_first_of(L"\r\n");
        const auto storage = PlainLine(description.substr(0, end));
        auto line = TrimTitle(storage);
        if (line.size() >= 3 && (line.front() == L'★' || line.front() == L'☆') &&
            line.back() == line.front()) {
            const auto star = line.front();
            while (!line.empty() && line.front() == star) line.remove_prefix(1);
            while (!line.empty() && line.back() == star) line.remove_suffix(1);
            line = TrimTitle(line);
            // Free-form descriptions can also frame short recommendations
            // in stars. Only the requested category is recognized here.
            if (line == L"宠物卡" || line == L"寵物卡" || line == L"Pet Card")
                return std::wstring(line);
        }
        if (end == std::wstring_view::npos) break;
        description.remove_prefix(end + 1);
    }
    return {};
}

inline std::wstring_view ResolveSetName(const D2RL::PluginContext* context, const NameCatalog& names,
                                        const NamedRow& row, Collection& collection) {
    if (!collection.strings.readId || row.setIndex >= names.setStringIds.size()) return {};
    const auto stringId = names.setStringIds[row.setIndex];
    if (stringId == 0 || stringId == UINT16_MAX) return {};
    auto [entry, fresh] = collection.setNames.try_emplace(stringId);
    if (fresh) {
        const auto raw = ReadLocalizedString([&](char* text, uint32_t capacity, uint32_t* required) {
            return collection.strings.readId(context, stringId, text, capacity, required);
        });
        entry->second = SplitSearchDisplayName(ItemTitleLine(raw, true)).text;
    }
    return entry->second;
}

struct ItemAffixNames {
    std::array<std::wstring_view, 3> prefixes{};
    std::array<std::wstring_view, 3> suffixes{};
};

inline ItemAffixNames ResolveItemAffixes(const D2RL::PluginContext* context, const NameCatalog& names,
                                         const D2RL::Items::ItemInfo& item, Collection& collection) {
    if (item.structSize < offsetof(D2RL::Items::ItemInfo, suffixIds) + sizeof(item.suffixIds) ||
        names.affixes.empty()) return {};
    const auto affix = [&](uint32_t id) -> std::wstring_view {
        if (!id || id > names.affixes.size() || names.affixes[id - 1].empty()) return {};
        auto [entry, fresh] = collection.affixNames.try_emplace(id);
        if (fresh) {
            const auto localized = LocalizeKey(context, collection.strings, names.affixes[id - 1].c_str());
            entry->second = SplitSearchDisplayName(ItemTitleLine(localized, true)).text;
        }
        return entry->second;
    };

    ItemAffixNames result;
    for (size_t i = 0; i < result.prefixes.size(); ++i) {
        result.prefixes[i] = affix(item.prefixIds[i]);
        result.suffixes[i] = affix(item.suffixIds[i]);
    }
    return result;
}

inline std::wstring MagicItemTitle(const ItemAffixNames& affixes, std::wstring_view baseTitle) {
    const auto prefix = affixes.prefixes.front();
    const auto suffix = affixes.suffixes.front();
    if (prefix.empty() && suffix.empty()) return {};
    auto base = SplitSearchDisplayName(baseTitle);
    const auto plain = PlainLine(baseTitle);
    const auto form = FindNameForm(plain).form;
    const auto trimmed = TrimTitle(SelectNameForm(plain, form));
    if (!form.empty()) base.text = trimmed;
    if (!trimmed.empty() && IsModItemGlyph(trimmed.front())) {
        auto count = trimmed.find_first_not_of(L"¹²³", 1);
        if (count == std::wstring_view::npos) count = trimmed.size();
        base.glyph.assign(trimmed.substr(0, count));
        base.text = AdaptiveTitle(trimmed.substr(count));
    }
    if (base.text.empty()) return {};
    std::wstring title = base.glyph;
    const auto append = [&](std::wstring_view part) {
        if (part.empty()) return;
        if (title.size() != base.glyph.size()) title.push_back(L' ');
        title.append(part);
    };
    if (base.glyph.size() > 1 || (!base.glyph.empty() && base.glyph.front() >= 0x3131)) title.push_back(L' ');
    append(SelectNameForm(prefix, form));
    const auto suffixText = SelectNameForm(suffix, form);
    const bool suffixBeforeBase = HasChinese(suffixText);
    if (suffixBeforeBase) append(suffixText);
    append(base.text);
    if (!suffixBeforeBase) append(suffixText);
    return title;
}

inline std::wstring ReadCurrentItemTitle(const D2RL::Items::ItemInfo& item);

inline D2RL::Inventory::IterationAction __cdecl CollectItem(
        const D2RL::PluginContext* context, const D2RL::Items::ItemInfo* item,
        void* data) noexcept {
    using D2RL::Inventory::IterationAction;
    using D2RL::Items::ItemContainer;
    if (!item) {
        return IterationAction::Continue;
    }
    const bool shared = item->container == ItemContainer::SharedStash;
    if ((!shared && item->container != ItemContainer::PersonalStash) ||
        (shared && item->sharedStashPage == UINT32_MAX)) {
        return IterationAction::Continue;
    }

    auto& collection = *static_cast<Collection*>(data);
    if (collection.words.empty()) return IterationAction::Continue;
    const auto query = collection.words.size() == 1 ? collection.words.front() : collection.query;
    try {
        const auto names = catalog.load();
        const auto* namedRow = FindNamedRow(names.get(), *item);
        const ItemTextIds* itemText = nullptr;
        const auto code = NormalizeItemCode(item->code);
        if (names) {
            const auto text = names->itemTextIds.find(code);
            if (text != names->itemTextIds.end()) itemText = &text->second;
        }
        auto [entry, inserted] = collection.names.try_emplace(item->code);
        if (inserted) entry->second = LookupName(context, collection.strings, item->code);
        const auto mappedBase = itemText ? ResolveItemString(context, collection, itemText->name) : std::wstring_view{};
        std::wstring fallbackBase;
        // Some older loader builds cannot expose an active Items table.
        // Limit this fallback to the independently verified MOD family.
        const uint32_t firstSkill = D2RL::Items::MakeItemCode("K01");
        const uint32_t lastSkill = D2RL::Items::MakeItemCode("K06");
        if (mappedBase.empty() && namedRow && namedRow->key.starts_with("Skilljew ") &&
            code >= firstSkill && code <= lastSkill && ((code ^ firstSkill) & 0xffff) == 0) {
            fallbackBase = LocalizeKey(context, collection.strings, "K01");
        }
        const auto resolvedBase = !TrimTitle(PlainLine(mappedBase)).empty() ? mappedBase :
            !fallbackBase.empty() ? std::wstring_view(fallbackBase) : std::wstring_view(entry->second);
        auto [category, newCategory] = collection.itemCategories.try_emplace(code);
        if (newCategory && itemText) {
            category->second = ItemDescriptionCategory(ResolveItemString(context, collection, itemText->description));
            if (category->second.empty()) {
                category->second = ItemDescriptionCategory(
                    ResolveItemString(context, collection, itemText->secondaryDescription));
            }
        }
        std::wstring fallbackCategory;
        if (category->second.empty() && code == D2RL::Items::MakeItemCode("e01") &&
            namedRow && namedRow->key == "dog_pet") {
            fallbackCategory = ItemDescriptionCategory(LocalizeKey(context, collection.strings, "chongwuka"));
        }
        auto preview = ReadItemText(context, collection.tooltipReader, item->handle);
        auto named = namedRow ? LocalizeKey(context, collection.strings, namedRow->key.c_str()) : std::wstring{};
        std::wstring upgradedTitle;
        if (!namedRow && item->quality == D2RL::Items::Quality::Unique) {
            if (const auto* record = FindNamedRecord(names.get(), *item)) {
                auto localized = LocalizeKey(context, collection.strings, record->key.c_str());
                const auto candidate = ItemTitleLine(localized, true);
                if (!candidate.empty()) {
                    upgradedTitle = ReadCurrentItemTitle(*item);
                    if (HasExactItemTitle(upgradedTitle, candidate) || HasExactItemTitle(preview, candidate))
                        named = std::move(localized);
                }
            }
        }
        const auto setName = namedRow && item->quality == D2RL::Items::Quality::Set
            ? ResolveSetName(context, *names, *namedRow, collection) : std::wstring_view{};
        const auto baseTitle = ItemTitleLine(resolvedBase, true);
        const auto namedTitle = ItemTitleLine(named, true);
        const auto tooltipHeader = TooltipHeader(preview, baseTitle);
        const auto tooltipTitle = ItemTitleLine(tooltipHeader, false);
        const auto baseName = TitleKey(baseTitle);
        const auto namedName = TitleKey(namedTitle);
        const auto tooltipName = TitleKey(tooltipTitle);
        std::wstring_view generatedName, generatedRaw;
        bool runeword = false;
        if ((HasGeneratedTitle(*item) || MayBeRuneword(*item)) && collection.generated) {
            const auto title = collection.generated->find(item->handle);
            if (title != collection.generated->end() && title->second.Matches(*item)) {
                generatedName = title->second.name;
                generatedRaw = title->second.raw;
                runeword = title->second.runeword;
            }
        }
        ItemAffixNames affixes;
        if (names) affixes = ResolveItemAffixes(context, *names, *item, collection);
        const auto magicTitle = item->quality == D2RL::Items::Quality::Magic
            ? MagicItemTitle(affixes, baseTitle) : std::wstring{};
        const auto magicName = TitleKey(magicTitle);

        const auto baseDescription = resolvedBase.find_first_of(L"\r\n") != std::wstring::npos
            ? PlainLine(resolvedBase) : std::wstring{};
        const auto oldBase = resolvedBase == entry->second ? std::wstring{} : PlainLine(entry->second);
        const auto matchesCategory = [&](std::wstring_view word) {
            return ContainsName(category->second, word) || ContainsName(fallbackCategory, word);
        };
        const auto namedDescription = named.find_first_of(L"\r\n") != std::wstring::npos
            ? PlainLine(named) : std::wstring{};
        const auto& baseSource = baseDescription.empty() ? baseName : baseDescription;
        const auto& namedSource = namedDescription.empty() ? namedName : namedDescription;
        const auto currentRaw = generatedRaw.empty()
            ? (!upgradedTitle.empty() ? std::move(upgradedTitle) : ReadCurrentItemTitle(*item))
            : std::wstring{};
        const auto nativeRaw = generatedRaw.empty() ? std::wstring_view(currentRaw) : generatedRaw;
        RunewordDisplayNames displayNames;
        if (runeword) {
            const auto language = StashUi::CurrentLanguage();
            displayNames = ReadRunewordDisplayNames(preview, baseTitle, item->socketCount, language);
            if (displayNames.primary.empty())
                displayNames = ReadRunewordDisplayNames(nativeRaw, baseTitle, item->socketCount, language,
                                                        generatedName);
        }
        const auto tooltipSource = PlainLine(tooltipHeader);
        const auto generatedSource = PlainLine(nativeRaw);
        const auto matchesRaw = [&](std::wstring_view word) {
            return ContainsName(tooltipSource, word) || ContainsName(generatedSource, word) ||
                ContainsName(displayNames.primary, word) || ContainsName(displayNames.alternate, word);
        };
        std::wstring_view label;
        if (!magicTitle.empty() && (ContainsName(magicName, query) || ContainsName(baseName, query))) label = magicTitle;
        else if (ContainsName(generatedName, query)) label = generatedName;
        else if (ContainsName(setName, query)) label = namedTitle.empty() ? baseTitle : namedTitle;
        else if (ContainsName(baseName, query)) label = baseTitle;
        else if (ContainsName(namedName, query)) label = namedTitle;
        else if (!namedTitle.empty() && ContainsName(namedSource, query)) label = namedTitle;
        else if (ContainsName(tooltipName, query)) label = tooltipTitle;
        else if (!baseTitle.empty() && ContainsName(baseSource, query)) label = baseTitle;
        const bool rawMatch = matchesRaw(query);
        const bool aliasMatch = matchesCategory(query) || ContainsName(oldBase, query);
        if (label.empty() && (rawMatch || aliasMatch))
            label = !namedTitle.empty() ? namedTitle : !tooltipTitle.empty() ? tooltipTitle : baseTitle;

        const auto containsAffix = [](const auto& names, std::wstring_view word) {
            return std::any_of(names.begin(), names.end(),
                [word](std::wstring_view name) { return ContainsName(name, word); });
        };
        const bool multiple = collection.words.size() > 1;
        if (multiple && label.empty() &&
            !std::all_of(collection.words.begin(), collection.words.end(), [&](std::wstring_view word) {
                return ContainsName(magicName, word) || ContainsName(generatedName, word) || ContainsName(setName, word) ||
                       ContainsName(baseSource, word) || ContainsName(oldBase, word) || matchesCategory(word) ||
                       ContainsName(namedSource, word) || matchesRaw(word) ||
                       containsAffix(affixes.prefixes, word) || containsAffix(affixes.suffixes, word);
            })) return IterationAction::Continue;

        std::array<std::wstring_view, 6> matchedAffixes{};
        size_t matchCount = 0;
        const auto addAffix = [&](std::wstring_view name) {
            const auto end = matchedAffixes.begin() + matchCount;
            if (std::find(matchedAffixes.begin(), end, name) == end) matchedAffixes[matchCount++] = name;
        };
        const auto matchAffixes = [&](const auto& names) {
            for (const auto name : names) {
                if (std::any_of(collection.words.begin(), collection.words.end(),
                    [name](std::wstring_view word) { return ContainsName(name, word); })) addAffix(name);
            }
        };
        matchAffixes(affixes.prefixes);
        matchAffixes(affixes.suffixes);

        // Chinese names can be typed as one phrase, even when the localized
        // prefix and suffix are stored separately by the game.
        if (!multiple && label.empty() && !matchCount && HasChinese(query)) {
            if (!magicName.empty() && ContainsName(CompactName(magicName), query)) label = magicTitle;
            const auto joined = [query](std::wstring_view first, std::wstring_view second) {
                return query.starts_with(first) && query.substr(first.size()) == second;
            };
            for (const auto prefix : affixes.prefixes) {
                if (!label.empty() || matchCount) break;
                if (prefix.empty()) continue;
                for (const auto suffix : affixes.suffixes) {
                    if (suffix.empty()) continue;
                    if (joined(prefix, suffix) || joined(suffix, prefix)) {
                        addAffix(prefix);
                        addAffix(suffix);
                        break;
                    }
                }
            }
        }
        if ((multiple || matchCount) && label.empty()) {
            if (!magicTitle.empty()) label = magicTitle;
            else if (!namedTitle.empty()) label = namedTitle;
            else if (!tooltipTitle.empty()) label = tooltipTitle;
            else label = baseTitle;
        }
        if (!label.empty() || rawMatch || aliasMatch) {
            if (!displayNames.primary.empty()) label = displayNames.primary;
            else if (!generatedName.empty()) label = generatedName;
            else if (!namedName.empty() && namedName != baseName) label = namedTitle;
            else if (!tooltipName.empty() && tooltipName != baseName && magicTitle.empty()) label = tooltipTitle;
            if (!magicTitle.empty() && FindNameForm(label).at != std::wstring_view::npos)
                label = magicTitle;
            const auto primary = TitleKey(label);
            std::wstring typeName;
            if (label != baseTitle && label != magicTitle && primary != baseName && !baseName.empty()) {
                // A missing localized base is represented by its internal item code.
                const auto code = item->code;
                std::wstring codeText;
                for (unsigned i = 0; i < 4; ++i) {
                    const auto ch = static_cast<wchar_t>((code >> (i * 8)) & 0xff);
                    if (!ch || ch == L' ') break;
                    codeText.push_back(ch);
                }
                if (baseName != codeText) {
                    typeName = AdaptiveTitle(baseTitle, collection.extraSymbols);
                    if (!typeName.empty() && typeName.front() >= 0x2500 && typeName.front() <= 0x257F)
                        typeName = baseName;
                }
            }
            const auto page = shared ? item->sharedStashPage : 0;
            const uint64_t id = item->runtimeId;
            const auto quality = QualityColor(runeword ? D2RL::Items::Quality::Unique : item->quality);
            const auto itemColor = ItemTitleColor(namedTitle, ItemTitleColor(tooltipTitle, quality));
            auto display = AdaptiveTitle(label, collection.extraSymbols);
            if (display.empty()) display = AdaptiveTitle(baseTitle, collection.extraSymbols);
            const auto basePlain = PlainLine(baseTitle);
            const auto cleanBase = TrimTitle(basePlain);
            // Prefix old box-font icons as before. NewWang's type keeps its
            // icon on the type side of the separator to avoid duplicating it.
            if (!cleanBase.empty() && (display.empty() || !IsModItemGlyph(display.front())) &&
                cleanBase.front() >= 0x2500 && cleanBase.front() <= 0x257F)
                display.insert(display.begin(), cleanBase.front());
            if (matchCount) {
                const auto visibleName = SplitSearchDisplayName(label).text;
                for (size_t i = 0; i < matchCount; ++i) {
                    const auto affix = SelectNameForm(matchedAffixes[i], FindNameForm(baseTitle).form);
                    if (!affix.empty() && !ContainsName(visibleName, affix)) {
                        display.append(L" · ");
                        display.append(affix);
                    }
                }
            }
            const auto matchedSetName = std::any_of(collection.words.begin(), collection.words.end(),
                [&](std::wstring_view word) { return ContainsName(setName, word); })
                ? std::wstring(setName) : std::wstring{};
            // This badge is generated by the game, so it can be absent from
            // the localized item/type entry even when the native name has it.
            if ((nativeRaw.find(L'\uE037') != std::wstring_view::npos ||
                 tooltipHeader.find(L'\uE037') != std::wstring_view::npos) &&
                display.find(L'\uE037') == std::wstring::npos)
                display.append(L" \uE037");
            auto original = OriginalTitle(nativeRaw, named, tooltipHeader, resolvedBase,
                                         !magicTitle.empty() ? std::wstring_view(magicTitle) : generatedName);
            if (FindNameForm(original).at != std::wstring_view::npos)
                original = magicTitle.empty() ? std::wstring(SelectNameForm(original)) : magicTitle;
            const auto basic = !runeword && (item->quality == D2RL::Items::Quality::Normal ||
                                           item->quality == D2RL::Items::Quality::Inferior);
            const auto ethereal = (item->stateFlags & D2RL::Items::ItemStateEthereal) != 0;
            auto [row, fresh] = collection.matches.try_emplace({shared, page, matchedSetName, display, id},
                Row{shared, page, display, 0, runeword ? quality : ItemTitleColor(label, itemColor),
                    std::move(preview), item->x, item->y, item->runtimeId, item->socketCount, std::move(typeName),
                    matchedSetName, std::move(original), basic, ethereal});
            ++row->second.count;
        }
        return IterationAction::Continue;
    } catch (...) {
        collection.failed = true;
        return IterationAction::Stop;
    }
}

struct InventorySnapshot {
    std::vector<D2RL::Items::ItemInfo> items;
    bool failed = false;
};

inline D2RL::Inventory::IterationAction __cdecl CaptureItem(
        const D2RL::PluginContext*, const D2RL::Items::ItemInfo* item, void* data) noexcept {
    using D2RL::Inventory::IterationAction;
    auto& snapshot = *static_cast<InventorySnapshot*>(data);
    if (item) {
        try {
            snapshot.items.push_back(*item);
        } catch (...) {
            snapshot.failed = true;
            return IterationAction::Stop;
        }
    }
    return IterationAction::Continue;
}

struct GeneratedTitleJob {
    D2RL::PlayerHandle player{};
    uint64_t queuedAt{};
    struct Candidate {
        GeneratedTitle title;
        bool needsAuthoritative{};
    };
    std::vector<Candidate> items;
    size_t clientNames{};
};

inline std::atomic<std::shared_ptr<const GeneratedTitleJob>> generatedTitleJob;

struct NativeTitleBuffer {
    const D2RL::Items::ItemInfo& item;
    std::array<char, 4096> bytes{};
    std::array<char, 4096> description{};
    bool inspected{};
    bool runeword{};
    bool fullDescription{};
};

using NativeItemName = void(__fastcall*)(const void*, char*);
using FindClientUnit = const void*(__fastcall*)(uint32_t, uint32_t);

inline NativeItemName FindNativeItemName() noexcept {
    const auto core = GetModuleHandleW(L"D2RCore.dll");
    return core ? reinterpret_cast<NativeItemName>(GetProcAddress(core, "GetItemName")) : nullptr;
}

inline const void* FindClientTitleUnit(uint32_t id) noexcept {
    const auto fn = reinterpret_cast<FindClientUnit>(StashSearch::g_Native.fnFindClientUnitByIdAndType);
    if (!fn) return nullptr;
    __try { return fn(id, 4); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

inline bool SafeReadNativeItemName(NativeItemName name, const void* unit, char* destination) noexcept {
    if (!name) return false;
    __try {
        name(unit, destination);
        return destination[0] != '\0';
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool CaptureItemTitle(const void* unit, NativeTitleBuffer& output, NativeItemName name) noexcept {
    if (!unit) return false;
    const auto header = static_cast<const uint32_t*>(unit);
    uint32_t type{}, classId{}, runtimeId{};
    if (!StashSearch::SafeReadU32(header, &type) || type != 4 ||
        !StashSearch::SafeReadU32(header + 1, &classId) || classId != output.item.classId ||
        !StashSearch::SafeReadU32(header + 2, &runtimeId) || runtimeId != output.item.runtimeId) return false;
    if (MayBeRuneword(output.item)) {
        const auto address = reinterpret_cast<uintptr_t>(unit);
        uintptr_t itemData{};
        uint32_t flags{};
        if (!StashSearch::SafeReadMemory(address + 0x10, &itemData, sizeof(itemData)) ||
            !itemData || !StashSearch::SafeReadU32(reinterpret_cast<const uint32_t*>(itemData + 0x18), &flags))
            return false;
        output.inspected = true;
        output.runeword = (flags & 0x04000000u) != 0;
        if (!output.runeword) return false;
    }
    bool read = SafeReadNativeItemName(name, unit, output.bytes.data());
    if (StashSearch::g_Native.fnBuildItemFullDescription && (!read || output.runeword)) {
        auto& target = read ? output.description : output.bytes;
        target.fill(0);
        uintptr_t ignored{};
        const bool described = StashSearch::SafeCall_BuildItemDescription(StashSearch::g_Native.fnBuildItemFullDescription,
            reinterpret_cast<uintptr_t>(unit), target.data(), &ignored) && target.front();
        target.back() = '\0';
        if (!described) target.front() = '\0';
        output.fullDescription = !read && described;
        read = read || described;
    }
    output.bytes.back() = '\0';
    return read;
}

inline void __cdecl CaptureNativeTitle(const D2RL::PluginContext*, void* unit, void* data) noexcept {
    auto& output = *static_cast<NativeTitleBuffer*>(data);
    if (!CaptureItemTitle(unit, output, FindNativeItemName())) output.bytes.front() = '\0';
}

inline std::wstring DecodeNativeItemText(std::string_view bytes) {
    std::string utf8;
    utf8.reserve(bytes.size());
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (bytes[i] == static_cast<char>(0xFF) && i + 1 < bytes.size() && bytes[i + 1] == 'c') {
            utf8.append("\xC3\xBF");
        } else {
            utf8.push_back(bytes[i]);
        }
    }
    const auto size = static_cast<int>(utf8.size());
    const auto chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), size, nullptr, 0);
    if (!chars) return {};
    std::wstring wide(chars, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), size, wide.data(), chars);
    return wide;
}

struct PreviewStats {
    bool read{};
    std::wstring text;
};

inline PreviewStats ReadClientPreviewStats(uint32_t id, bool basicItem) {
    using namespace StashSearch;
    if (!id) return {};
    const auto* item = static_cast<const uint32_t*>(FindClientTitleUnit(id));
    uint32_t type{}, runtimeId{};
    if (!item || !SafeReadU32(item, &type) || type != 4 ||
        !SafeReadU32(item + 2, &runtimeId) || runtimeId != id) return {};

    const auto address = reinterpret_cast<uintptr_t>(item);
    std::array<char, 4096> text{};
    const bool readStats = SafeCall_BuildItemStatsString(g_Native.fnBuildItemStatsString, address,
                                                        text.data(), static_cast<int>(text.size()));
    if (readStats) {
        text.back() = '\0';
        auto stats = DecodeNativeItemText(text.data());
        if (!TrimTitle(PlainLine(stats)).empty()) return {true, std::move(stats)};
        if (basicItem && (!text.front() || !stats.empty())) return {true, {}};
    }
    uint32_t slot{};
    uintptr_t player{};
    if (!SafeCall_GetU32NoArg(g_Native.fnGetLocalPlayerSlot, &slot) ||
        !SafeCall_PtrFromU32(g_Native.fnGetLocalPlayerUnit, slot, &player)) return {};
    text.fill(0);
    if (!SafeCall_BuildSocketableStatsString(g_Native.fnBuildSocketableStatsString, player, address,
                                            text.data(), static_cast<int>(text.size()))) return {};
    text.back() = '\0';
    auto stats = DecodeNativeItemText(text.data());
    if (TrimTitle(PlainLine(stats)).empty()) return {};
    return {true, std::move(stats)};
}

inline bool HasEtherealText(std::wstring_view text) {
    constexpr std::wstring_view names[]{L"无形", L"無形", L"Ethereal",
                                        L"イシリアル", L"무형", L"Бесплотный"};
    return std::any_of(std::begin(names), std::end(names), [&](auto name) { return ContainsName(text, name); });
}

inline std::wstring PreviewDisplay(std::wstring_view title, std::wstring_view tooltip,
                                   const PreviewStats& stats, bool ethereal, const StashUi::Strings& labels) {
    std::wstring text(tooltip);
    if (text.empty()) {
        if (stats.read && !title.empty()) text = title;
        if (!text.empty()) text.append(L"\n\uE07E3");
        if (!stats.text.empty()) text += stats.text;
        else text += stats.read ? labels.baseProperties : labels.propertiesUnavailable;
    }
    if (ethereal && !HasEtherealText(PlainLine(text)))
        text.append(L"\n\uE07E3").append(labels.ethereal);
    return text;
}

inline std::wstring ReadCurrentItemTitle(const D2RL::Items::ItemInfo& item) {
    if (!item.runtimeId || !item.handle) return {};
    auto read = FindNativeItemName();
    if (!read) return {};
    const auto* unit = static_cast<const uint32_t*>(FindClientTitleUnit(item.runtimeId));
    uint32_t type{}, classId{}, runtimeId{};
    if (!unit || !StashSearch::SafeReadU32(unit, &type) || type != 4 ||
        !StashSearch::SafeReadU32(unit + 1, &classId) || classId != item.classId ||
        !StashSearch::SafeReadU32(unit + 2, &runtimeId) || runtimeId != item.runtimeId) return {};
    std::array<char, 4096> text{};
    if (!SafeReadNativeItemName(read, unit, text.data())) return {};
    text.back() = '\0';
    return DecodeNativeItemText(text.data());
}

inline std::wstring ReadRawGeneratedTitle(const D2RL::PluginContext* context, const NameReader& strings,
                                          const NativeTitleBuffer& output) {
    if (!output.bytes.front()) return {};
    auto raw = DecodeNativeItemText(output.bytes.data());
    if (!output.fullDescription && !output.description.front()) return raw;
    const auto base = LookupName(context, strings, output.item.code);
    const auto baseTitle = ItemTitleLine(base, true);
    if (output.runeword) {
        const auto extra = output.description.front() ? DecodeNativeItemText(output.description.data()) : std::wstring{};
        const auto text = extra.empty() ? std::wstring_view(raw) : std::wstring_view(extra);
        const auto names = ReadRunewordDisplayNames(text, baseTitle, output.item.socketCount,
                                                   StashUi::CurrentLanguage());
        if (!names.block.empty()) return std::wstring(names.block);
    }
    return output.fullDescription ? std::wstring(TooltipHeader(raw, baseTitle)) : raw;
}

inline std::wstring ResolveGeneratedTitle(const D2RL::PluginContext* context, const NameReader& strings,
                                          const NativeTitleBuffer& output, std::wstring_view raw) {
    const auto base = LookupName(context, strings, output.item.code);
    const auto baseTitle = ItemTitleLine(base, true);
    auto fallback = ParseGeneratedTitle(raw, baseTitle, output.item.itemLevel, output.runeword);
    if (!output.runeword) return fallback;
    auto names = ReadRunewordDisplayNames(raw, baseTitle, output.item.socketCount,
                                          StashUi::CurrentLanguage(), fallback);
    return names.primary.empty() ? std::move(fallback) : std::move(names.primary);
}

inline void __cdecl LoadGeneratedTitles(const D2RL::PluginContext* context, void*) noexcept {
    using namespace D2RL;
    const auto job = generatedTitleJob.load();
    if (!job) return;
    try {
        const InventoryServiceV1* inventory{};
        const ItemServiceV1* items{};
        PlayerHandle player{};
        const auto strings = FindNameReader(context);
        if (strings.read &&
            context->QueryService(ServiceId::Inventory, InventoryServiceV1Version, &inventory) == ServiceQueryResult::Success &&
            inventory && inventory->getLocalPlayer &&
            inventory->getLocalPlayer(context, &player) == Inventory::Result::Success && player == job->player) {
            const bool canEdit = context->QueryService(ServiceId::Item, ItemServiceV1Version, &items) == ServiceQueryResult::Success &&
                HasItemServiceV1Field(items, ItemServiceV1RequiredSize) && items->editNativeItem;
            auto updated = std::make_shared<GeneratedTitles>();
            if (const auto prior = generatedTitles.load(); prior && prior->player == player)
                updated->entries = prior->entries;
            updated->player = player;
            size_t serverUnits = 0, serverText = 0, serverNames = 0;
            bool changed = false;
            for (const auto& candidate : job->items) {
                auto entry = candidate.title;
                if (candidate.needsAuthoritative && canEdit) {
                    NativeTitleBuffer output{entry.item};
                    if (items->editNativeItem(context, entry.item.handle, CaptureNativeTitle, &output) == Items::Result::Success) {
                        ++serverUnits;
                        if (output.bytes.front()) ++serverText;
                        auto raw = ReadRawGeneratedTitle(context, strings, output);
                        auto title = ResolveGeneratedTitle(context, strings, output, raw);
                        if (!title.empty()) {
                            ++serverNames;
                            entry.name = std::move(title);
                        }
                        if (!raw.empty()) entry.raw = std::move(raw);
                        entry.runeword = entry.runeword || output.runeword;
                    }
                }
                const auto previous = updated->entries.find(entry.item.handle);
                changed = changed || previous == updated->entries.end() || !previous->second.Matches(entry.item) ||
                    previous->second.name != entry.name || previous->second.raw != entry.raw ||
                    previous->second.runeword != entry.runeword;
                updated->entries.insert_or_assign(entry.item.handle, std::move(entry));
            }
            const size_t resolved = job->clientNames + serverNames;
            static std::atomic<unsigned> batchesLogged{};
            const auto batch = batchesLogged.fetch_add(1, std::memory_order_relaxed);
            if (batch < 4 || (batch < 12 && resolved != job->items.size())) {
                char message[256]{};
                std::snprintf(message, sizeof(message),
                    "Stash search titles: batch=%zu client=%zu authoritative=%zu text=%zu titles=%zu native=%d",
                    job->items.size(), job->clientNames, serverUnits, serverText, serverNames, FindNativeItemName() != nullptr);
                context->LogInfo(message);
            }
            if (generatedTitleJob.load() == job) {
                generatedTitles.store(std::move(updated));
                if (changed) generatedTitleRevision.fetch_add(1, std::memory_order_release);
            }
        }
    } catch (...) {}
    auto expected = job;
    generatedTitleJob.compare_exchange_strong(expected, {});
}

inline void QueueGeneratedTitles(const D2RL::PluginContext* context, D2RL::PlayerHandle player,
                                 const InventorySnapshot& snapshot, const NameReader& strings,
                                 const GeneratedTitleMap* cached) {
    using namespace D2RL;
    const auto now = GetTickCount64();
    if (const auto pending = generatedTitleJob.load(); pending && now - pending->queuedAt < 2000) return;
    const auto name = FindNativeItemName();
    if (!name && !StashSearch::g_Native.fnBuildItemFullDescription) return;

    constexpr size_t batchSize = 24;
    auto job = std::make_shared<GeneratedTitleJob>();
    job->player = player;
    job->queuedAt = now;
    const auto collect = [&](const auto& item, bool retry) {
        if (!HasGeneratedTitle(item) && !MayBeRuneword(item)) return;
        const GeneratedTitle* previous = nullptr;
        if (cached) {
            const auto found = cached->find(item.handle);
            if (found != cached->end() && found->second.Matches(item)) previous = &found->second;
        }
        if (retry) {
            if (!previous || !MayBeRuneword(item) || !previous->name.empty() ||
                now - previous->checkedAt < 15000) return;
        } else if (previous) {
            return;
        }
        // This runs inside the bank panel draw on the client thread. Items on
        // other shared pages may only be available to the authoritative thread.
        NativeTitleBuffer output{item};
        std::wstring raw, title;
        if (CaptureItemTitle(FindClientTitleUnit(item.runtimeId), output, name)) {
            raw = ReadRawGeneratedTitle(context, strings, output);
            title = ResolveGeneratedTitle(context, strings, output, raw);
        }
        if (!title.empty()) ++job->clientNames;
        const bool fallback = title.empty() && (!output.inspected || output.runeword);
        if (previous) {
            if (title.empty()) title = previous->name;
            if (raw.empty()) raw = previous->raw;
        }
        job->items.push_back({{item, std::move(title), output.runeword || (previous && previous->runeword),
                              now, std::move(raw)}, fallback});
    };
    // Prioritize unseen items over retrying socketed bases and off-page items.
    for (const bool retry : {false, true}) {
        for (const auto& item : snapshot.items) {
            if (job->items.size() == batchSize) break;
            collect(item, retry);
        }
    }
    if (job->items.empty()) return;

    const ThreadServiceV1* threads{};
    if (context->QueryService(ServiceId::Thread, ThreadServiceV1Version, &threads) != ServiceQueryResult::Success ||
        !HasThreadServiceV1Field(threads, ThreadServiceV1RequiredSize) || !threads->runOnGameThread) return;
    generatedTitleJob.store(job);
    if (threads->runOnGameThread(context, LoadGeneratedTitles, nullptr) != Threads::Result::Success) {
        std::shared_ptr<const GeneratedTitleJob> expected = job;
        generatedTitleJob.compare_exchange_strong(expected, {});
    }
}

inline Response Search(const D2RL::PluginContext* context, std::wstring_view query, size_t limit,
                       std::wstring_view extraSymbols = {}) {
    using namespace D2RL;
    const InventoryServiceV1* inventory = nullptr;
    if (!context ||
        context->QueryService(ServiceId::Inventory, InventoryServiceV1Version, &inventory) != ServiceQueryResult::Success ||
        !HasInventoryServiceV1Field(inventory, InventoryServiceV1Size) ||
        !inventory->getLocalPlayer || !inventory->forEachInventoryItem) {
        return {SearchStatus::InventoryService, {}};
    }

    QueueNameCatalog(context);
    const auto strings = FindNameReader(context);
    if (!strings.read) {
        return {SearchStatus::LocalizationService, {}};
    }
    PlayerHandle player{};
    const auto playerStatus = inventory->getLocalPlayer(context, &player);
    if (playerStatus != Inventory::Result::Success || !player) {
        return {SearchStatus::LocalPlayer, {}};
    }

    const Inventory::ItemFilter filter{
        sizeof(Inventory::ItemFilter), 0,
        Items::ContainerBit(Items::ItemContainer::PersonalStash) |
            Items::ContainerBit(Items::ItemContainer::SharedStash),
        0
    };
    Collection collection{strings, query, {}, {}, FindTooltipReader(context), false};
    collection.extraSymbols = extraSymbols;
    InventorySnapshot snapshot;
    if (inventory->forEachInventoryItem(context, player, &filter, CaptureItem, &snapshot) !=
            Inventory::Result::Success || snapshot.failed) {
        return {SearchStatus::Enumeration, {}};
    }
    const auto knownTitles = generatedTitles.load();
    if (knownTitles && knownTitles->player == player) collection.generated = &knownTitles->entries;
    QueueGeneratedTitles(context, player, snapshot, strings, collection.generated);
    for (const auto& item : snapshot.items) {
        if (CollectItem(context, &item, &collection) == Inventory::IterationAction::Stop) {
            return {SearchStatus::Enumeration, {}};
        }
    }

    Response result{SearchStatus::Ready, {}};
    result.rows.reserve(std::min(limit, collection.matches.size()));
    for (auto& [key, row] : collection.matches) {
        if (result.rows.size() == limit) {
            break;
        }
        result.rows.push_back(std::move(row));
    }
    return result;
}

} // namespace OcStashLookup
