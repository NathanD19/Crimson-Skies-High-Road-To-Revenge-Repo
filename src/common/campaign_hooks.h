#pragma once
// What the game's own code needs for more than ten planes in the hangar, and for a save whose plane is not there
// (campaign_planes.h switches it; without that nothing changes). The hooks are in config/game.toml.
#include <cstdint>
#include <vector>

struct X86Context;

namespace campaign_hooks {

// is every place that is changed as in the known versions of the program, on its own or with the title update merged in
bool Fits(const std::vector<uint8_t>& xbe);
// planes: one bit for each plane (campaign_build.h) that is there; each has a stand of its own
void Set(uint32_t planes);
void Loaded();  // GameInfo::loaded: the program is in memory and has not started

// at getVar's return, before the cheats: true when it answered for the player's selected plane
bool GetVar(X86Context& ctx, uint8_t* base);
void SetVar(X86Context& ctx, uint8_t* base);  // at setVar's entry

}  // namespace campaign_hooks
