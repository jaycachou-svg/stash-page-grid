#pragma once
namespace StashRenderer {
enum class Route { Shared, Wait, Standalone, Conflict };
constexpr Route Choose(bool sharedModule, bool compatible, bool siblingPending, bool foreignRenderer) noexcept {
 if(sharedModule) return compatible ? Route::Shared : Route::Wait;
 if(siblingPending) return Route::Wait;
 if(foreignRenderer) return Route::Conflict;
 return Route::Standalone;
}
}
