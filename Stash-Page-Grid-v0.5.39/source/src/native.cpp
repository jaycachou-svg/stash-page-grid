#include <array>
#include <map>
#include <set>
#include "native.h"
#include "material_deposit_signatures.hpp"
#include <charconv>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <cstdio>

namespace StashSearch {

ResolvedNativePointers g_Native{};

namespace {

constexpr uintptr_t SafeAddRva(uintptr_t base, uintptr_t offset) noexcept {
    return base != 0 && offset <= UINTPTR_MAX - base ? base + offset : 0;
}

// The guard lives outside the C++ callers so SEH never crosses an object with
// a non-trivial destructor. Native faults return false at the ABI boundary.
template<class Operation>
bool GuardNative(Operation&& operation) noexcept {
    __try {
        return operation();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template<class T>
bool ReadValue(const T* location, T* value) noexcept {
    return location && value && GuardNative([&] {
        *value = *location;
        return true;
    });
}

template<class T>
bool WriteValue(T* location, T value) noexcept {
    return location && GuardNative([&] {
        *location = value;
        return true;
    });
}

template<class Result, class... Args>
bool CallNative(uintptr_t address, Result* output, Args... args) noexcept {
    using Target = Result(__fastcall*)(Args...);
    return address && output && GuardNative([&] {
        *output = reinterpret_cast<Target>(address)(args...);
        return true;
    });
}

template<class... Args>
bool CallProcedure(uintptr_t address, Args... args) noexcept {
    using Target = void(__fastcall*)(Args...);
    return address && GuardNative([&] {
        reinterpret_cast<Target>(address)(args...);
        return true;
    });
}

bool VerifyBytesN(uintptr_t base, uintptr_t offset, const void* signature, size_t length) noexcept {
    unsigned char actual[64];
    return signature && length && length <= sizeof(actual) &&
        SafeReadMemory(SafeAddRva(base, offset), actual, length) &&
        std::memcmp(actual, signature, length) == 0;
}

bool VerifyBytes16(uintptr_t base, uintptr_t offset, const void* signature) noexcept {
    return VerifyBytesN(base, offset, signature, 16);
}

bool VerifyBytes32(uintptr_t base, uintptr_t offset, const void* signature) noexcept {
    return VerifyBytesN(base, offset, signature, 32);
}

} // namespace

void ClearResolvedPointers() noexcept {
    g_Native = {};
}

bool SafeReadMemory(uintptr_t address, void* destination, size_t size) noexcept {
    return address && destination && GuardNative([&] {
        std::memcpy(destination, reinterpret_cast<const void*>(address), size);
        return true;
    });
}

bool SafeReadU32(const uint32_t* address, uint32_t* value) noexcept {
    return ReadValue(address, value);
}

bool SafeReadFloat(const float* address, float* value) noexcept {
    return ReadValue(address, value);
}

bool SafeReadU64(const uint64_t* address, uint64_t* value) noexcept {
    return ReadValue(address, value);
}

bool SafeReadU8(const uint8_t* address, uint8_t* value) noexcept {
    return ReadValue(address, value);
}

bool SafeWriteU32(uint32_t* address, uint32_t value) noexcept {
    return WriteValue(address, value);
}

bool SafeWriteU64(uint64_t* address, uint64_t value) noexcept {
    return WriteValue(address, value);
}

bool SafeCopyCStringBounded(const char* text, char* buffer, size_t room, size_t* length) noexcept {
    if (!length) return false;
    *length = 0;
    if (!text || !buffer || room < 2) return false;

    return GuardNative([&] {
        for (size_t at = 0; at < room; ++at) {
            const char character = text[at];
            if (character == '\0') {
                buffer[at] = '\0';
                *length = at;
                return at != 0;
            }
            buffer[at] = character;
        }
        return false;
    });
}

bool SafeCall_GetU32NoArg(uintptr_t target, uint32_t* value) noexcept {
    return CallNative(target, value);
}

bool SafeCall_PtrFromU32(uintptr_t target, uint32_t argument, uintptr_t* value) noexcept {
    return CallNative(target, value, argument);
}

bool SafeCall_PtrFromU32U32(uintptr_t target, uint32_t first, uint32_t second, uintptr_t* value) noexcept {
    return CallNative(target, value, first, second);
}

bool SafeCall_PtrFromPtr(uintptr_t target, uintptr_t argument, uintptr_t* value) noexcept {
    return CallNative(target, value, argument);
}

bool SafeCall_U8FromPtr(uintptr_t target, uintptr_t argument, uint8_t* value) noexcept {
    return CallNative(target, value, argument);
}

bool SafeCall_BoolFromPtr(uintptr_t target, uintptr_t argument, uint8_t* value) noexcept {
    return argument != 0 && CallNative(target, value, argument);
}

bool SafeCall_U64FromPtr(uintptr_t target, uintptr_t argument, uint64_t* value) noexcept {
    return argument != 0 && CallNative(target, value, argument);
}

bool SafeCall_VoidFromPtr(uintptr_t target, void* argument) noexcept {
    return CallProcedure(target, argument);
}

bool SafeCall_VoidFromPtrPtr(uintptr_t target, uintptr_t first, uintptr_t second) noexcept {
    return first && second && CallProcedure(target, first, second);
}

bool SafeCall_FindChild(uintptr_t target, uintptr_t parent, const char* name, uintptr_t* found) noexcept {
    return parent && name && CallNative(target, found, parent, name);
}

bool SafeCall_SelectTab(uintptr_t target, uintptr_t tabs, uint32_t index, uint8_t flags) noexcept {
    return tabs && CallProcedure(target, tabs, index, flags);
}

bool SafeCall_WidgetGetScreenPos(uintptr_t target, uintptr_t widget, int32_t* position) noexcept {
    int32_t* returned = nullptr;
    return widget && position && CallNative(target, &returned, widget, position) && returned == position;
}

bool SafeCall_WidgetGetRect(uintptr_t target, uintptr_t widget, int32_t* rectangle) noexcept {
    return SafeCall_WidgetGetScreenPos(target, widget, rectangle);
}

bool SafeCall_GetGridCellItem(uintptr_t target, uintptr_t grid, const int32_t* coordinate, uintptr_t* item) noexcept {
    return grid && coordinate && CallNative(target, item, grid, coordinate);
}

bool SafeCall_BuildItemDescription(uintptr_t target, uintptr_t item, char* buffer, uintptr_t* result) noexcept {
    return buffer && CallNative(target, result, item, buffer);
}

bool SafeCall_BuildItemStatsString(uintptr_t target, uintptr_t item, char* buffer, int capacity) noexcept {
    struct StatOptions {
        uint64_t value{};
        uint8_t present{};
        uint8_t padding[7]{};
    } options;
    return item && buffer && capacity > 0 &&
        CallProcedure(target, item, buffer, capacity, uint8_t{1}, uintptr_t{0}, uintptr_t{0}, &options);
}

bool SafeCall_BuildSocketableStatsString(uintptr_t target, uintptr_t player, uintptr_t item,
                                       char* buffer, int capacity) noexcept {
    return player && item && buffer && capacity > 0 &&
        CallProcedure(target, player, item, buffer, capacity);
}

bool SafeCall_InitTextStyle(uintptr_t target, void* style, uint32_t font, const float* color) noexcept {
    uintptr_t result = 0;
    return style && color && CallNative(target, &result, style, font, color) && result != 0;
}

bool SafeCall_MeasureStyledText(uintptr_t target, const char* text, const void* style, float scale,
                               const IntRect* bounds, uint32_t* width, uint32_t* height) noexcept {
    if (!text || !style || !bounds || !width || !height || !std::isfinite(scale) || scale <= 0) {
        return false;
    }
    uint64_t dimensions = 0;
    if (!CallNative(target, &dimensions, text, style, scale, bounds) ||
        (dimensions & 0x8000000080000000ULL) != 0) {
        return false;
    }
    *width = static_cast<uint32_t>(dimensions);
    *height = static_cast<uint32_t>(dimensions >> 32);
    return true;
}

bool SafeCall_DrawStyledText(uintptr_t target, const char* text, const IntRect* bounds,
                            const void* style, float scale) noexcept {
    return text && bounds && style && std::isfinite(scale) && scale > 0 &&
        CallProcedure(target, text, bounds, style, scale);
}

bool SafeCall_DrawFilledRect(uintptr_t target, int left, int top, int right, int bottom,
                            const float* color) noexcept {
    return color && CallProcedure(target, left, top, right, bottom, color, 1);
}

bool SafeCall_GetLocalizedStringByKey(uintptr_t target, const void* query, const char** text) noexcept {
    std::array<int64_t, 2> key{};
    return text && SafeReadMemory(reinterpret_cast<uintptr_t>(query), key.data(), sizeof(key)) &&
        key.front() != 0 && key.back() > 0 && CallNative(target, text, query) && *text;
}

// 0x10500: Verifies all 25 expected native byte signatures in D2R.exe

namespace {
char CompatibilityFailure[192]{};
constexpr uintptr_t LegacyDescriptionBridgeRva=0x3E2B560;
constexpr uint8_t LegacyDescriptionBridgeBytes[]{0xFF,0x25,0xCA,0xF6,0xFF,0xFF,0xFF,0x25,0xCC,0xF6,0xFF,0xFF,0xFF,0x25,0xCE,0xF6};
auto ResolveDescriptionBridge(uintptr_t exeBase) noexcept -> uintptr_t {
 // Independently guarded compatibility profiles; no unchecked pointer fallback.
 if(VerifyBytes16(exeBase,Rva::BuildItemFullDescription,kBytes_BuildItemFullDescription_3E2B634)
   && VerifyBytesN(exeBase,Rva::GetLocalizedStringById,kBytes_GetLocalizedStringById_3E2B730,sizeof(kBytes_GetLocalizedStringById_3E2B730)))
   return SafeAddRva(exeBase,Rva::BuildItemFullDescription);
 if(VerifyBytesN(exeBase,LegacyDescriptionBridgeRva,LegacyDescriptionBridgeBytes,sizeof(LegacyDescriptionBridgeBytes)))
   return SafeAddRva(exeBase,LegacyDescriptionBridgeRva);
 return 0;
}
}
auto NativeCompatibilityFailureReason() noexcept -> const char* {return CompatibilityFailure;}
auto VerifyD2RExecutableSignatures(uintptr_t exeBase) noexcept -> bool {
 CompatibilityFailure[0]=0;
 if(!exeBase){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"missing native compatibility image base");return false;}
 if(!(VerifyBytesN(exeBase, Rva::BankPanelDraw, kBytes_BankPanelDraw_23AA60, sizeof(kBytes_BankPanelDraw_23AA60)))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: BankPanelDraw (RVA 0x%llX)",static_cast<unsigned long long>(Rva::BankPanelDraw));return false;}
 if(!(VerifyBytes16(exeBase, Rva::GetLocalPlayerSlot, kBytes_GetLocalPlayerSlot_08B2D0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: GetLocalPlayerSlot (RVA 0x%llX)",static_cast<unsigned long long>(Rva::GetLocalPlayerSlot));return false;}
 if(!(VerifyBytes16(exeBase, Rva::GetLocalPlayerUnit, kBytes_GetLocalPlayerUnit_09A480))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: GetLocalPlayerUnit (RVA 0x%llX)",static_cast<unsigned long long>(Rva::GetLocalPlayerUnit));return false;}
 if(!(VerifyBytes16(exeBase, Rva::FindClientUnitByIdAndType, kBytes_FindClientUnitByIdAndType_09A5D0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: FindClientUnitByIdAndType (RVA 0x%llX)",static_cast<unsigned long long>(Rva::FindClientUnitByIdAndType));return false;}
 if(!(VerifyBytes16(exeBase, Rva::GetUnitInventory, kBytes_GetUnitInventory_34A360))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: GetUnitInventory (RVA 0x%llX)",static_cast<unsigned long long>(Rva::GetUnitInventory));return false;}
 if(!(VerifyBytes16(exeBase, Rva::InventoryGetFirstItem, kBytes_InventoryGetFirstItem_388C10))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: InventoryGetFirstItem (RVA 0x%llX)",static_cast<unsigned long long>(Rva::InventoryGetFirstItem));return false;}
 if(!(VerifyBytes16(exeBase, Rva::ItemGetNextInventoryItem, kBytes_ItemGetNextInventoryItem_38ABA0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: ItemGetNextInventoryItem (RVA 0x%llX)",static_cast<unsigned long long>(Rva::ItemGetNextInventoryItem));return false;}
 if(!(VerifyBytes16(exeBase, Rva::GetDataTables, kBytes_GetDataTables_300A90))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: GetDataTables (RVA 0x%llX)",static_cast<unsigned long long>(Rva::GetDataTables));return false;}
 if(!(VerifyBytes32(exeBase, Rva::InventoryGridGetItems, kBytes_InventoryGridGetItems_2C49F0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: InventoryGridGetItems (RVA 0x%llX)",static_cast<unsigned long long>(Rva::InventoryGridGetItems));return false;}
 if(!(VerifyBytes16(exeBase, Rva::WidgetFindChild, kBytes_WidgetFindChild_855C90))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: WidgetFindChild (RVA 0x%llX)",static_cast<unsigned long long>(Rva::WidgetFindChild));return false;}
 if(!(VerifyBytes16(exeBase, Rva::BankPanelGetSelectedTab, kBytes_BankPanelGetSelectedTab_23AF50))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: BankPanelGetSelectedTab (RVA 0x%llX)",static_cast<unsigned long long>(Rva::BankPanelGetSelectedTab));return false;}
 if(!(VerifyBytes16(exeBase, Rva::TabBarSelectTab, kBytes_TabBarSelectTab_878FB0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: TabBarSelectTab (RVA 0x%llX)",static_cast<unsigned long long>(Rva::TabBarSelectTab));return false;}
 if(!(VerifyBytes16(exeBase, Rva::BankPanelGetSharedPageCount, kBytes_GetSharedStashPageCount_23B060))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: BankPanelGetSharedPageCount (RVA 0x%llX)",static_cast<unsigned long long>(Rva::BankPanelGetSharedPageCount));return false;}
 if(!(VerifyBytes16(exeBase, Rva::BankPanelIsShowingPrevSeason, kBytes_IsShowingPrevSeason_23B910))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: BankPanelIsShowingPrevSeason (RVA 0x%llX)",static_cast<unsigned long long>(Rva::BankPanelIsShowingPrevSeason));return false;}
 if(!(VerifyBytes16(exeBase, Rva::BankPanelGetSelectedRecord, kBytes_GetSelectedSharedRecord_23AD80))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: BankPanelGetSelectedRecord (RVA 0x%llX)",static_cast<unsigned long long>(Rva::BankPanelGetSelectedRecord));return false;}
 if(!(VerifyBytes16(exeBase, Rva::BankPanelUpdateActiveView, kBytes_UpdateActiveStashView_23E630))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: BankPanelUpdateActiveView (RVA 0x%llX)",static_cast<unsigned long long>(Rva::BankPanelUpdateActiveView));return false;}
 if(!(VerifyBytes16(exeBase, Rva::WidgetGetScreenPos, kBytes_WidgetGetScreenPos_8562F0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: WidgetGetScreenPos (RVA 0x%llX)",static_cast<unsigned long long>(Rva::WidgetGetScreenPos));return false;}
 if(!(VerifyBytes16(exeBase, Rva::WidgetGetSize, kBytes_WidgetGetSize_8562A0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: WidgetGetSize (RVA 0x%llX)",static_cast<unsigned long long>(Rva::WidgetGetSize));return false;}
 if(!(VerifyBytes32(exeBase, Rva::InitTextStyle, kBytes_InitTextStyle_86D1B0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: InitTextStyle (RVA 0x%llX)",static_cast<unsigned long long>(Rva::InitTextStyle));return false;}
 if(!(VerifyBytes32(exeBase, Rva::DrawStyledText, kBytes_DrawStyledText_902E20))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: DrawStyledText (RVA 0x%llX)",static_cast<unsigned long long>(Rva::DrawStyledText));return false;}
 if(!(VerifyBytes32(exeBase, Rva::MeasureStyledText, kBytes_MeasureStyledText_903CD0))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: MeasureStyledText (RVA 0x%llX)",static_cast<unsigned long long>(Rva::MeasureStyledText));return false;}
 if(!(VerifyBytes32(exeBase, Rva::DrawFilledRect, kBytes_DrawFilledRect_657B90))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: DrawFilledRect (RVA 0x%llX)",static_cast<unsigned long long>(Rva::DrawFilledRect));return false;}
 if(!(VerifyBytesN(exeBase, Rva::TextStyleCallSite, kBytes_TextStyleCallSite_86D489, sizeof(kBytes_TextStyleCallSite_86D489)))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: TextStyleCallSite (RVA 0x%llX)",static_cast<unsigned long long>(Rva::TextStyleCallSite));return false;}
 if(!(VerifyBytesN(exeBase, Rva::DrawTextCallSite, kBytes_DrawTextCallSite_888B8D, sizeof(kBytes_DrawTextCallSite_888B8D)))){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: DrawTextCallSite (RVA 0x%llX)",static_cast<unsigned long long>(Rva::DrawTextCallSite));return false;}
 if(!VerifyBytes32(exeBase,Rva::NativeSharedPageStep,kBytes_NativeSharedPageStep_23A730)){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"native guard failed: NativeSharedPageStep (RVA 0x23A730)");return false;}
 if(!ResolveDescriptionBridge(exeBase)){std::snprintf(CompatibilityFailure,sizeof(CompatibilityFailure),"neither legacy-1.10.8 nor current description bridge matches");return false;}
 return true;
}

bool ResolveNativePointers(uintptr_t image, HMODULE core) noexcept {
    if (!core || !VerifyD2RExecutableSignatures(image)) return false;

    struct Binding {
        uintptr_t ResolvedNativePointers::*field;
        uintptr_t rva;
    };
    static constexpr Binding required[] = {
        { &ResolvedNativePointers::fnBankPanelGetSelectedTab, Rva::BankPanelGetSelectedTab },
        { &ResolvedNativePointers::fnBankPanelGetSharedCount, Rva::BankPanelGetSharedPageCount },
        { &ResolvedNativePointers::fnBankPanelIsPrevSeason, Rva::BankPanelIsShowingPrevSeason },
        { &ResolvedNativePointers::fnBankPanelGetSelectedRecord, Rva::BankPanelGetSelectedRecord },
        { &ResolvedNativePointers::fnBankPanelUpdateActiveView, Rva::BankPanelUpdateActiveView },
        { &ResolvedNativePointers::fnNativeSharedPageStep, Rva::NativeSharedPageStep },
        { &ResolvedNativePointers::fnTabBarSelectTab, Rva::TabBarSelectTab },
        { &ResolvedNativePointers::fnWidgetFindChild, Rva::WidgetFindChild },
        { &ResolvedNativePointers::fnWidgetGetScreenPos, Rva::WidgetGetScreenPos },
        { &ResolvedNativePointers::fnWidgetGetSize, Rva::WidgetGetSize },
        { &ResolvedNativePointers::fnGetLocalPlayerSlot, Rva::GetLocalPlayerSlot },
        { &ResolvedNativePointers::fnGetLocalPlayerUnit, Rva::GetLocalPlayerUnit },
        { &ResolvedNativePointers::fnFindClientUnitByIdAndType, Rva::FindClientUnitByIdAndType },
        { &ResolvedNativePointers::fnGetUnitInventory, Rva::GetUnitInventory },
        { &ResolvedNativePointers::fnInventoryGetFirstItem, Rva::InventoryGetFirstItem },
        { &ResolvedNativePointers::fnItemGetNextInventoryItem, Rva::ItemGetNextInventoryItem },
        { &ResolvedNativePointers::fnItemGetLocationPage, Rva::ItemGetLocationPage },
        { &ResolvedNativePointers::fnGetDataTables, Rva::GetDataTables },
        { &ResolvedNativePointers::fnInventoryGridGetItems, Rva::InventoryGridGetItems },
        { &ResolvedNativePointers::fnGetLocalizedStringByKey, Rva::GetLocalizedStringByKey },
        { &ResolvedNativePointers::fnInitTextStyle, Rva::InitTextStyle },
        { &ResolvedNativePointers::fnDrawStyledText, Rva::DrawStyledText },
        { &ResolvedNativePointers::fnMeasureStyledText, Rva::MeasureStyledText },
        { &ResolvedNativePointers::fnDrawFilledRect, Rva::DrawFilledRect },
    };
    ResolvedNativePointers resolved{};
    resolved.exeBase = image;
    resolved.d2rCoreModule = core;
    resolved.originalBankPanelDraw = g_Native.originalBankPanelDraw;
    for (const Binding& entry : required) {
        resolved.*(entry.field) = SafeAddRva(image, entry.rva);
    }
    resolved.fnBuildItemFullDescription = ResolveDescriptionBridge(image);
    if (resolved.fnBuildItemFullDescription == SafeAddRva(image, Rva::BuildItemFullDescription)) {
        resolved.fnGetLocalizedStringById = SafeAddRva(image, Rva::GetLocalizedStringById);
    }
    const auto optional = [&](uintptr_t offset, const auto& bytes, uintptr_t guardedOffset) {
        return VerifyBytesN(image, guardedOffset, std::data(bytes), std::size(bytes))
            ? SafeAddRva(image, offset) : 0;
    };
    using namespace MaterialDepositNative::Signatures;
    resolved.fnFindTopLevelPanel = optional(FindTopLevelPanelRva, FindTopLevelPanelExpected, FindTopLevelPanelRva);
    resolved.fnBuildItemStatsString =
        optional(Rva::BuildItemStatsString, kBytes_BuildItemStatsString_2DA0E0, Rva::BuildItemStatsString);
    resolved.fnBuildSocketableStatsString =
        optional(Rva::BuildSocketableStatsString, kBytes_BuildSocketableStatsString_2DA310, Rva::BuildSocketableStatsString);
    resolved.fnGetUnitStat = optional(Rva::GetUnitStat, kBytes_GetUnitStatTail_2F502A, Rva::GetUnitStat + 10);
    g_Native = resolved;
    return true;
}

namespace {

std::wstring DecodeWindowsString(std::string_view bytes, UINT page, DWORD flags) {
    if (bytes.empty()) return {};
    const int length = static_cast<int>(std::min(bytes.size(), static_cast<size_t>(INT_MAX)));
    const int count = MultiByteToWideChar(page, flags, bytes.data(), length, nullptr, 0);
    std::wstring converted(count > 0 ? static_cast<size_t>(count) : 0, L'\0');
    if (count > 0 && MultiByteToWideChar(page, flags, bytes.data(), length, converted.data(), count) != count) {
        converted.clear();
    }
    return converted;
}

} // namespace

std::wstring Utf8ToWideWithAcpFallback(std::string_view text) {
    auto utf16 = DecodeWindowsString(text, CP_UTF8, MB_ERR_INVALID_CHARS);
    return utf16.empty() ? DecodeWindowsString(text, CP_ACP, 0) : std::move(utf16);
}

std::wstring Utf8ToWideStrict(const char* text) {
    return text ? DecodeWindowsString(text, CP_UTF8, MB_ERR_INVALID_CHARS) : std::wstring{};
}

bool WideToUtf8Strict(std::wstring_view text, std::string& utf8) {
    utf8.clear();
    if (text.empty()) return true;
    const int length = static_cast<int>(std::min(text.size(), static_cast<size_t>(INT_MAX)));
    const auto convert = [&](char* target, int room) {
        return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length,
                                   target, room, nullptr, nullptr);
    };
    const int required = convert(nullptr, 0);
    if (required < 1) return false;
    utf8.resize(static_cast<size_t>(required));
    if (convert(utf8.data(), required) != required) {
        utf8.clear();
        return false;
    }
    return true;
}

std::wstring NormalizeWideTooltipLine(std::wstring_view text) {
    std::wstring normalized;
    bool separate = false;
    for (size_t i = 0; i < text.size();) {
        const auto tail = text.substr(i);
        if (tail.front() == L'*') break;
        const size_t codePrefix = tail.starts_with(L"\x00FF" L"c") ? 2 :
            (tail.starts_with(L"\x00C3\x00BF" L"c") ? 3 : 0);
        if (codePrefix != 0 && codePrefix < tail.size()) {
            i += codePrefix + 1;
            continue;
        }
        const wchar_t character = text[i++];
        if (std::iswspace(character)) {
            separate = !normalized.empty();
            continue;
        }
        if (separate) normalized += L' ';
        normalized += character;
        separate = false;
    }
    return normalized;
}

SlashPageCommand ParseSlashPageCommand(std::wstring_view input) noexcept {
    constexpr std::wstring_view whitespace = L" \t\n\v\f\r";
    const size_t start = input.find_first_not_of(whitespace);
    if (start == input.npos || input[start] != L'/') return {};
    const size_t end = input.find_last_not_of(whitespace);
    if (start == end) return {SlashCommandState::MissingNumber, 0};

    uint64_t page = 0;
    for (wchar_t symbol : input.substr(start + 1, end - start)) {
        if (symbol < L'0' || symbol > L'9') return {SlashCommandState::InvalidNumber, 0};
        const auto digit = static_cast<uint64_t>(symbol - L'0');
        if (page > (UINT64_MAX - digit) / 10) return {SlashCommandState::InvalidNumber, 0};
        page = page * 10 + digit;
    }
    return page ? SlashPageCommand{SlashCommandState::ValidPage, page}
                : SlashPageCommand{SlashCommandState::InvalidNumber, 0};
}

std::wstring FormatSlashPagePrompt(const SlashPageCommand& command) {
    if (command.state == SlashCommandState::ValidPage) {
        return L"Press Enter to jump to shared page " + std::to_wstring(command.pageNumber);
    }
    if (command.state == SlashCommandState::MissingNumber) return L"Enter shared page number";
    if (command.state == SlashCommandState::InvalidNumber) return L"Invalid page number";
    return {};
}

void AdjustDropdownSelectionAndScroll(size_t count, size_t capacity, size_t desired,
                                      size_t& selected, size_t& firstVisible) noexcept {
    if (!count) {
        firstVisible = selected = 0;
        return;
    }
    const size_t visible = std::min(count, capacity ? capacity : kMaxDropdownVisibleRows);
    selected = std::min(desired, count - 1);
    const size_t earliest = selected < visible ? 0 : selected + 1 - visible;
    const size_t latest = std::min(selected, count - visible);
    firstVisible = std::clamp(firstVisible, earliest, latest);
}

bool LookupLocalizedString(const char* key, size_t length, std::wstring& output) {
    if (!key || !length) return false;
    struct NativeKey {
        const char* text;
        size_t length;
    } request{key, length};

    const char* raw = nullptr;
    char copied[256];
    size_t bytes = 0;
    if (!SafeCall_GetLocalizedStringByKey(g_Native.fnGetLocalizedStringByKey, &request, &raw) ||
        !SafeCopyCStringBounded(raw, copied, sizeof(copied), &bytes)) {
        return false;
    }
    std::wstring normalized = NormalizeWideTooltipLine(
        DecodeWindowsString(std::string_view(copied, bytes), CP_UTF8, MB_ERR_INVALID_CHARS));
    if (normalized.empty()) return false;
    output.swap(normalized);
    return true;
}

bool MeasureNativeText(std::wstring_view text, const IntRect& bounds, const void* style,
                       float scale, uint32_t* width, uint32_t* height) {
    std::string utf8;
    return WideToUtf8Strict(text, utf8) &&
        SafeCall_MeasureStyledText(g_Native.fnMeasureStyledText, utf8.c_str(), style, scale, &bounds, width, height);
}

bool DrawNativeText(std::wstring_view text, const IntRect& bounds, const void* style, float scale) {
    std::string utf8;
    return WideToUtf8Strict(text, utf8) &&
        SafeCall_DrawStyledText(g_Native.fnDrawStyledText, utf8.c_str(), &bounds, style, scale);
}

namespace {

bool NativeRectCanDraw(const IntRect& rect, const Color4f& color) noexcept {
    return rect.IsValid() && !(color.a <= 0) &&
        rect.x <= INT_MAX - rect.width && rect.y <= INT_MAX - rect.height;
}

} // namespace

void DrawFilledRect(const IntRect& rect, const Color4f& color) noexcept {
    if (NativeRectCanDraw(rect, color)) {
        const uintptr_t target = g_Native.fnDrawFilledRect;
        SafeCall_DrawFilledRect(target, rect.x, rect.y, rect.x + rect.width, rect.y + rect.height, &color.r);
    }
}

void DrawRectBorder(const IntRect& rect, const Color4f& color, int thickness) noexcept {
    if (thickness < 1 || !NativeRectCanDraw(rect, color)) return;
    const int width = rect.width, height = rect.height;
    const int x = rect.x, y = rect.y;
    const int line = std::min({width, height, thickness});
    const IntRect sides[] = {
        {x, y, width, line}, {x, y + height - line, width, line},
        {x, y, line, height}, {x + width - line, y, line, height},
    };
    for (const auto& side : sides) DrawFilledRect(side, color);
}

int ScaleBorderThickness(int thickness, float scale) noexcept {
    const double pixels = static_cast<double>(thickness) * scale;
    if (!std::isfinite(pixels)) return INT_MAX;
    return static_cast<int>(std::clamp(std::round(pixels), 1.0, static_cast<double>(INT_MAX)));
}

bool ScalePositiveCoord(int coordinate, float scale, int* output) noexcept {
    const double distance = static_cast<double>(coordinate) * scale;
    if (!output || !(distance > 0 && distance <= INT_MAX)) return false;
    const double pixels = std::round(distance);
    if (pixels < 1) return false;
    *output = static_cast<int>(pixels);
    return true;
}

bool ScalePositiveDimension(int size, float scale, int* output) noexcept {
    return size > 0 && scale > 0 && ScalePositiveCoord(size, scale, output);
}

namespace {

template<class Char>
std::basic_string_view<Char> TrimConfigSpace(std::basic_string_view<Char> line) noexcept {
    const auto space = [](Char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    while (!line.empty() && space(line.front())) line.remove_prefix(1);
    while (!line.empty() && space(line.back())) line.remove_suffix(1);
    return line;
}

std::string_view TrimAscii(std::string_view line) noexcept {
    return TrimConfigSpace(line);
}

std::wstring TrimAndClampTabName(std::wstring_view name) {
    return std::wstring(TrimConfigSpace(name));
}

size_t CloseTomlQuote(std::string_view literal) noexcept {
    const char delimiter = literal.front();
    const bool escape = delimiter == '"';
    for (size_t i = 1; i < literal.size(); ++i) {
        if (literal[i] == delimiter) return i;
        if (escape && literal[i] == '\\') ++i;
    }
    return literal.npos;
}

size_t FindTomlCommentStart(std::string_view line) noexcept {
    for (size_t i = 0; i < line.size(); ++i) {
        switch (line[i]) {
        case '#': return i;
        case '"': case '\'': {
            const auto close = CloseTomlQuote(line.substr(i));
            if (close == line.npos) return line.npos;
            i += close;
            break;
        }
        default: break;
        }
    }
    return line.npos;
}

std::wstring ParseTomlStringValue(std::string_view value) {
    value = TrimAscii(value);
    if (value.size() < 2 || value.front() != value.back() ||
        (value.front() != '"' && value.front() != '\'')) {
        return TrimAndClampTabName(Utf8ToWideWithAcpFallback(value));
    }
    const auto content = value.substr(1, value.size() - 2);
    if (value.front() == '\'') return TrimAndClampTabName(Utf8ToWideWithAcpFallback(content));

    std::string decoded;
    decoded.reserve(content.size());
    for (size_t i = 0; i < content.size(); ++i) {
        if (content[i] != '\\' || i + 1 == content.size()) {
            decoded += content[i];
            continue;
        }
        const auto next = content[++i];
        if (next == 'n' || next == 'r') continue;
        decoded += next == 't' ? ' ' : next;
    }
    return TrimAndClampTabName(Utf8ToWideWithAcpFallback(decoded));
}

std::wstring ParseSearchExtraSymbols(std::string_view array) {
    array = TrimAscii(array);
    if (array.size() < 2 || array.front() != '[' || array.back() != ']') return {};
    array = TrimAscii(array.substr(1, array.size() - 2));
    std::wstring result;
    while (!array.empty()) {
        if (array.front() != '"' && array.front() != '\'') return {};
        const auto close = CloseTomlQuote(array);
        if (close == array.npos) return {};
        result += ParseTomlStringValue(array.substr(0, close + 1));
        array = TrimAscii(array.substr(close + 1));
        if (array.empty()) return result;
        if (array.front() != ',') return {};
        array = TrimAscii(array.substr(1));
    }
    return result;
}

std::string FormatTomlQuotedString(std::wstring_view input) {
    std::string source;
    std::string result(1, '"');
    if (WideToUtf8Strict(input, source)) {
        for (const auto ch : source) {
            const auto byte = static_cast<unsigned char>(ch);
            if (byte < 0x20 || byte == 0x7f) continue;
            if (ch == '"' || ch == '\\') result += '\\';
            result += ch;
        }
    }
    result += '"';
    return result;
}

bool ParseSharedTabKeyOneBased(std::string_view key, uint64_t* index) noexcept {
    constexpr std::string_view prefix = "tab_";
    if (!index || !key.starts_with(prefix)) return false;
    key.remove_prefix(prefix.size());
    if (key.empty() || key.size() > 4) return false;
    unsigned page = 0;
    const auto read = std::from_chars(key.data(), key.data() + key.size(), page);
    if (read.ec != std::errc{} || read.ptr != key.data() + key.size() || page == 0 || page > 512)
        return false;
    *index = page - 1;
    return true;
}

bool ParseTabColorKey(std::string_view key, bool* personal, uint64_t* index) noexcept {
    constexpr std::string_view suffix = "_color";
    if (!personal || !index || !key.ends_with(suffix)) return false;
    key.remove_suffix(suffix.size());
    *personal = key == "tab_personal";
    if (!*personal) return ParseSharedTabKeyOneBased(key, index);
    *index = 0;
    return true;
}

// Accepts "#RRGGBB", "RRGGBB" or 'RRGGBB'. Returns 0 for anything unparsable,
// which doubles as "default colour" (pure black is not a palette entry).
auto ParseTabColorValue(std::string_view rawVal) -> uint32_t {
	std::string_view v = TrimAscii(rawVal);
	if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\''))) {
		v = v.substr(1, v.size() - 2);
	}
	if (!v.empty() && v.front() == '#') {
		v.remove_prefix(1);
	}
	if (v.size() != 6) {
		return 0;
	}
	uint32_t value = 0;
	for (char c : v) {
		uint32_t digit = 0;
		if (c >= '0' && c <= '9') {
			digit = static_cast<uint32_t>(c - '0');
		} else if (c >= 'a' && c <= 'f') {
			digit = static_cast<uint32_t>(c - 'a' + 10);
		} else if (c >= 'A' && c <= 'F') {
			digit = static_cast<uint32_t>(c - 'A' + 10);
		} else {
			return 0;
		}
		value = (value << 4) | digit;
	}
	return value;
}

auto FormatTabColorValue(uint32_t rgb) -> std::string {
	char buf[16]{};
	std::snprintf(
		buf,
		sizeof(buf),
		"\"#%02X%02X%02X\"",
		static_cast<unsigned>((rgb >> 16) & 0xFFu),
		static_cast<unsigned>((rgb >> 8) & 0xFFu),
		static_cast<unsigned>(rgb & 0xFFu));
	return buf;
}

} // namespace

namespace {
constexpr size_t kNotes = 0, kColors = 1, kOutside = 2;
constexpr std::string_view kMetadataTables[] = {"[stash_notes]", "[stash_colors]"};

struct PageMetadataKey {
    size_t group = kOutside;
    uint64_t page = 0; // 0 denotes the personal tab; shared pages start at 1.
};

auto MetadataTable(std::string_view line) -> size_t {
    for (size_t i = 0; i < kOutside; ++i) {
        if (line == kMetadataTables[i]) return i;
    }
    return kOutside;
}

auto MetadataKey(std::string_view key) -> PageMetadataKey {
    uint64_t index = 0;
    bool personal = false;
    if (ParseTabColorKey(key, &personal, &index)) return {kColors, personal ? 0 : index + 1};
    if (key == "tab_personal") return {kNotes, 0};
    if (ParseSharedTabKeyOneBased(key, &index)) return {kNotes, index + 1};
    return {};
}

auto MetadataKeyName(size_t group, uint64_t page) -> std::string {
    std::string key = page == 0 ? "tab_personal" : "tab_" + std::to_string(page);
    if (group == kColors) key += "_color";
    return key;
}
} // namespace

// Parses `tab_flyout_expanded`, `tab_personal`, and `tab_<N>` custom names from the plugin TOML configuration
auto ParseStashSearchConfig(std::string_view tomlText, bool defaultExpanded) -> StashSearchConfig {
    StashSearchConfig cfg{};
    cfg.tabFlyoutExpanded = defaultExpanded;
    constexpr std::string_view utf8Bom = "\xef\xbb\xbf";
    if (tomlText.starts_with(utf8Bom)) tomlText.remove_prefix(utf8Bom.size());
    size_t table = kOutside;
    int glowCycleMs = 0;
    std::set<uint64_t> groupedKeys[kOutside];
	for (size_t cursor = 0; cursor < tomlText.size();) {
		const size_t           newline = tomlText.find('\n', cursor);
		const size_t           end     = (newline == std::string_view::npos) ? tomlText.size() : newline;
		std::string_view       line    = tomlText.substr(cursor, end - cursor);
		const size_t           commentPos = FindTomlCommentStart(line);
		const std::string_view logical    = TrimAscii(line.substr(0, commentPos));
		if (!logical.empty() && logical.front() == '[') table = MetadataTable(logical);
        if (!logical.empty() && logical.front() != '[') {
			const size_t eqPos = logical.find('=');
			if (eqPos != std::string_view::npos) {
				const std::string_view key = TrimAscii(logical.substr(0, eqPos));
				const std::string_view val = TrimAscii(logical.substr(eqPos + 1));
                const auto metadata = MetadataKey(key);
                if (metadata.group != kOutside) {
                    if (table == metadata.group) {
                        groupedKeys[table].insert(metadata.page);
                    } else if (groupedKeys[metadata.group].contains(metadata.page)) {
                        cursor = (newline == std::string_view::npos) ? tomlText.size() : newline + 1;
                        continue;
                    }
                }
                auto& pref = cfg.preferences;
                auto readInt = [val](int& out, int lo, int hi) {
                    int n{};
                    const auto result = std::from_chars(val.data(), val.data()+val.size(), n);
                    if (result.ec == std::errc{} && result.ptr == val.data()+val.size() && n >= lo && n <= hi) out = n;
                };
                auto readAutoSize = [val](int& out, int minSize, int maxSize) {
                    auto size = val;
                    if (size.size() >= 2 && (size.front() == '"' || size.front() == '\'') &&
                        size.back() == size.front()) {
                        size = TrimAscii(size.substr(1, size.size() - 2));
                    }
                    if (size == "auto" || size == "0") {
                        out = 0;
                    } else if (!size.empty()) {
                        int n{};
                        const auto result = std::from_chars(size.data(), size.data() + size.size(), n);
                        if (result.ec == std::errc{} && result.ptr == size.data() + size.size() &&
                            n >= minSize && n <= maxSize) out = n;
                    }
                };
                auto readBool = [val](bool& out) {
                    if (val == "true") out = true;
                    else if (val == "false") out = false;
                };
                auto readPositionMode = [val](PositionMode& out) {
                    const auto mode = ParseTomlStringValue(val);
                    if (mode == L"panel") out = PositionMode::Panel;
                    else if (mode == L"offset") out = PositionMode::Offset;
                    // 0.4.14: anchor to a named widget's top-right corner. Several
                    // spellings so a hand-written config cannot silently fall back.
                    else if (mode == L"anchor" || mode == L"panel-right" || mode == L"panel_right" ||
                             mode == L"top-right" || mode == L"topright" || mode == L"corner")
                        out = PositionMode::Anchor;
                };
                // Widget name for anchor mode. ASCII only; anything else is dropped
                // so fnWidgetFindChild never sees a half-converted name.
                auto readAnchorName = [val](std::string& out) {
                    const auto wide = ParseTomlStringValue(val);
                    std::string ascii;
                    ascii.reserve(wide.size());
                    for (const wchar_t c : wide) {
                        if (c == 0) break;
                        if (c < 0x20 || c > 0x7E) { ascii.clear(); return; }
                        ascii.push_back(static_cast<char>(c));
                    }
                    if (!ascii.empty()) out = ascii;
                };
                // 0.4 grid layout: one side per line, seven comma separated slots.
                //   grid_right = 1, 3, 1199, 150, 99, auto, 23
                // Square brackets are optional, both "," and the full width "，" work,
                // and any missing trailing slot falls back to auto.
                auto coordinate = [](std::string_view input, int lo, int hi, int& out) {
                    input = TrimAscii(input);
                    const auto result = std::from_chars(input.data(), input.data() + input.size(), out);
                    return result.ec == std::errc{} && result.ptr == input.data()+input.size() && out >= lo && out <= hi;
                };
                auto point = [&](std::string_view value, UiPoint& out) {
                    value = TrimAscii(value);
                    if (value.size() < 5 || value.front() != '[' || value.back() != ']') return false;
                    value = value.substr(1, value.size()-2);
                    const auto comma = value.find(',');
                    return comma != std::string_view::npos &&
                        coordinate(value.substr(0, comma), 0, 16384, out.x) &&
                        coordinate(value.substr(comma+1), 0, 16384, out.y);
                };
                auto readNamedSide = [&](std::string_view body, GridSideSpec& spec) {
                    if (body.back() != '}') return;
                    body = TrimAscii(body.substr(1, body.size()-2));
                    GridSideSpec side{};
                    unsigned fields = 0;
                    while (!body.empty()) {
                        const auto eq = body.find('=');
                        if (eq == std::string_view::npos) return;
                        const auto field = TrimAscii(body.substr(0, eq));
                        body = TrimAscii(body.substr(eq+1));
                        if (body.empty()) return;
                        const auto arrayEnd = body.front() == '[' ? body.find(']') : std::string_view::npos;
                        if (body.front() == '[' && arrayEnd == std::string_view::npos) return;
                        const auto comma = body.find(',', arrayEnd == std::string_view::npos ? 0 : arrayEnd+1);
                        const auto value = TrimAscii(body.substr(0, comma));
                        unsigned bit = 0;
                        if (field == "enabled" && (value == "true" || value == "false")) {
                            side.enabled = value == "true"; bit = 1;
                        } else if (field == "at") {
                            UiPoint at{};
                            if (point(value, at)) { side.originX = at.x; side.originY = at.y; bit = 2; }
                        } else if (field == "columns" && coordinate(value, 1, StashGrid::MaxRailColumns, side.columns)) bit = 4;
                        else if (field == "rows" && coordinate(value, 1, StashGrid::MaxRailRows, side.rows)) bit = 8;
                        else if (field == "cell_width" && coordinate(value, 12, 480, side.cellWidth)) bit = 16;
                        else if (field == "cell_height" && coordinate(value, 12, 480, side.cellHeight)) bit = 32;
                        if (!bit || (fields & bit)) return;
                        fields |= bit;
                        if (comma == std::string_view::npos) break;
                        body = TrimAscii(body.substr(comma+1));
                    }
                    if (fields == 63) { side.referencePosition = true; spec = side; }
                };
                auto readSideSpec = [&](std::string_view raw, GridSideSpec& spec) {
                    if (raw.starts_with('{')) {
                        spec = {};
                        readNamedSide(raw, spec);
                        return;
                    }
                    std::string_view body = TrimAscii(raw);
                    if (body.size() >= 2 && body.front() == '[' && body.back() == ']') {
                        body = TrimAscii(body.substr(1, body.size() - 2));
                    }
                    GridSideSpec parsed{};
                    int  slot  = 0;
                    size_t at  = 0;
                    while (at <= body.size() && slot < 7) {
                        size_t sep = body.size();
                        size_t sepLen = 0;
                        for (size_t i = at; i < body.size(); ++i) {
                            const auto c = static_cast<uint8_t>(body[i]);
                            if (c == ',') { sep = i; sepLen = 1; break; }
                            // "，" (EF BC 8C) and "、" (E3 80 81)
                            if (i + 2 < body.size() && c == 0xEF &&
                                static_cast<uint8_t>(body[i + 1]) == 0xBC &&
                                static_cast<uint8_t>(body[i + 2]) == 0x8C) { sep = i; sepLen = 3; break; }
                            if (i + 2 < body.size() && c == 0xE3 &&
                                static_cast<uint8_t>(body[i + 1]) == 0x80 &&
                                static_cast<uint8_t>(body[i + 2]) == 0x81) { sep = i; sepLen = 3; break; }
                        }
                        std::string_view token = TrimAscii(body.substr(at, sep - at));
                        if (token.size() >= 2 && (token.front() == '"' || token.front() == '\'') &&
                            token.back() == token.front()) {
                            token = TrimAscii(token.substr(1, token.size() - 2));
                        }
                        auto asInt = [&](int lo, int hi, int fallback) {
                            if (token.empty() || token == "auto") return fallback;
                            int n{};
                            const auto result = std::from_chars(token.data(), token.data() + token.size(), n);
                            if (result.ec != std::errc{} || result.ptr != token.data() + token.size()) return fallback;
                            return (n < lo || n > hi) ? fallback : n;
                        };
                        switch (slot) {
                            case 0: parsed.enabled    = asInt(0, 1, 0) != 0; break;
                            case 1: parsed.columns    = asInt(1, StashGrid::MaxRailColumns, 0); break;
                            case 2: parsed.originX    = asInt(-8192, 8192, 0); break;
                            case 3: parsed.originY    = asInt(-8192, 8192, 0); break;
                            case 4: parsed.cellWidth  = asInt(12, 480, 0); break;
                            case 5: parsed.cellHeight = asInt(12, 480, 0); break;
                            case 6: parsed.rows       = asInt(1, StashGrid::MaxRailRows, 0); break;
                            default: break;
                        }
                        ++slot;
                        if (sepLen == 0) break;
                        at = sep + sepLen;
                    }
                    spec = parsed;
                };
                if (key == "custom_positions") readBool(pref.customPositions);
                else if (key == "deposit_custom_position" && (val == "true" || val == "false"))
                    pref.depositCustomPosition = val == "true";
                else if (key == "layout_measured_at") {
                    UiPoint size{};
                    if (point(val, size) && size.x > 0 && size.y > 0) pref.layoutMeasuredAt = {size.x, size.y};
                }
                else if (key == "search_enabled") readBool(pref.searchEnabled);
                else if (key == "search_preview_enabled") readBool(pref.searchPreviewEnabled);
                else if (key == "search_name_mode") pref.searchOriginalNames = ParseTomlStringValue(val) == L"original";
                else if (key == "search_extra_symbols") pref.searchExtraSymbols = ParseSearchExtraSymbols(val);
                else if (key == "search_width") readInt(pref.searchWidth, MinimumSearchWidth, 4096);
                else if (key == "search_glow_cycle_ms") readInt(glowCycleMs, 1, INT_MAX);
                else if (key == "search_gold_orbit_speed_percent") readInt(pref.searchGoldOrbitSpeedPercent, 10, 300);
                else if (key == "search_selection_skin") {
                    const auto skin = ParseTomlStringValue(val);
                    pref.searchSelectionSkin = SearchSelectionSkin::GoldEmbers;
                    if (skin == L"gold-orbit") pref.searchSelectionSkin = SearchSelectionSkin::GoldOrbit;
                    if (skin == L"ice-starlight") pref.searchSelectionSkin = SearchSelectionSkin::IceStarlight;
                }
                else if (key == "search_arrow_cycle_ms") readInt(pref.searchGlowCycleMs, 1, INT_MAX);
                else if (key == "search_box") {
                    UiPoint at{};
                    if (point(val, at)) pref.searchBox = at;
                }
                else if (key == "search_position_mode") {
                    if (ParseTomlStringValue(val) == L"absolute") pref.search.mode = PositionMode::Absolute;
                    else readPositionMode(pref.search.mode);
                }
                else if (key == "search_absolute_x") readInt(pref.searchAbsolute.x, 0, 16384);
                else if (key == "search_absolute_y") readInt(pref.searchAbsolute.y, 0, 16384);
                else if (key == "search_absolute_base_h") readInt(pref.searchAbsolute.baseHeight, 1, 16384);
                else if (key == "search_x") readInt(pref.search.x, -4096, 4096);
                else if (key == "search_y") readInt(pref.search.y, -4096, 4096);
                else if (key == "search_anchor") readAnchorName(pref.search.anchor);
                else if (key == "deposit_button") {
                    UiPoint at{};
                    if (point(val, at)) pref.depositButton = at;
                }
                else if (key == "deposit_position_mode") readPositionMode(pref.deposit.mode);
                else if (key == "deposit_x") readInt(pref.deposit.x, -4096, 4096);
                else if (key == "deposit_y") readInt(pref.deposit.y, -4096, 4096);
                else if (key == "grid_snap") readBool(pref.snap);
                else if (key == "grid_left") readSideSpec(val, pref.left);
                else if (key == "grid_right") readSideSpec(val, pref.right);
                // Reference client-window height the written origins were measured at.
                // 0 (default) = raw screen pixels, no scaling (legacy behaviour).
                else if (key == "grid_coord_base_h") readInt(pref.coordBaseHeight, 0, 8192);
                else if (key == "grid_log_bounds") {
                    readBool(pref.logBounds);
                } else if (key == "grid_skin") {
                    // Classic uses the original grey-iron treatment.
                    // Darkred uses recessed dark iron and warm-gold page numbers.
                    const auto skin = ParseTomlStringValue(val);
                    if (skin == L"darkred-ultra") {
                        pref.skin = GridSkin::DarkRedUltra;
                    } else if (skin == L"darkred-lite" || skin == L"darkred" || skin == L"dark" || skin == L"blood") {
                        pref.skin = GridSkin::DarkRed;
                    } else if (skin == L"classic" || skin == L"legacy" || skin == L"old" || skin == L"iron") {
                        pref.skin = GridSkin::Classic;
                    }
                } else if (key == "note_font") {
                    const auto font = ParseTomlStringValue(val);
                    if (!font.empty()) pref.note.font = font;
                } else if (key == "note_bold_font") pref.note.boldFont = ParseTomlStringValue(val);
                else if (key == "note_font_size") readAutoSize(pref.note.pixelSize, 1, 36);
                else if (key == "note_bold") readBool(pref.note.bold);
                else if (key == "deposit_enabled") readBool(pref.depositEnabled);
                else if (key == "deposit_mode") {
                    if (ParseTomlStringValue(val) == L"builtin") pref.depositMode = DepositMode::Builtin;
                }
                else if (key == "tab_flyout_expanded") {
                    if (val == "1" || val == "0") cfg.tabFlyoutExpanded = val == "1";
                    else readBool(cfg.tabFlyoutExpanded);
                }
                else if (metadata.group == kNotes) {
                    auto name = ParseTomlStringValue(val);
                    if (metadata.page == 0) {
                        cfg.personalTabName = std::move(name);
                    } else {
                        const auto index = metadata.page - 1;
                        auto& notes = cfg.sharedTabNames;
                        const auto existing = std::find_if(notes.begin(), notes.end(),
                            [index](const auto& entry) { return entry.first == index; });
                        if (existing == notes.end()) {
                            if (!name.empty()) notes.emplace_back(index, std::move(name));
                        } else if (name.empty()) {
                            notes.erase(existing);
                        } else {
                            existing->second = std::move(name);
                        }
                    }
                } else if (metadata.group == kColors) {
                    const uint32_t color = ParseTabColorValue(val);
                    if (metadata.page == 0) {
                        cfg.personalTabColor = color;
                    } else {
                        const auto index = metadata.page - 1;
                        auto& colors = cfg.sharedTabColors;
                        const auto existing = std::find_if(colors.begin(), colors.end(),
                            [index](const auto& entry) { return entry.first == index; });
                        if (existing != colors.end()) existing->second = color;
                        else if (color != 0) colors.emplace_back(index, color);
                    }
                }
			}
		}
		cursor = (newline == std::string_view::npos) ? tomlText.size() : (newline + 1);
	}
    auto& pref = cfg.preferences;
    if (pref.searchBox && !pref.layoutMeasuredAt.Contains(*pref.searchBox)) pref.searchBox.reset();
    if (pref.depositButton && !pref.layoutMeasuredAt.Contains(*pref.depositButton)) pref.depositButton.reset();
    for (auto* side : {&pref.left, &pref.right}) {
        if (side->referencePosition && !pref.layoutMeasuredAt.Contains({side->originX, side->originY})) {
            side->enabled = false;
        }
    }
	std::sort(
		cfg.sharedTabNames.begin(),
		cfg.sharedTabNames.end(),
		[](const auto& a, const auto& b) noexcept { return a.first < b.first; });
	std::sort(
		cfg.sharedTabColors.begin(),
		cfg.sharedTabColors.end(),
		[](const auto& a, const auto& b) noexcept { return a.first < b.first; });
    if (glowCycleMs > 0) cfg.preferences.searchGlowCycleMs = glowCycleMs;
	return cfg;
}

// Preserves unmanaged lines and any inline comments attached to migrated keys.
auto SerializeStashSearchConfig(std::string_view existingToml, const StashSearchConfig& cfg) -> std::string {
    const std::string_view eol = existingToml.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    const std::string_view expanded = cfg.tabFlyoutExpanded ? "true" : "false";
    struct Entry {
        std::string value;
        std::string_view original;
        bool grouped = false;
        size_t lineNo = 0;
    };
    struct Group {
        std::map<uint64_t, Entry> entries;
        std::vector<size_t> slots;
        size_t header = std::string_view::npos;
        size_t end = std::string_view::npos;
    } groups[kOutside];

    const auto addName = [&](uint64_t page, std::wstring_view name) {
        const auto trimmed = TrimAndClampTabName(name);
        if (page <= 512 && !trimmed.empty()) groups[kNotes].entries[page].value = FormatTomlQuotedString(trimmed);
    };
    const auto addColor = [&](uint64_t page, uint32_t color) {
        if (page <= 512 && color != 0) groups[kColors].entries[page].value = FormatTabColorValue(color);
    };
    addName(0, cfg.personalTabName);
    addColor(0, cfg.personalTabColor);
    for (const auto& [page, name] : cfg.sharedTabNames) if (page < 512) addName(page + 1, name);
    for (const auto& [page, color] : cfg.sharedTabColors) if (page < 512) addColor(page + 1, color);

    const bool bom = existingToml.starts_with("\xef\xbb\xbf");
    if (bom) existingToml.remove_prefix(3);
    std::vector<std::string> lines;
    size_t table = kOutside;
    size_t firstHeader = std::string_view::npos;
    bool hasExpanded = false;
    const auto valueBounds = [](std::string_view code, size_t equal) {
        const size_t start = std::min(code.find_first_not_of(" \t\r\n", equal + 1), code.size());
        return std::pair{start, TrimAscii(code.substr(start)).size()};
    };
    const auto preserveComment = [](std::string_view raw, size_t comment) {
        if (comment >= raw.size()) return std::string{};
        return std::string(raw.substr(0, raw.find_first_not_of(" \t"))) + std::string(raw.substr(comment));
    };
    while (!existingToml.empty()) {
        const size_t newline = existingToml.find('\n');
        const auto raw = existingToml.substr(0, newline == std::string_view::npos ? existingToml.size() : newline + 1);
        existingToml.remove_prefix(raw.size());
        const size_t lineNo = lines.size();
        auto& line = lines.emplace_back(raw);
        const size_t comment = FindTomlCommentStart(raw);
        const auto code = raw.substr(0, comment);
        const auto logical = TrimAscii(code);
        if (logical.starts_with('[')) {
            if (firstHeader == std::string_view::npos) firstHeader = lineNo;
            if (table != kOutside) groups[table].end = lineNo;
            table = MetadataTable(logical);
            if (table != kOutside) groups[table].header = lineNo;
            continue;
        }
        const size_t equal = code.find('=');
        if (equal == std::string_view::npos) continue;
        const auto key = TrimAscii(code.substr(0, equal));
        if (key == "tab_flyout_expanded") {
            hasExpanded = true;
            const auto [start, count] = valueBounds(code, equal);
            if (code.substr(start, count) != expanded) line.replace(start, count, expanded);
            continue;
        }

        const auto [group, page] = MetadataKey(key);
        if (group == kOutside) continue;
        auto& section = groups[group];
        const auto it = section.entries.find(page);
        if (it == section.entries.end()) {
            line = preserveComment(raw, comment);
            continue;
        }
        const bool grouped = table == group;
        auto& entry = it->second;
        if (entry.original.empty() || (grouped && !entry.grouped)) {
            if (!entry.original.empty()) {
                lines[entry.lineNo] = preserveComment(entry.original, FindTomlCommentStart(entry.original));
            }
            entry.original = raw;
            entry.grouped = grouped;
            entry.lineNo = lineNo;
            if (grouped) section.slots.push_back(lineNo);
            line.clear();
        } else {
            line = preserveComment(raw, comment);
        }
    }
    if (table != kOutside) groups[table].end = lines.size();

    const auto makeLine = [&](size_t group, uint64_t page, const Entry& entry) {
        if (entry.original.empty()) return MetadataKeyName(group, page) + " = " + entry.value + std::string(eol);

        std::string line(entry.original);
        const auto code = entry.original.substr(0, FindTomlCommentStart(entry.original));
        const auto [start, count] = valueBounds(code, code.find('='));
        const auto oldValue = code.substr(start, count);
        const bool unchanged = group == kColors
            ? ParseTabColorValue(oldValue) == ParseTabColorValue(entry.value)
            : ParseTomlStringValue(oldValue) == ParseTomlStringValue(entry.value);
        if (!unchanged) line.replace(start, count, entry.value);
        if (!line.ends_with('\n')) line += eol;
        return line;
    };

    std::map<size_t, std::string> insertions;
    if (!hasExpanded) {
        const size_t position = firstHeader == std::string_view::npos ? lines.size() : firstHeader;
        auto& insertion = insertions[position];
        if (lines.empty()) insertion = "# Stash Page Grid configuration" + std::string(eol);
        insertion += "tab_flyout_expanded = ";
        insertion += expanded;
        insertion += eol;
    }
    for (size_t group = 0; group < kOutside; ++group) {
        auto& section = groups[group];
        const bool missing = section.header == std::string_view::npos;
        const size_t position = !missing ? section.end
            : (group == kNotes && groups[kColors].header != std::string_view::npos
                ? groups[kColors].header : lines.size());
        auto& remainder = insertions[position];
        if (missing) remainder.append(eol).append(kMetadataTables[group]).append(eol);
        size_t slot = 0;
        for (const auto& [page, entry] : section.entries) {
            auto line = makeLine(group, page, entry);
            if (slot < section.slots.size()) lines[section.slots[slot++]] = std::move(line);
            else remainder += line;
        }
    }

    std::string output;
    if (bom) output = "\xef\xbb\xbf";
    for (size_t i = 0; i <= lines.size(); ++i) {
        if (const auto insertion = insertions.find(i); insertion != insertions.end() && !insertion->second.empty()) {
            if (output.size() > (bom ? 3u : 0u) && !output.ends_with('\n')) output += eol;
            output += insertion->second;
        }
        if (i < lines.size()) output += lines[i];
    }
    return output;
}

bool ParseTabFlyoutExpandedConfig(std::string_view text, bool fallback) noexcept {
    return ParseStashSearchConfig(text, fallback).tabFlyoutExpanded;
}

std::string UpdateTabFlyoutExpandedConfig(std::string_view text, bool isExpanded) {
    auto config = ParseStashSearchConfig(text, isExpanded);
    config.tabFlyoutExpanded = isExpanded;
    return SerializeStashSearchConfig(text, config);
}

bool SafeCall_NativeSharedPageStep(uintptr_t target, uintptr_t panel, uint8_t forward) noexcept {
    return panel && CallProcedure(target, panel, forward, uint8_t{1});
}

} // namespace StashSearch
