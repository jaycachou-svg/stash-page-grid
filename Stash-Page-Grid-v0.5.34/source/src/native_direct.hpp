#pragma once
#include "direct_paging.hpp"
#include <cstdint>
#include <cstddef>
namespace StashSearch {
namespace DirectPagingDetail { bool GameImageHashMatches(const wchar_t* corePath,const unsigned char* expected) noexcept; }
bool InitializeDirectPaging() noexcept;
bool DirectPagingReady() noexcept;
bool DirectPagingBlocked() noexcept;
const char* DirectPagingReason() noexcept;
DirectPaging::Result TryDirectSharedPage(std::uintptr_t bank,std::uint64_t target,char* message=nullptr,std::size_t capacity=0) noexcept;
}
