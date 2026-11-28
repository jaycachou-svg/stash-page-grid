#pragma once
#include <cstdint>
namespace NativePaging {
enum class Result { Failed, Progress, Complete };
template<class Read,class Step> Result Advance(std::uint64_t target,Read read,Step step,bool* changed=nullptr) noexcept {
 if(changed)*changed=false;std::uint64_t current=0,count=0;
 if(!read(current,count)||!count||current>=count||target>=count)return Result::Failed;
 if(current==target)return Result::Complete;
 const auto forward=target>=current?target-current:count-(current-target);const auto backward=current>=target?current-target:count-(target-current);const bool dir=forward<=backward;
 if(!step(dir))return Result::Failed;
 std::uint64_t next=0,nextCount=0;if(!read(next,nextCount)||nextCount!=count||next>=count)return Result::Failed;
 if(next==current)return Result::Progress; // Engine may defer a busy transition; retry next UI frame.
 const auto expected=dir?(current+1)%count:(current+count-1)%count;if(next!=expected)return Result::Failed;
 if(changed)*changed=true;return next==target?Result::Complete:Result::Progress;
}
}
