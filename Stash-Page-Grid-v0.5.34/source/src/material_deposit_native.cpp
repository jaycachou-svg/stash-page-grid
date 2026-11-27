#include "material_deposit_native.hpp"
#include "material_deposit_signatures.hpp"
#include <Windows.h>
#include <D2RLPlugin/diagnostics.h>
#include <D2RLPlugin/inventory.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>

// Adapted from RuffnecKk Bulk Currency Deposit (MIT). This is the game's
// client transfer request, dispatched on the UI thread just like Ctrl-click.
namespace MaterialDepositNative {
namespace {
using namespace Signatures;
using Context = D2RL::PluginContext;
constexpr std::size_t MaxItems = 2048;
constexpr std::uint8_t MainInventory = 0;
constexpr std::uint8_t AdvancedStash = 4;
constexpr int StashUi = 0x18;
constexpr int ChatUi = 0x0b;
constexpr std::size_t InventoryPageOffset = 0x55;
constexpr std::size_t WidgetVisibleOffset = 0x51;
constexpr std::uint32_t CubeCode = 0x20786f62;
using LocalContextFn = int(__fastcall*)();
using LocalPlayerFn = void*(__fastcall*)(int);
using UiStateFn = int(__fastcall*)(int);
using UnitFn = void*(__fastcall*)(void*);
using IntFn = int(__fastcall*)(void*);
using CodeFn = std::uint32_t(__fastcall*)(void*);
using EligibilityFn = bool(__fastcall*)(void*);
using FindPanelFn = void*(__fastcall*)(const char*);
using TransferFn = bool(__fastcall*)(void*,void*,std::uint8_t,std::uint8_t,bool,void*);
using FinishFn = void(__fastcall*)(int,void*,int,int,bool);

template<typename Fn> Fn At(const Context* ctx, std::uintptr_t rva) noexcept {
    return reinterpret_cast<Fn>(ctx->exeBase + rva);
}
template<std::size_t N>
bool Matches(const Context* ctx, std::uintptr_t rva, const std::array<std::uint8_t,N>& expected) noexcept {
    return ctx->CheckExpectedBytes(rva, expected.data(), static_cast<std::uint32_t>(N));
}
template<std::size_t N>
bool MatchesOrKnownHook(const Context* ctx, std::uintptr_t rva, const std::array<std::uint8_t,N>& expected,
                       std::string_view owner, std::size_t unchangedTail) noexcept {
    if (Matches(ctx,rva,expected)) return true;
    const D2RL::DiagnosticsServiceV1* diagnostics{};
    if (ctx->QueryService(D2RL::ServiceId::Diagnostics,1,&diagnostics) != D2RL::ServiceQueryResult::Success ||
        !D2RL::HasDiagnosticsServiceV1Field(diagnostics,D2RL::DiagnosticsServiceV1RequiredSize) ||
        !diagnostics->queryHookStatus) return false;
    const D2RL::Diagnostics::HookQuery query{D2RL::Diagnostics::HookQuerySize,0,rva,expected.data(),static_cast<std::uint32_t>(N),0};
    D2RL::Diagnostics::HookStatus status{D2RL::Diagnostics::HookStatusSize};
    if (diagnostics->queryHookStatus(ctx,&query,&status)!=D2RL::Diagnostics::Result::Success ||
        status.structSize < D2RL::Diagnostics::HookStatusRequiredSize ||
        status.state!=D2RL::Diagnostics::ModificationState::Tracked ||
        status.kind!=D2RL::Diagnostics::ModificationKind::InlineHook || status.ownerCount!=1 ||
        std::string_view(status.ownerPluginId,strnlen_s(status.ownerPluginId,sizeof(status.ownerPluginId)))!=owner) return false;
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(ctx->exeBase+rva),&region,sizeof(region)) ||
        region.State!=MEM_COMMIT || (region.Protect & (PAGE_GUARD|PAGE_NOACCESS))) return false;
    const DWORD protection=region.Protect & 0xff;
    if (protection!=PAGE_EXECUTE && protection!=PAGE_EXECUTE_READ && protection!=PAGE_EXECUTE_READWRITE &&
        protection!=PAGE_EXECUTE_WRITECOPY) return false;
    return unchangedTail == N || ctx->CheckExpectedBytes(rva+unchangedTail,expected.data()+unchangedTail,
                    static_cast<std::uint32_t>(N-unchangedTail));
}
const D2RL::InventoryServiceV1* InventoryService(const Context* ctx) noexcept {
    const D2RL::InventoryServiceV1* service{};
    constexpr auto required=static_cast<std::uint32_t>(offsetof(D2RL::InventoryServiceV1,getCursorItem)+sizeof(D2RL::Inventory::GetCursorItemFn));
    if(ctx->QueryService(D2RL::ServiceId::Inventory,1,&service)!=D2RL::ServiceQueryResult::Success ||
       !D2RL::HasInventoryServiceV1Field(service,required) || !service->getLocalPlayer || !service->getCursorItem) return nullptr;
    return service;
}
bool CursorIsEmpty(const Context* ctx, const D2RL::InventoryServiceV1* inventory) noexcept {
    D2RL::PlayerHandle player{};
    if (inventory->getLocalPlayer(ctx,&player)!=D2RL::Inventory::Result::Success || !player) return false;
    D2RL::ItemHandle item{};
    const auto result=inventory->getCursorItem(ctx,player,&item);
    return !item && (result==D2RL::Inventory::Result::Success || result==D2RL::Inventory::Result::NotFound);
}

bool Usable(const Context* ctx, const D2RL::InventoryServiceV1* inventory) noexcept {
    const auto ui=At<UiStateFn>(ctx,IsUiStateOpenRva);
    if (!ui(StashUi) || ui(ChatUi) || !CursorIsEmpty(ctx,inventory)) return false;
    const auto findPanel=At<FindPanelFn>(ctx,FindTopLevelPanelRva);
    constexpr const char* blockers[]{"TextInputModal","DropGoldModal","ConfirmationModal","ButtonBindingModal",
        "KeyBindingDefaultsModal","LootFilterRenameProfileModal","LootFilterDeleteProfileModal"};
    for (const auto* name : blockers) {
        const auto* panel=static_cast<const std::uint8_t*>(findPanel(name));
        if (panel && panel[WidgetVisibleOffset]) return false;
    }
    return true;
}

struct Candidate { int id; std::uint32_t code; };

bool Eligible(const Context* ctx, void* inventory, void* item, Candidate& out) noexcept {
    if (At<IntFn>(ctx,GetUnitTypeRva)(item)!=4 || At<IntFn>(ctx,IsItemInteractionBlockedRva)(item) ||
        At<UnitFn>(ctx,GetParentInventoryRva)(item)!=inventory) return false;
    const auto* data=static_cast<const std::uint8_t*>(At<UnitFn>(ctx,GetItemDataRva)(item));
    if (!data || data[InventoryPageOffset]!=MainInventory) return false;
    const auto code=At<CodeFn>(ctx,GetItemCodeRva)(item);
    if (code==CubeCode || !At<EligibilityFn>(ctx,CanDepositToAdvancedStashRva)(item)) return false;
    const auto id=At<IntFn>(ctx,GetUnitIdRva)(item);
    if (id<0) return false;
    out={id,code};
    return true;
}

void* FindCandidate(const Context* ctx, void* inventory, const Candidate& expected) noexcept {
    auto* item=At<UnitFn>(ctx,GetFirstItemRva)(inventory);
    for(std::size_t index=0;item && index<MaxItems;++index,item=At<UnitFn>(ctx,GetNextItemRva)(item)) {
        if (At<IntFn>(ctx,GetUnitIdRva)(item)!=expected.id) continue;
        Candidate current{};
        if (Eligible(ctx,inventory,item,current) && current.code==expected.code) return item;
    }
    return nullptr;
}

void Report(const Context* ctx, std::size_t queued, std::size_t accepted, const char* result) noexcept {
    char message[180]{};
    std::snprintf(message,sizeof(message),"Stash deposit: %s; eligible=%zu; native requests accepted=%zu.",
                  result,queued,accepted);
    ctx->LogInfo(message);
}

void Execute(const Context* ctx, const D2RL::InventoryServiceV1* inventoryService) noexcept {
    if (!Usable(ctx,inventoryService)) {
        ctx->LogWarn("Stash deposit: open the stash and release the cursor item or close the modal first.");
        return;
    }
    const auto local=At<LocalContextFn>(ctx,GetLocalDataContextRva);
    const auto playerAt=At<LocalPlayerFn>(ctx,GetLocalPlayerRva);
    const auto inventoryOf=At<UnitFn>(ctx,GetUnitInventoryRva);
    auto* player=playerAt(local());
    auto* inventory=player?inventoryOf(player):nullptr;
    if (!inventory) return;
    auto* item=At<UnitFn>(ctx,GetFirstItemRva)(inventory);
    std::array<Candidate,MaxItems> candidates{};
    std::size_t count=0,visited=0;
    for (;item && visited<MaxItems;++visited,item=At<UnitFn>(ctx,GetNextItemRva)(item)) {
        Candidate candidate{};
        if (Eligible(ctx,inventory,item,candidate) && std::none_of(candidates.begin(),candidates.begin()+count,
                [&](const Candidate& other){return other.id==candidate.id;})) candidates[count++]=candidate;
    }
    if (item) {
        ctx->LogWarn("Stash deposit: inventory traversal did not finish; no transfer issued.");
        return;
    }
    std::size_t accepted=0;
    for (std::size_t index=0;index<count;++index) {
        auto* currentPlayer=playerAt(local());
        if (!Usable(ctx,inventoryService) || currentPlayer!=player || !currentPlayer || inventoryOf(currentPlayer)!=inventory) {
            Report(ctx,count,accepted,"stopped because the stash or inventory changed");
            return;
        }
        auto* current=FindCandidate(ctx,inventory,candidates[index]);
        if (!current) continue;
        auto* destination=At<UnitFn>(ctx,GetAdvancedStashDestinationRva)(currentPlayer);
        if (!destination) {
            Report(ctx,count,accepted,"advanced storage destination unavailable");
            return;
        }
        std::array<std::uint8_t,16> placement{};
        const bool sent=At<TransferFn>(ctx,TransferItemToInventoryPageRva)(
            current,destination,AdvancedStash,MainInventory,true,placement.data());
        At<FinishFn>(ctx,FinishInventoryInteractionRva)(3,nullptr,0,0,false);
        if (!sent) {
            Report(ctx,count,accepted,"native transfer rejected; remaining items left in place");
            return;
        }
        ++accepted;
    }
    Report(ctx,count,accepted,count?"batch finished":"no eligible materials");
}

} // namespace

bool CursorHoldsItem(const Context* ctx) noexcept {
    if (!D2RL::HasContext(ctx)) return false;
    const auto* inventory = InventoryService(ctx);
    if (!inventory) return false;
    D2RL::PlayerHandle player{};
    if (inventory->getLocalPlayer(ctx,&player)!=D2RL::Inventory::Result::Success || !player) return false;
    D2RL::ItemHandle item{};
    const auto result=inventory->getCursorItem(ctx,player,&item);
    // NotFound == cursor is empty; any other failure means "don't know", so keep painting as usual.
    if (result!=D2RL::Inventory::Result::Success && result!=D2RL::Inventory::Result::NotFound) return false;
    const bool empty=!item;
    return !empty;
}

bool Available(const Context* ctx) noexcept {
    if (!D2RL::HasContext(ctx) || !ctx->exeBase || !InventoryService(ctx)) return false;
    return Matches(ctx,GetLocalDataContextRva,GetLocalDataContextExpected)
        && Matches(ctx,GetLocalPlayerRva,GetLocalPlayerExpected)
        && MatchesOrKnownHook(ctx,IsUiStateOpenRva,IsUiStateOpenExpected,"ruffneckk-remote-stash",IsUiStateOpenExpected.size())
        && Matches(ctx,CanDepositToAdvancedStashRva,CanDepositToAdvancedStashExpected)
        && Matches(ctx,TransferItemToInventoryPageRva,TransferItemToInventoryPageExpected)
        && Matches(ctx,FinishInventoryInteractionRva,FinishInventoryInteractionExpected)
        && MatchesOrKnownHook(ctx,IsItemInteractionBlockedRva,IsItemInteractionBlockedExpected,
                              "celestialrayone.whirlwind",IsItemInteractionBlockedDisplacedBytes)
        && Matches(ctx,GetUnitIdRva,GetUnitIdExpected)
        && Matches(ctx,GetUnitInventoryRva,GetUnitInventoryExpected)
        && Matches(ctx,GetItemDataRva,GetItemDataExpected)
        && Matches(ctx,GetUnitTypeRva,GetUnitTypeExpected)
        && Matches(ctx,GetItemCodeRva,GetItemCodeExpected)
        && Matches(ctx,GetFirstItemRva,GetFirstItemExpected)
        && Matches(ctx,GetNextItemRva,GetNextItemExpected)
        && Matches(ctx,GetParentInventoryRva,GetParentInventoryExpected)
        && Matches(ctx,GetAdvancedStashDestinationRva,GetAdvancedStashDestinationExpected)
        && Matches(ctx,FindTopLevelPanelRva,FindTopLevelPanelExpected);
}

void Run(const Context* ctx) noexcept {
    __try {
        if (!Available(ctx)) {
            ctx->LogWarn("Stash deposit: native entry or cursor service check failed; no transfer issued.");
            return;
        }
        if (auto* inventory=InventoryService(ctx)) Execute(ctx,inventory);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ctx->LogError("Stash deposit: game rejected native access; transfer stopped.");
    }
}
}
