#pragma once
struct ImDrawList;
struct ImFontAtlas;
namespace StashEarly {
#if defined(STASH_TEXTURE_TEST) && !defined(STASH_RENDER_ROUTE_TEST)
inline bool Start() noexcept { return false; }
inline void Stop() noexcept {}
inline bool Available() noexcept { return false; }
inline const char* Status() noexcept { return nullptr; }
inline void SetHolding(bool) noexcept {}
inline void Invalidate() noexcept {}
inline void Publish(const ImDrawList&, ImFontAtlas&, float, float) noexcept {}
inline bool Consume(float, float) noexcept { return false; }
#else
bool Start() noexcept;
void Stop() noexcept;
bool Available() noexcept;
const char* Status() noexcept;
void SetHolding(bool holding) noexcept;
void Invalidate() noexcept;
void Publish(const ImDrawList&, ImFontAtlas&, float width, float height) noexcept;
bool Consume(float width, float height) noexcept;
#endif
}
