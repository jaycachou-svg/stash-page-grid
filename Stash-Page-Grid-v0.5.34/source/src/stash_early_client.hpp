#pragma once
#include <Windows.h>
#include <array>
#include <cstdint>
#include <cstring>

namespace StashEarly::ClientBuild {
inline constexpr uintptr_t cursorDraw = 0x10E5B55;
inline constexpr size_t drawSiteOffset = cursorDraw - 12;
inline constexpr std::array<BYTE, 24> drawSite{
    0x8B, 0x11, 0x8B, 0x17, 0x89, 0x44, 0x24, 0x20, 0x41, 0xFF, 0x52, 0x60,
    0x48, 0x8B, 0x5C, 0x24, 0x40, 0x48, 0x83, 0xC4, 0x30, 0x5F, 0xC3, 0x40
};

inline bool MatchesHeader(const BYTE* bytes, size_t size) noexcept {
    if (!bytes || size < sizeof(IMAGE_DOS_HEADER)) return false;
    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, bytes, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) return false;
    const auto offset = static_cast<size_t>(dos.e_lfanew);
    if (offset > size || size - offset < sizeof(IMAGE_NT_HEADERS64)) return false;
    IMAGE_NT_HEADERS64 pe{};
    std::memcpy(&pe, bytes + offset, sizeof(pe));
    // The loader clears the checksum when it maps/unpacks its runtime image.
    return pe.Signature == IMAGE_NT_SIGNATURE && pe.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
        && pe.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC
        && pe.FileHeader.TimeDateStamp == 0x6AB3782C && pe.OptionalHeader.SizeOfImage == 0x5643000
        && drawSiteOffset + drawSite.size() <= pe.OptionalHeader.SizeOfImage;
}

inline bool MatchesDrawSite(const BYTE* bytes) noexcept {
    return bytes && std::memcmp(bytes, drawSite.data(), drawSite.size()) == 0;
}
} // namespace StashEarly::ClientBuild
