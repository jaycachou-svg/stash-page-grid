#include "stash_localization.hpp"
#include "material_deposit.hpp"
#include "material_deposit_native.hpp"
#include <Windows.h>
#include <D2RLPlugin/panels.h>
#include <D2RLPlugin/resources.h>
#include <D2RLPlugin/shared_events.h>
#include <D2RLPlugin/threads.h>
#include <D2RLPlugin/widgets.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace MaterialDeposit {
namespace {
namespace fs = std::filesystem;
using StashSearch::DepositMode;
using StashSearch::GridPreferences;
using D2RL::SharedEvents::UiMessageAction;
constexpr StashSearch::UiPoint DefaultPosition{98,1895};
constexpr int ButtonSize=60;
constexpr wchar_t OldButton[]=L"d2rl-material-deposit-button.dll";
constexpr wchar_t BulkDll[]=L"d2rl-ruffneckk-bulk-currency-deposit.dll";
constexpr wchar_t BulkAlias[]=L"bulk-currency-deposit.dll";
constexpr char ButtonName[]="stash-page-grid/material-deposit";
constexpr char BuiltinAction[]="stash-page-grid/DepositAll";
constexpr char BulkAction[]="RuffnecKkBulkCurrencyDeposit";
constexpr char LayoutPath[]="data/global/ui/layouts/stash-page-grid/material-deposit.json";
constexpr char SpritePath[]="data/hd/global/ui/d2rloader/stash-page-grid/material-deposit.sprite";
constexpr char LowEndPath[]="data/hd/global/ui/d2rloader/stash-page-grid/material-deposit.lowend.sprite";
const D2RL::PluginContext* context{};
const D2RL::ResourceServiceV1* resources{};
const D2RL::PanelServiceV1* panels{};
const D2RL::SharedEventServiceV1* events{};
const D2RL::ThreadServiceV1* threads{};
std::array<D2RL::Resources::RegistrationHandle,3> resourceHandles{};
D2RL::Panels::ChildLayoutHandle child{};
D2RL::SharedEvents::ListenerHandle listener{};
std::vector<fs::path> pluginDirs;
std::mutex operation;
std::atomic_bool active{}, pending{}, positionActive{}, positionQueued{};
std::atomic_uint64_t nextPositionTick{};
const D2RL::WidgetServiceV1* widgets{};
const D2RL::ThreadServiceV1* positionThreads{};
using WidgetHandle=D2RL::Widgets::WidgetHandle;
using Rect=D2RL::Widgets::Rect;
using WidgetResult=D2RL::Widgets::Result;

// These are the optional ABI-1 extensions documented by PluginSDK 0.4.
// Keep the existing SDK 3 plugin ABI, and inspect the runtime service size before reading either slot.
struct ScreenRect { float x,y,width,height; };
struct WidgetState { bool visible,enabled,focused; };
using GetWidgetState=WidgetResult(__cdecl*)(const D2RL::PluginContext*,WidgetHandle,WidgetState*) noexcept;
using SetWidgetRect=WidgetResult(__cdecl*)(const D2RL::PluginContext*,WidgetHandle,const Rect*) noexcept;
using GetWidgetScreenRect=WidgetResult(__cdecl*)(const D2RL::PluginContext*,WidgetHandle,ScreenRect*) noexcept;
GetWidgetState getWidgetState{};
SetWidgetRect setWidgetRect{};
GetWidgetScreenRect getWidgetScreenRect{};
StashSearch::UiPoint requested{};
StashSearch::LayoutResolution measuredAt{};
StashSearch::ReferenceStashAnchor reference{};
std::wstring calibrationFile;
bool missingReferenceLogged{}, appliedLogged{};
int clientWidth{},clientHeight{};

bool StartPosition(const D2RL::PluginContext* ctx,const GridPreferences& config) {
    if(!config.depositButton) return false;
    if(ctx->QueryService(D2RL::ServiceId::Widget,1,&widgets)!=D2RL::ServiceQueryResult::Success ||
        !D2RL::HasWidgetServiceV1Field(widgets,208) || !widgets->findPanel ||
        !widgets->findWidget || !widgets->getWidgetRect ||
        ctx->QueryService(D2RL::ServiceId::Thread,1,&positionThreads)!=D2RL::ServiceQueryResult::Success ||
        !D2RL::HasThreadServiceV1Field(positionThreads,D2RL::ThreadServiceV1RequiredSize) ||
        !positionThreads->runOnUiThread) {
        ctx->LogWarn("Stash deposit: this loader cannot move the native button; using legacy placement.");
        return false;
    }
    const auto* service=reinterpret_cast<const unsigned char*>(widgets);
    std::memcpy(&getWidgetState,service+104,sizeof(getWidgetState));
    std::memcpy(&setWidgetRect,service+144,sizeof(setWidgetRect));
    std::memcpy(&getWidgetScreenRect,service+200,sizeof(getWidgetScreenRect));
    if(!getWidgetState || !setWidgetRect || !getWidgetScreenRect) {
        ctx->LogWarn("Stash deposit: native widget geometry methods unavailable; using legacy placement.");
        return false;
    }

    requested=*config.depositButton;
    measuredAt=config.layoutMeasuredAt;
    if(ctx->pluginConfigPath && *ctx->pluginConfigPath) {
        std::wstring mod;
        if(ctx->activeMod) for(const char* name=ctx->activeMod;*name;++name) {
            const unsigned char c=static_cast<unsigned char>(*name);
            mod+=((c>='A' && c<='Z')||(c>='a' && c<='z')||(c>='0' && c<='9')||c=='-'||c=='_')?c:L'_';
        }
        calibrationFile=std::wstring(ctx->pluginConfigPath)+L".deposit-"+mod+L"-"+
            std::to_wstring(measuredAt.width)+L"x"+std::to_wstring(measuredAt.height)+L".ini";
        wchar_t value[64]{};
        GetPrivateProfileStringW(L"layout",L"inventory_gold",L"",value,ARRAYSIZE(value),calibrationFile.c_str());
        StashSearch::ReferenceStashAnchor read{};
        if(swscanf_s(value,L"%d,%d,%f",&read.topLeft.x,&read.topLeft.y,&read.scale)==3 &&
            measuredAt.Contains(read.topLeft) && read.scale>=.1f && read.scale<=8.f) reference=read;
    }
    return true;
}

bool IsInClient(const ScreenRect& bounds) noexcept {
    return std::isfinite(bounds.x) && std::isfinite(bounds.y) &&
        std::isfinite(bounds.width) && std::isfinite(bounds.height) &&
        bounds.width>0 && bounds.height>0 && bounds.x>=0 && bounds.y>=0 &&
        bounds.x+bounds.width<=clientWidth+1 && bounds.y+bounds.height<=clientHeight+1;
}

void __cdecl UpdatePosition(const D2RL::PluginContext* ctx,void*) noexcept {
    std::lock_guard lock(operation);
    struct Reset { ~Reset(){ positionQueued=false; } } reset;
    if(!positionActive || ctx!=context) return;
    constexpr const char* inventories[]{"PlayerInventoryExpansionLayout","PlayerInventoryOriginalLayout","PlayerInventoryPanel"};
    WidgetHandle panel{},gold{},button{};
    for(const auto* name:inventories) {
        WidgetState state{};
        if(widgets->findPanel(ctx,name,&panel)==WidgetResult::Success &&
            getWidgetState(ctx,panel,&state)==WidgetResult::Success && state.visible &&
            widgets->findWidget(ctx,panel,"gold_amount",&gold)==WidgetResult::Success &&
            widgets->findWidget(ctx,panel,ButtonName,&button)==WidgetResult::Success) break;
        button=0;
    }
    if(!button || !gold) return;
    ScreenRect gs{},bs{};
    Rect local{};
    if(getWidgetScreenRect(ctx,gold,&gs)!=WidgetResult::Success || !IsInClient(gs) ||
        getWidgetScreenRect(ctx,button,&bs)!=WidgetResult::Success ||
        widgets->getWidgetRect(ctx,button,&local)!=WidgetResult::Success || local.width<=0 || local.height<=0) return;
    const float xs=bs.width/local.width,ys=bs.height/local.height;
    if(!std::isfinite(bs.x) || !std::isfinite(bs.y) ||
        !(xs>=.1f && xs<=8.f && ys>=.1f && ys<=8.f)) return;

    const StashSearch::ReferenceStashAnchor current{{static_cast<int>(std::lround(gs.x)),
        static_cast<int>(std::lround(gs.y))},xs};
    if(clientWidth==measuredAt.width && clientHeight==measuredAt.height && reference.scale==0.f) {
        reference=current;
        if(!calibrationFile.empty()) {
            wchar_t value[64]{};
            swprintf_s(value,L"%d,%d,%.9g",reference.topLeft.x,reference.topLeft.y,reference.scale);
            WritePrivateProfileStringW(L"layout",L"inventory_gold",value,calibrationFile.c_str());
        }
        ctx->LogInfo("Stash deposit: inventory gold reference captured.");
    }
    if(reference.scale==0.f) {
        if(!missingReferenceLogged) ctx->LogInfo("Stash deposit: open inventory once at layout_measured_at to calibrate.");
        missingReferenceLogged=true;
        return;
    }
    const auto target=StashSearch::ResolveReferencePosition(requested,measuredAt,clientWidth,clientHeight,reference,current);
    if(target.x<0 || target.y<0 || target.x+bs.width>clientWidth || target.y+bs.height>clientHeight) return;
    const int dx=static_cast<int>(std::lround((target.x-bs.x)/xs));
    const int dy=static_cast<int>(std::lround((target.y-bs.y)/ys));
    if(dx || dy) {
        local.x+=dx;
        local.y+=dy;
        if(setWidgetRect(ctx,button,&local)!=WidgetResult::Success) return;
    }
    if(!appliedLogged) {
        char message[160]{};
        std::snprintf(message,sizeof(message),"Stash deposit: positioned using inventory gold at (%d,%d) in %dx%d.",target.x,target.y,clientWidth,clientHeight);
        ctx->LogInfo(message);
        appliedLogged=true;
    }
}


void AddPluginDirectory(fs::path path) {
    if (!path.empty() && std::find(pluginDirs.begin(),pluginDirs.end(),path)==pluginDirs.end())
        pluginDirs.push_back(std::move(path));
}

void FindPluginDirectories(const D2RL::PluginContext* ctx) {
    AddPluginDirectory(ctx->pluginDirectory ? fs::path(ctx->pluginDirectory) : fs::path{});
    if (ctx->modDirectory && *ctx->modDirectory)
        AddPluginDirectory(fs::path(ctx->modDirectory)/L"d2rloader"/L"plugins");
    wchar_t buffer[4096]{};
    const auto len=GetModuleFileNameW(GetModuleHandleW(L"D2RCore.dll"),buffer,static_cast<DWORD>(std::size(buffer)));
    if (len && len<std::size(buffer)) {
        const auto root=fs::path(buffer).parent_path();
        AddPluginDirectory(root/L"d2rloader"/L"plugins");
        if (ctx->activeMod && *ctx->activeMod) {
            const auto name=fs::u8path(ctx->activeMod);
            if (!name.empty() && name==name.filename() && name!=L"." && name!=L"..")
                AddPluginDirectory(root/L"mods"/name/L"d2rloader"/L"plugins");
        }
    }
}

bool Present(const wchar_t* filename) {
    if (GetModuleHandleW(filename)) return true;
    return std::any_of(pluginDirs.begin(),pluginDirs.end(),[filename](const fs::path& dir) {
        std::error_code error;
        const auto state=fs::status(dir/filename,error);
        if (error && error!=std::errc::no_such_file_or_directory) return true;
        return fs::is_regular_file(state);
    });
}
bool BulkPresent() { return Present(BulkDll) || Present(BulkAlias); }

std::string_view Trim(std::string_view value) {
    const auto first=value.find_first_not_of(" \t\r\n");
    if (first==std::string_view::npos) return {};
    return value.substr(first,value.find_last_not_of(" \t\r\n")-first+1);
}

bool BulkOwnButton() {
    for (const auto& plugins : pluginDirs) {
        const auto dir=plugins.parent_path()/L"config";
        for (const auto* file : {L"ruffneckk-bulk-currency-deposit.toml",L"bulk-currency-deposit.toml"}) {
            std::ifstream stream(dir/file,std::ios::binary);
            bool deposit=true;
            std::string line;
            while (std::getline(stream,line)) {
                auto body=Trim(std::string_view(line).substr(0,line.find('#')));
                if (body.starts_with("\xef\xbb\xbf")) body.remove_prefix(3);
                body=Trim(body);
                if (body.starts_with('[')) {
                    deposit=body=="[deposit]";
                    continue;
                }
                if (!deposit) continue;
                const auto equals=body.find('=');
                if (equals!=std::string_view::npos && Trim(body.substr(0,equals))=="inventory_button_enabled" &&
                    Trim(body.substr(equals+1))=="true") return true;
            }
        }
    }
    return false;
}

bool RegisterBytes(const char* path,const void* data,std::uint32_t size,
                   D2RL::Resources::RegistrationHandle& result) noexcept {
    if (!data || !size) return false;
    const D2RL::Resources::ResourceRegistration record{D2RL::Resources::ResourceRegistrationSize,0,path,data,size};
    return resources->registerResource(context,&record,&result)==D2RL::Resources::Result::Success && result;
}

bool RegisterSprite(const char* path,int id,D2RL::Resources::RegistrationHandle& result) noexcept {
    HMODULE self{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&RegisterSprite),&self)) return false;
    const auto resource=FindResourceW(self,MAKEINTRESOURCEW(id),RT_RCDATA);
    if (!resource) return false;
    return RegisterBytes(path,LockResource(LoadResource(self,resource)),SizeofResource(self,resource),result);
}

void __cdecl RunBuiltin(const D2RL::PluginContext* ctx,void*) noexcept {
    std::lock_guard lock(operation);
    struct ResetPending { ~ResetPending(){ pending=false; } } reset;
    if (!active || ctx!=context) return;
    try {
        if (BulkPresent() || Present(OldButton) || Present(L"inventory-deposit.dll")) {
            ctx->LogWarn("Stash deposit: another deposit plugin is present; builtin request declined.");
            return;
        }
        MaterialDepositNative::Run(ctx);
    } catch(...) {
        ctx->LogError("Stash deposit: conflict check failed; no transfer issued.");
    }
}

UiMessageAction __cdecl OnButton(const D2RL::PluginContext* ctx,
                                const D2RL::SharedEvents::UiMessageEvent* event,void*) noexcept {
    if (!event || event->structSize<D2RL::SharedEvents::UiMessageEventRequiredSize ||
        !event->target || !event->command || !event->text ||
        std::strcmp(event->target,"PanelManager") || std::strcmp(event->command,"OpenPanel") ||
        std::strcmp(event->text,BuiltinAction)) return UiMessageAction::Continue;
    std::lock_guard lock(operation);
    if (active && ctx==context && !pending.exchange(true)) {
        if (threads->runOnUiThread(ctx,RunBuiltin,nullptr)!=D2RL::Threads::Result::Success) {
            pending=false;
            ctx->LogWarn("Stash deposit: UI queue unavailable; no transfer issued.");
        }
    }
    return UiMessageAction::Consume;
}

bool QueryUiServices(const D2RL::PluginContext* ctx) noexcept {
    return ctx->QueryService(D2RL::ServiceId::Resource,1,&resources)==D2RL::ServiceQueryResult::Success &&
           D2RL::HasResourceServiceV1Field(resources,D2RL::ResourceServiceV1RequiredSize) &&
           resources->registerResource && resources->unregisterResource &&
           ctx->QueryService(D2RL::ServiceId::Panel,1,&panels)==D2RL::ServiceQueryResult::Success &&
           D2RL::HasPanelServiceV1Field(panels,D2RL::PanelServiceV1UnregisterChildLayoutFieldEnd) &&
           panels->registerChildLayout && panels->unregisterChildLayout;
}

bool RegisterBuiltinListener(const D2RL::PluginContext* ctx) noexcept {
    constexpr auto required=static_cast<std::uint32_t>(offsetof(D2RL::SharedEventServiceV1,unregisterUiMessageListener)
        +sizeof(D2RL::SharedEvents::UnregisterUiMessageListenerFn));
    if(ctx->QueryService(D2RL::ServiceId::Thread,1,&threads)!=D2RL::ServiceQueryResult::Success ||
       !D2RL::HasThreadServiceV1Field(threads,D2RL::ThreadServiceV1RequiredSize) || !threads->runOnUiThread ||
       ctx->QueryService(D2RL::ServiceId::SharedEvent,1,&events)!=D2RL::ServiceQueryResult::Success ||
       !D2RL::HasSharedEventServiceV1Field(events,required) || !events->registerUiMessageListener ||
       !events->unregisterUiMessageListener) return false;
    const D2RL::SharedEvents::UiMessageListener record{
        D2RL::SharedEvents::UiMessageListenerSize,0,10000,0,OnButton,nullptr};
    return events->registerUiMessageListener(ctx,&record,&listener)==D2RL::SharedEvents::Result::Success && listener;
}

bool RegisterButton(const GridPreferences& config) {
    auto pos=DefaultPosition;
    if (!StashSearch::ResolvePosition(config.depositCustomPosition.value_or(config.customPositions),config.deposit,DefaultPosition,1,{0,0},1,pos) ||
        pos.x<0 || pos.y<0 || pos.x>4096-ButtonSize || pos.y>4096-ButtonSize) {
        pos=DefaultPosition;
        context->LogWarn("Stash deposit: configured position is outside the layout range; using the default.");
    }
    char json[1024]{};
    const auto length=std::snprintf(json,sizeof(json),
        R"({"type":"ButtonWidget","name":"stash-page-grid/material-deposit","fields":{"rect":{"x":%d,"y":%d,"width":60,"height":60},"filename":"d2rloader/stash-page-grid/material-deposit","hoveredFrame":3,"tooltipString":"%s","onClickMessage":"PanelManager:OpenPanel:%s","pressLabelOffset":{"x":0,"y":2}}})",
        pos.x,pos.y,StashUi::Text().deposit,config.depositMode==DepositMode::Builtin?BuiltinAction:BulkAction);
    if (length<=0 || static_cast<std::size_t>(length)>=sizeof(json) ||
        !RegisterSprite(SpritePath,2011,resourceHandles[0]) || !RegisterSprite(LowEndPath,2012,resourceHandles[1]) ||
        !RegisterBytes(LayoutPath,json,static_cast<std::uint32_t>(length),resourceHandles[2])) return false;
    const D2RL::Panels::ChildLayoutRegistration record{D2RL::Panels::ChildLayoutRegistrationSize,
        D2RL::Panels::ChildLayoutFlags::KeyboardMouseOnly,D2RL::Panels::StockPanel::PlayerInventory,0,"material-deposit"};
    return panels->registerChildLayout(context,&record,&child)==D2RL::Panels::Result::Success && child;
}
} // namespace

void Start(const D2RL::PluginContext* ctx,const GridPreferences& config) noexcept {
    if (!config.depositEnabled || !D2RL::HasContext(ctx) || context) return;
    context=ctx;
    try {
        FindPluginDirectories(ctx);
        const bool builtin=config.depositMode==DepositMode::Builtin;
        if (Present(OldButton)) {
            ctx->LogInfo("Stash deposit: legacy Material Deposit Button is present; Grid leaves that button in control.");
            Stop();return;
        }
        const bool bulk=BulkPresent();
        if (builtin && (bulk || Present(L"inventory-deposit.dll"))) {
            ctx->LogWarn("Stash deposit: disable the other deposit plugin and restart to use builtin mode.");
            Stop();return;
        }
        if (!builtin && (!bulk || BulkOwnButton())) {
            ctx->LogInfo(bulk?"Stash deposit: Bulk Currency Deposit's own button is enabled; no duplicate button added.":
                "Stash deposit: compatible mode needs Bulk Currency Deposit; use builtin mode to run independently.");
            Stop();return;
        }
        if (!QueryUiServices(ctx) || (builtin && (!MaterialDepositNative::Available(ctx) || !RegisterBuiltinListener(ctx))) ||
            !RegisterButton(config)) {
            ctx->LogWarn("Stash deposit: requested mode could not initialize; search and page grid remain available.");
            Stop();return;
        }
        pending=false;
        active=true;
        positionActive=StartPosition(ctx,config);
        ctx->LogInfo(builtin?"Stash deposit: builtin button registered.":"Stash deposit: compatible button registered.");
    } catch(...) {
        ctx->LogError("Stash deposit: button setup failed.");
        Stop();
    }
}

void PollPosition(GameWindow gameWindow) noexcept {
    if(!positionActive || positionQueued || GetTickCount64()<nextPositionTick) return;
    nextPositionTick=GetTickCount64()+150;
    const auto window=reinterpret_cast<HWND>(gameWindow());
    RECT bounds{};
    if(!window || !GetClientRect(window,&bounds) || bounds.right<=0 || bounds.bottom<=0) return;
    const D2RL::PluginContext* ctx{};
    const D2RL::ThreadServiceV1* threadService{};
    {
        std::lock_guard lock(operation);
        if(!positionActive || !context || positionQueued.exchange(true)) return;
        clientWidth=bounds.right;
        clientHeight=bounds.bottom;
        ctx=context;
        threadService=positionThreads;
    }
    if(threadService->runOnUiThread(ctx,UpdatePosition,nullptr)!=D2RL::Threads::Result::Success)
        positionQueued=false;
}

void Stop() noexcept {
    positionActive=false;
    active=false;
    if (context && panels && child) panels->unregisterChildLayout(context,child);
    child=0;
    if (context && events && listener) events->unregisterUiMessageListener(context,listener);
    listener=0;
    std::lock_guard lock(operation);
    if (context && resources) {
        for(auto handle=resourceHandles.rbegin();handle!=resourceHandles.rend();++handle) {
            if(*handle) resources->unregisterResource(context,*handle);
            *handle=0;
        }
    }
    pending=false;
    positionQueued=false;
    widgets=nullptr;positionThreads=nullptr;getWidgetState=nullptr;setWidgetRect=nullptr;getWidgetScreenRect=nullptr;
    reference={};calibrationFile.clear();missingReferenceLogged=false;appliedLogged=false;
    pluginDirs.clear();
    context=nullptr;resources=nullptr;panels=nullptr;events=nullptr;threads=nullptr;
}
}
