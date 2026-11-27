#include "native_direct.hpp"
#include "native.h"
#include "core_profiles.hpp"
#include <bcrypt.h>
#include <cstdio>
#include <cstring>
namespace StashSearch { namespace {
// Allowlist of verified game builds.
// VerifyD2RExecutableSignatures checks function-entry signatures before
// the executable hash is compared. The hash identifies the tested build;
// the core profile and signature checks validate the entry points.
struct ExeBuild {
    const char* name;
    unsigned char sha256[32];
};
constexpr ExeBuild kExeBuilds[]={
    // D2R 3.3.93847, originally verified with the Chaos Era client.
    {"D2R 3.3.93847 (LaoKong320)",{0xe1,0xf5,0x43,0x6e,0x3d,0x96,0x87,0xf6,0x44,0xef,0x16,0x93,0x8b,0x1b,0x18,0x3d,0x1f,0xde,0xf4,0x34,0xf1,0x8c,0xf6,0x6d,0x85,0x2c,0xf6,0x8f,0x48,0xcc,0x89,0x36}},
    // D2R 3.2.92777, originally verified with NewWang and loader 1.3.1 beta.
    {"D2R 3.2.92777 (NewWang)",{0xcf,0x58,0xdf,0xc9,0xd8,0xf7,0x71,0x6c,0x47,0x33,0x9f,0x19,0x7e,0x01,0xed,0xe4,0x40,0xa0,0xef,0x26,0x55,0x9a,0xae,0xa0,0x2d,0x5e,0x78,0x9f,0xbe,0xf1,0xc7,0x10}},
};
uintptr_t g_Binding=0;
bool g_Ready=false;
bool g_Blocked=false;
const char* g_Reason="not-initialized";
char g_ReadyReason[180]{};
bool FileDigest(const wchar_t* path,unsigned char* digest) noexcept {
 if(!path||!digest)return false;
 HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(file==INVALID_HANDLE_VALUE)return false;
 BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
 unsigned char buffer[16384]{};DWORD got=0;bool ok=false;
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0 && BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0){
  ok=true;
  for(;;){if(!ReadFile(file,buffer,sizeof(buffer),&got,nullptr)){ok=false;break;}if(!got)break;if(BCryptHashData(hash,buffer,got,0)<0){ok=false;break;}}
  ok=ok&&BCryptFinishHash(hash,digest,32,0)>=0;
 }
 if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);CloseHandle(file);return ok;
}
bool FileHashMatches(const wchar_t* path,const unsigned char* expected) noexcept {
 unsigned char digest[32]{};return expected&&FileDigest(path,digest)&&!std::memcmp(digest,expected,32);
}
const DirectPagingCompat::CoreProfile* CoreProfileFromFile(const wchar_t* path) noexcept {
 unsigned char digest[32]{};return FileDigest(path,digest)?DirectPagingCompat::Select(digest):nullptr;
}
bool Writable(uintptr_t p,size_t bytes) noexcept {
 if(!p||p>UINTPTR_MAX-bytes)return false;MEMORY_BASIC_INFORMATION m{};
 if(!VirtualQuery(reinterpret_cast<void*>(p),&m,sizeof(m))||m.State!=MEM_COMMIT||(m.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
 const DWORD protection=m.Protect&0xff;
 return (protection==PAGE_READWRITE||protection==PAGE_WRITECOPY||protection==PAGE_EXECUTE_READWRITE||protection==PAGE_EXECUTE_WRITECOPY)
  &&p+bytes<=reinterpret_cast<uintptr_t>(m.BaseAddress)+m.RegionSize;
}
bool BindingMemoryMatches(uintptr_t base,const DirectPagingCompat::CoreProfile& profile) noexcept {
 if(!base||base>UINTPTR_MAX-profile.bindingRva||base>UINTPTR_MAX-profile.storeRva)return false;
 unsigned char bytes[sizeof(profile.storeBytes)]{};
 return SafeReadMemory(base+profile.storeRva,bytes,sizeof(bytes))
  &&!std::memcmp(bytes,profile.storeBytes,sizeof(bytes))&&Writable(base+profile.bindingRva,4);
}
bool WritePage(uintptr_t p,uint64_t value) noexcept {
 if(!Writable(p,sizeof(value)))return false;__try{*reinterpret_cast<uint64_t*>(p)=value;return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool WriteBinding(uintptr_t p,uint32_t value) noexcept {
 if(!Writable(p,sizeof(value)))return false;__try{*reinterpret_cast<uint32_t*>(p)=value;return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct NativeOps {
 uintptr_t bank=0,pageAddress=0,player=0;uint8_t season=0;
 bool read(DirectPaging::State& s) noexcept {
  uint8_t tab=255,prev=255;
  return SafeCall_U8FromPtr(g_Native.fnBankPanelGetSelectedTab,bank,&tab)&&tab==1
   &&SafeCall_BoolFromPtr(g_Native.fnBankPanelIsPrevSeason,bank,&prev)&&prev==season
   &&SafeCall_U64FromPtr(g_Native.fnBankPanelGetSharedCount,bank,&s.count)
   &&SafeReadU64(reinterpret_cast<const uint64_t*>(pageAddress),&s.page)
   &&SafeReadU32(reinterpret_cast<const uint32_t*>(g_Binding),&s.binding)&&(s.season=prev,true);
 }
 bool write_page(uint64_t page) noexcept {return WritePage(pageAddress,page);}
 bool write_binding(uint32_t value) noexcept {return WriteBinding(g_Binding,value);}
 bool target_binding(uint32_t& value) noexcept {
  uintptr_t record=0;
  return SafeCall_PtrFromPtr(g_Native.fnBankPanelGetSelectedRecord,bank,&record)&&record
   &&SafeReadU32(reinterpret_cast<const uint32_t*>(record),&value);
 }
 bool refresh() noexcept {return SafeCall_VoidFromPtrPtr(g_Native.fnBankPanelUpdateActiveView,bank,player);}
};
}
namespace DirectPagingDetail {
bool GameImageHashMatches(const wchar_t* corePath,const unsigned char* expected) noexcept {
 if(!corePath||!expected||wcsnlen_s(corePath,4096)>=4096)return false;
 const wchar_t* leaf=wcsrchr(corePath,L'\\');const wchar_t* slash=wcsrchr(corePath,L'/');
 if(slash&&(!leaf||slash>leaf))leaf=slash;
 if(!leaf||_wcsicmp(leaf+1,L"D2RCore.dll"))return false;
 const size_t prefix=static_cast<size_t>(leaf-corePath)+1;
 if(prefix+8>4096)return false;
 wchar_t gamePath[4096]{};wmemcpy(gamePath,corePath,prefix);wmemcpy(gamePath+prefix,L"D2R.exe",8);
 return FileHashMatches(gamePath,expected);
}
// Return the verified build name, or nullptr for unsupported builds.
const char* MatchGameBuild(const wchar_t* corePath) noexcept {
 for(const auto& build:kExeBuilds)if(GameImageHashMatches(corePath,build.sha256))return build.name;
 return nullptr;
}
}
bool InitializeDirectPaging() noexcept {
 g_Ready=false;g_Blocked=false;g_Binding=0;
 if(!g_Native.d2rCoreModule){g_Reason="Core module unavailable";return false;}
 wchar_t corePath[4096]{};DWORD size=GetModuleFileNameW(g_Native.d2rCoreModule,corePath,4096);
 if(!size||size>=4096){g_Reason="game file location unavailable";return false;}
 const auto* profile=CoreProfileFromFile(corePath);
 if(!profile){g_Reason="Core fingerprint not supported (expected verified 1.3.0-beta or 1.3.1-beta build); direct navigation refused";return false;}
 const char* build=DirectPagingDetail::MatchGameBuild(corePath);
 if(!build){g_Reason="game fingerprint not supported; direct navigation refused";return false;}
 const auto base=reinterpret_cast<uintptr_t>(g_Native.d2rCoreModule);
 if(!BindingMemoryMatches(base,*profile)){g_Reason="Core binding instruction/memory guard failed; direct navigation refused";return false;}
 g_Binding=base+profile->bindingRva;g_Ready=true;
 std::snprintf(g_ReadyReason,sizeof(g_ReadyReason),"direct enabled: loader=%s; game=%s; Core/game fingerprints, binding instruction and native guards passed",profile->version,build);
 g_Reason=g_ReadyReason;return true;
}
bool DirectPagingReady() noexcept {return g_Ready;}
bool DirectPagingBlocked() noexcept {return g_Blocked;}
const char* DirectPagingReason() noexcept {return g_Reason;}
DirectPaging::Result TryDirectSharedPage(uintptr_t bank,uint64_t target,char* message,size_t capacity) noexcept {
 if(message&&capacity)message[0]=0;
 const auto rejected=[&](const char* why) noexcept {if(message&&capacity)std::snprintf(message,capacity,"[direct-page] target=%llu result=rejected-no-write reason=%s",static_cast<unsigned long long>(target+1),why);return DirectPaging::Result::Rejected;};
 if(!g_Ready||!bank)return rejected("direct-not-ready-or-no-bank");
 uint8_t tab=255,season=255;uint32_t slot=0;uintptr_t player=0;
 if(!SafeCall_U8FromPtr(g_Native.fnBankPanelGetSelectedTab,bank,&tab)||tab!=1
  ||!SafeCall_BoolFromPtr(g_Native.fnBankPanelIsPrevSeason,bank,&season)||season>1
  ||bank>UINTPTR_MAX-0x170||!SafeCall_GetU32NoArg(g_Native.fnGetLocalPlayerSlot,&slot)||slot>=8
  ||!SafeCall_PtrFromU32(g_Native.fnGetLocalPlayerUnit,slot,&player)||!player)return rejected("tab-season-player-preflight");
 NativeOps ops{bank,bank+0x168+8ULL*season,player,season};
 if(!Writable(ops.pageAddress,8)||!Writable(g_Binding,4))return rejected("target-memory-not-writable");
 DirectPaging::State before{};const auto result=DirectPaging::Jump(target,ops,&before);
 if(result==DirectPaging::Result::RolledBack||result==DirectPaging::Result::RollbackFailed){g_Ready=false;g_Reason=result==DirectPaging::Result::RollbackFailed?"paging blocked after failed restoration; restart required":"direct disabled after restored failure; reload required";}
 if(message&&capacity){std::snprintf(message,capacity,"[direct-page] from=%llu target=%llu count=%llu season=%u result=%s",static_cast<unsigned long long>(before.page+1),static_cast<unsigned long long>(target+1),static_cast<unsigned long long>(before.count),unsigned(season),DirectPaging::Name(result));
}
 if(result==DirectPaging::Result::RollbackFailed)g_Blocked=true;
 return result;
}
}
