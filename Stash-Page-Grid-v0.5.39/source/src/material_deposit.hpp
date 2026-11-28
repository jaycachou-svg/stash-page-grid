#pragma once
#include <D2RLPlugin/api.h>
#include <cstdint>
#include "grid_preferences.hpp"

namespace MaterialDeposit {
using GameWindow = std::uintptr_t (*)() noexcept;
#ifdef STASH_TEXTURE_STUB_TEST
inline void Start(const D2RL::PluginContext*,const StashSearch::GridPreferences&) noexcept {}
inline void Stop() noexcept {}
inline void PollPosition(GameWindow) noexcept {}
#else
void Start(const D2RL::PluginContext*,const StashSearch::GridPreferences&) noexcept;
void Stop() noexcept;
void PollPosition(GameWindow gameWindow) noexcept;
#endif
}
