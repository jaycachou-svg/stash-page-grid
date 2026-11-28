#pragma once
#include <D2RLPlugin/api.h>
namespace MaterialDepositNative {
bool Available(const D2RL::PluginContext* context) noexcept;
void Run(const D2RL::PluginContext* context) noexcept;
// True while the player is carrying an item on the cursor (click-to-pick-up state).
bool CursorHoldsItem(const D2RL::PluginContext* context) noexcept;
}
