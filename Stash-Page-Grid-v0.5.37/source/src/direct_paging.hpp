#pragma once
#include <cstdint>
namespace DirectPaging {
struct State { std::uint64_t page=0,count=0; std::uint32_t binding=0; std::uint8_t season=0; };
enum class Result { Rejected, AlreadyThere, Complete, RolledBack, RollbackFailed };
inline bool Valid(const State& s) noexcept {return s.count && s.page<s.count && s.season<=1;}
// Every call is one direct transaction. No step callback, loops or queued intermediate pages.
template<class Ops> Result Jump(std::uint64_t target,Ops& ops,State* captured=nullptr) noexcept {
 State before{};if(!ops.read(before)||!Valid(before)||target>=before.count)return Result::Rejected;
 if(captured)*captured=before;
 if(target==before.page)return Result::AlreadyThere;
 const auto rollback=[&]() noexcept {
  const bool a=ops.write_page(before.page);const bool b=ops.write_binding(before.binding);
  const bool c=ops.refresh();State restored{};const bool d=ops.read(restored);
  return a&&b&&c&&d&&restored.page==before.page&&restored.binding==before.binding
   &&restored.count==before.count&&restored.season==before.season?Result::RolledBack:Result::RollbackFailed;
 };
 if(!ops.write_page(target))return rollback();
 std::uint32_t targetBinding=0;
 if(!ops.target_binding(targetBinding)||!ops.write_binding(targetBinding)||!ops.refresh())return rollback();
 State after{};
 if(!ops.read(after)||after.page!=target||after.count!=before.count||after.season!=before.season||after.binding!=targetBinding)return rollback();
 return Result::Complete;
}
inline const char* Name(Result r) noexcept {
 switch(r){case Result::Rejected:return "rejected-no-write";case Result::AlreadyThere:return "already-there";
 case Result::Complete:return "direct-complete";case Result::RolledBack:return "failed-restored";default:return "restore-failed";}
}
}
