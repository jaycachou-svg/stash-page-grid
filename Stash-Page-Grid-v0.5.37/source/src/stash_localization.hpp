#pragma once

#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

namespace StashUi {
enum class Language { English, SimplifiedChinese, TraditionalChinese, Japanese, Korean, Russian, Count };

struct Strings {
    std::wstring_view search, preview, defaultColor, personal, shared, set, unknownName;
    std::array<std::wstring_view, 5> searchStatus;
    std::wstring_view baseProperties, propertiesUnavailable, ethereal;
    const char* deposit;
    const char* description;
};

inline constexpr std::array<Strings, static_cast<size_t>(Language::Count)> translations{{
    {L"Search", L"Preview", L"Default", L"Personal", L"Shared", L"Set", L"Unrecognized item name",
     {L"No matching items", L"Inventory service unavailable", L"Localization service unavailable",
      L"Cannot read local player", L"Cannot enumerate stash items"},
     L"Base properties only", L"Item properties are unavailable", L"Ethereal (Cannot Be Repaired)",
     "Deposit Materials", "Quick shared-stash navigation with page notes, custom colors, and stash search."},
    {L"搜索", L"预览", L"默认", L"个人", L"共享", L"套装", L"名称未识别",
     {L"没有匹配的物品", L"物品栏服务不可用", L"本地化服务不可用", L"无法读取当前角色", L"无法读取仓库物品"},
     L"仅有基础属性", L"无法读取装备属性", L"无形（无法修复）",
     "一键存入材料", "共享仓库翻页格，支持快速跳页、自定义页名与颜色，提供仓库搜索。"},
    {L"搜尋", L"預覽", L"預設", L"個人", L"共享", L"套裝", L"無法辨識物品名稱",
     {L"沒有符合的物品", L"物品欄服務無法使用", L"本地化服務無法使用", L"無法讀取目前角色", L"無法讀取倉庫物品"},
     L"僅有基礎屬性", L"無法讀取裝備屬性", L"無形（無法修復）",
     "快速存入材料", "共享倉庫分頁快捷切換，支援自訂分頁名稱與顏色，並提供倉庫搜尋。"},
    {L"検索", L"プレビュー", L"デフォルト", L"個人", L"共有", L"セット", L"アイテム名を取得できません",
     {L"該当するアイテムがありません", L"所持品サービスを利用できません", L"言語サービスを利用できません",
      L"キャラクター情報を取得できません", L"保管箱のアイテムを取得できません"},
     L"基本性能のみ", L"アイテムの性能を取得できません", L"イシリアル（修理不可能）",
     "素材を収納", "共有保管箱のページ移動、メモと色の設定、アイテム検索ができます。"},
    {L"검색", L"미리 보기", L"기본값", L"개인", L"공유", L"세트", L"아이템 이름을 확인할 수 없습니다",
     {L"일치하는 아이템이 없습니다", L"소지품 서비스를 사용할 수 없습니다", L"언어 서비스를 사용할 수 없습니다",
      L"현재 캐릭터를 읽을 수 없습니다", L"보관함 아이템을 읽을 수 없습니다"},
     L"기본 속성만 있음", L"아이템 속성을 읽을 수 없습니다", L"무형 (수리 불가)",
     "재료 보관", "공유 보관함 페이지 이동, 메모 및 색상 설정, 아이템 검색을 지원합니다."},
    {L"Поиск", L"Предпросмотр", L"По умолчанию", L"Личное", L"Общее", L"Комплект", L"Название предмета неизвестно",
     {L"Предметы не найдены", L"Служба инвентаря недоступна", L"Служба локализации недоступна",
      L"Не удалось получить данные персонажа", L"Не удалось прочитать предметы в тайнике"},
     L"Только базовые свойства", L"Свойства предмета недоступны", L"Бесплотный предмет (нельзя ремонтировать)",
     "Сложить материалы", "Быстрое переключение страниц общего тайника, заметки, выбор цвета и поиск предметов."},
}};

inline const Strings& Text(Language language) noexcept {
    return translations[static_cast<size_t>(language)];
}

inline std::optional<Language> FromCode(std::string_view code) noexcept {
    if (code.size() != 4) return std::nullopt;
    std::array<char, 4> lower{};
    for (size_t i = 0; i < lower.size(); ++i) {
        const char ch = code[i];
        lower[i] = ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
    }
    constexpr std::array<std::string_view, 6> supported{"enus", "zhcn", "zhtw", "jajp", "kokr", "ruru"};
    const std::string_view normalized(lower.data(), lower.size());
    for (size_t i = 0; i < supported.size(); ++i)
        if (normalized == supported[i]) return static_cast<Language>(i);
    return std::nullopt;
}

inline std::string_view Trim(std::string_view value) noexcept {
    constexpr std::string_view spaces = " \t\r\n";
    const auto first = value.find_first_not_of(spaces);
    if (first == std::string_view::npos) return {};
    return value.substr(first, value.find_last_not_of(spaces) - first + 1);
}

inline std::optional<Language> ReadLoaderLanguage(std::istream& input) {
    bool loaderTable = false;
    for (std::string line; std::getline(input, line);) {
        std::string_view text(line);
        if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
        text = Trim(text.substr(0, text.find('#')));
        if (text.starts_with('[')) {
            loaderTable = text == "[d2rloader]";
        } else if (loaderTable) {
            const auto equals = text.find('=');
            if (equals == std::string_view::npos || Trim(text.substr(0, equals)) != "text_locale") continue;
            const auto code = Trim(text.substr(equals + 1));
            if (code.size() >= 2 && code.front() == code.back() && (code.front() == '"' || code.front() == '\''))
                return FromCode(code.substr(1, code.size() - 2));
            return std::nullopt;
        }
    }
    return std::nullopt;
}

inline const std::optional<Language>& ConfiguredLanguage() noexcept {
    static const auto language = []() noexcept -> std::optional<Language> {
        try {
            std::array<wchar_t, 32768> exe{};
            const auto length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
            if (!length || length >= exe.size()) return std::nullopt;
            const auto root = std::filesystem::path(std::wstring_view(exe.data(), length)).parent_path();
            for (const auto* relative : {L"d2rloader/config/d2rloader.toml", L"d2rloader/d2rloader.toml", L"d2rloader.toml"}) {
                std::ifstream file(root / relative, std::ios::binary);
                if (file) return ReadLoaderLanguage(file);
            }
        } catch (...) {
            // The native label lookup can still determine the language after load.
        }
        return std::nullopt;
    }();
    return language;
}

inline std::optional<Language> FromPersonalLabel(std::wstring_view label) noexcept {
    constexpr std::array<std::wstring_view, 6> labels{L"Personal", L"个人", L"個人", L"自分用", L"개인", L"Личный"};
    for (size_t i = 0; i < labels.size(); ++i)
        if (label == labels[i]) return static_cast<Language>(i);
    return std::nullopt;
}

inline std::atomic<Language> nativeLanguage{Language::English};

inline Language CurrentLanguage() noexcept {
    const auto& configured = ConfiguredLanguage();
    return configured ? *configured : nativeLanguage.load(std::memory_order_relaxed);
}

inline const Strings& Text() noexcept { return Text(CurrentLanguage()); }

inline bool UsesSocketRing(Language language) noexcept {
    return language == Language::Japanese || language == Language::Korean || language == Language::Russian;
}

inline bool IsChinese(Language language) noexcept {
    return language == Language::SimplifiedChinese || language == Language::TraditionalChinese;
}

inline int SocketRingDiameter(int rowHeight) noexcept {
    return (std::max)(7, (rowHeight * 57 + 50) / 100);
}

inline int SocketRingGap(int rowHeight) noexcept {
    return (std::max)(3, (rowHeight + 4) / 8);
}

} // namespace StashUi
